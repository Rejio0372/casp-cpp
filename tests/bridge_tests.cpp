#include "casp/player_bridge.hpp"
#include <cmath>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

using casp::json::Value;
static int assertions=0;
static void yes(bool condition,const std::string& detail){
  if(!condition)throw std::runtime_error("FAIL: "+detail);
  ++assertions;
}
static bool close(double a,double b,double tol=1e-9){return std::abs(a-b)<=tol;}
static Value read(const std::string& path){
  std::ifstream f(path,std::ios::binary);if(!f)throw std::runtime_error("can't open "+path);
  return casp::json::parse(std::string((std::istreambuf_iterator<char>(f)),
                            std::istreambuf_iterator<char>()));
}
static Value::Object& object(Value& v){return std::get<Value::Object>(v.data);}
static Value::Array& array(Value& v){return std::get<Value::Array>(v.data);}
static void fails(const Value& s,const Value& o,const Value& c,const std::string& hint){
  try{
    (void)casp::bridge::analyze_player_observation(s,o,c);
    throw std::runtime_error("accepted invalid input: "+hint);
  }catch(const std::exception& e){
    if(std::string(e.what()).find("accepted invalid input")!=std::string::npos)throw;
    ++assertions;
  }
}
int main(){
try{
  const std::string ref=CASP_REF_DIR;
  Value sess=read(ref+"/examples.session.json");
  Value obs=read(ref+"/examples.observation.json");
  Value cfg=casp::json::parse(R"({"model":"ideal_rectangular_demo","pocket_entry_width_m":0.11})");
  using casp::bridge::player_to_casp;
  using casp::bridge::casp_to_player;
  using casp::bridge::player_angle_to_casp;
  using casp::bridge::casp_angle_to_player;
  constexpr double PI=3.14159265358979323846;
  constexpr double TAU=2*PI;
  for(double x: {0.0,0.028575,0.4,1.27}){
    for(double y: {0.0,0.7,1.27,2.54}){
      auto p=player_to_casp({x,y},1.27,2.54);
      auto q=casp_to_player(p,1.27,2.54);
      yes(close(x,q.x)&&close(y,q.y),"coordinate round-trip");
    }
  }
  for(int i=-200;i<=200;i++){
    double angle=i*0.047;
    double back=casp_angle_to_player(player_angle_to_casp(angle));
    double normalized=std::fmod(angle,TAU);if(normalized<0)normalized+=TAU;
    yes(close(back,normalized,1e-8),"angular round-trip");
  }
  std::vector<casp::AngleInterval> intervals{{4.5,5.5}};
  auto out=casp::bridge::casp_intervals_to_player(intervals);
  yes(out.size()==2,"cross-zero split");
  yes(close(out[0].min_rad,0)&&close(out[0].max_rad,4.5+PI/2+1.0-TAU),
      "cross-zero lower interval");
  yes(close(out[1].min_rad,4.5+PI/2)&&close(out[1].max_rad,TAU),
      "cross-zero upper interval");
  auto req=casp::bridge::make_casp_geometry_request(sess,obs,cfg);
  auto state=casp::parse_state(req);
  yes(state.balls.size()==10,"full ball catalogue converted");
  yes(state.game=="nine_ball"&&state.stage=="analysis_only","no executable stage is synthesized");
  const auto& cue=state.balls[0];
  yes(cue.kind=="cue"&&close(cue.pos.x,-0.57)&&close(cue.pos.y,0.235),
      "observed cue mapped exactly");
  yes(state.table.pockets.size()==6 && close(state.table.pockets[0].center.x,-1.27) &&
      close(state.table.pockets[0].center.y,0.635),"pockets mapped to CASP frame");
  auto result=casp::bridge::analyze_player_observation(sess,obs,cfg);
  yes(result.at("protocol").string()=="casp-bridge/0.1","distinct preview protocol");
  yes(result.at("type").string()=="geometry_preview","no fake authoritative query result");
  yes(result.at("source").at("state_rev").number()==42,"source revision traceability");
  yes(result.at("geometry").at("analysis_scope").string()=="planar_static_geometry_only",
      "explicit analysis scope");
  yes(result.at("geometry").find("preliminary_verdict")==nullptr,
      "never synthesize a referee verdict");
  yes(result.at("geometry").at("pairwise").array().size()==6,
      "four on-table balls yield six pairs");
  for(const auto& vis:result.at("geometry").at("cue_first_contact_visibility").array())
    for(const auto& iv:vis.at("visibility").at("angle_intervals").array()){
      yes(iv.at("min_rad").number()>=0&&iv.at("max_rad").number()<=TAU,
          "angles remain in player frame interval bounds");
    }
  // Negative cases test unsafe assumptions: unknown facts, motion, vertical lift,
  // unapproved modes, incomplete catalogue and mismatched legal context.
  auto bad=obs;
  object(array(object(object(bad).at("payload")).at("balls"))[0]).at("position_m")=
    casp::json::parse(R"({"status":"unknown","reason":"camera occlusion"})");
  fails(sess,bad,cfg,"unknown position");
  bad=obs;
  object(array(object(object(bad).at("payload")).at("balls"))[0]).at("linear_velocity_mps")=
    casp::json::parse(R"({"status":"known","value":[0.01,0,0]})");
  fails(sess,bad,cfg,"moving ball");
  bad=obs;
  array(object(object(array(object(object(bad).at("payload")).at("balls"))[0])
        .at("position_m")).at("value"))[2]=0.03;
  fails(sess,bad,cfg,"airborne ball");
  bad=obs;object(object(bad).at("payload"))["phase"]="awaiting_choice";
  fails(sess,bad,cfg,"wrong phase");
  bad=obs;object(object(bad).at("payload"))["actor_id"]="p2";
  fails(sess,bad,cfg,"wrong actor");
  bad=obs;object(object(object(bad).at("payload")).at("rule_state"))["lowest_on_table_ball_id"]="b7";
  fails(sess,bad,cfg,"authoritative legal target mismatch");
  bad=obs;array(object(object(bad).at("payload")).at("balls")).pop_back();
  fails(sess,bad,cfg,"missing catalogue ball");
  bad=obs;object(object(object(bad).at("payload")).at("rule_state"))["push_out_window"]="available";
  fails(sess,bad,cfg,"push-out not ordinary");
  bad=obs;object(object(object(bad).at("payload")).at("legal"))["status"]="pending";
  fails(sess,bad,cfg,"pending rule status");
  bad=sess;object(object(object(bad).at("payload")).at("frame"))["y_positive"]="opposite";
  fails(bad,obs,cfg,"wrong coordinate convention");
  bad=cfg;object(bad)["pocket_entry_width_m"]=0.0;
  fails(sess,obs,bad,"unspecified pocket width");
  bad=sess;object(object(bad).at("payload"))["game"]="snooker";
  fails(bad,obs,cfg,"unimplemented rule variant must reject");
  std::cout<<"PASS: "<<assertions<<" bridge assertions\n";
  return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
