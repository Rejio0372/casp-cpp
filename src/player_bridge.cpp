#include "casp/player_bridge.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace casp::bridge {
using json::Value;
using Obj=Value::Object;
using Arr=Value::Array;
constexpr double PI=3.1415926535897932384626433832795;
constexpr double TAU=2*PI;
constexpr double ZERO_TOL=1e-9;
static void ensure(bool cond,const std::string& reason){
  if(!cond)throw std::runtime_error("player bridge: "+reason);
}
static std::string string_at(const Value& o,const char* key){return o.at(key).string();}
static double number_at(const Value& o,const char* key){return o.at(key).number();}
static bool is_string(const Value& o,const char* key,const char* value){
  auto p=o.find(key);return p && p->is_string() && p->string()==value;
}
static double wrap(double a){
  a=std::fmod(a,TAU);return a<0?a+TAU:a;
}
static Vec2 xy2(const Value& v){
  const auto& a=v.array();ensure(a.size()==2,"expected exactly two coordinates");
  return {a[0].number(),a[1].number()};
}
static std::vector<double> xyz3(const Value& v){
  const auto& a=v.array();ensure(a.size()==3,"expected exactly three coordinates");
  return {a[0].number(),a[1].number(),a[2].number()};
}
static bool zero_vec3(const Value& fact){
  if(!is_string(fact,"status","known"))return false;
  auto v=xyz3(fact.at("value"));
  return std::abs(v[0])<=ZERO_TOL && std::abs(v[1])<=ZERO_TOL &&
         std::abs(v[2])<=ZERO_TOL;
}
Vec2 player_to_casp(Vec2 p,double w,double l){
  ensure(w>0 && l>0,"invalid table dimensions");
  return {p.y-l/2,w/2-p.x};
}
Vec2 casp_to_player(Vec2 p,double w,double l){
  ensure(w>0 && l>0,"invalid table dimensions");
  return {w/2-p.y,p.x+l/2};
}
double player_angle_to_casp(double a){ensure(std::isfinite(a),"nonfinite angle");return wrap(a-PI/2);}
double casp_angle_to_player(double a){ensure(std::isfinite(a),"nonfinite angle");return wrap(a+PI/2);}

std::vector<AngleInterval> casp_intervals_to_player(const std::vector<AngleInterval>& input){
  std::vector<AngleInterval> out;
  for(auto i:input){
    ensure(std::isfinite(i.min_rad)&&std::isfinite(i.max_rad)&&
           i.min_rad>=-ZERO_TOL && i.max_rad<=TAU+ZERO_TOL &&
           i.max_rad>=i.min_rad,"invalid CASP angular interval");
    double span=i.max_rad-i.min_rad;
    if(span<=1e-12)continue;
    if(span>=TAU-1e-12)return {{0,TAU}};
    double low=casp_angle_to_player(i.min_rad),end=low+span;
    if(end<=TAU+1e-12)out.push_back({low,std::min(TAU,end)});
    else{out.push_back({low,TAU});out.push_back({0,end-TAU});}
  }
  std::sort(out.begin(),out.end(),[](auto a,auto b){return a.min_rad<b.min_rad;});
  std::vector<AngleInterval> merged;
  for(auto i:out){
    if(merged.empty() || i.min_rad>merged.back().max_rad+1e-12)merged.push_back(i);
    else merged.back().max_rad=std::max(merged.back().max_rad,i.max_rad);
  }
  return merged;
}
static Arr intervals_json(const std::vector<AngleInterval>& intervals){
  Arr result;for(auto i:intervals)
    result.emplace_back(Obj{{"min_rad",i.min_rad},{"max_rad",i.max_rad}});
  return result;
}

struct Assets {const Value* table=nullptr;const Value* rules=nullptr;};
static Assets inspect_session(const Value& session, const Value& obs) {
  ensure(is_string(session,"protocol","billiards/1.0")&&
         is_string(session,"type","session"),"expected billiards/1.0 session");
  ensure(is_string(obs,"protocol","billiards/1.0")&&
         is_string(obs,"type","observation"),"expected billiards/1.0 observation");
  ensure(string_at(session,"session_id")==string_at(obs,"session_id"),"session_id mismatch");
  const auto& sp=session.at("payload"), &op=obs.at("payload");
  ensure(is_string(sp,"game","nine_ball"),"only nine_ball demo observations are supported");
  const auto& units=sp.at("units");
  ensure(is_string(units,"length","m")&&is_string(units,"mass","kg")&&
         is_string(units,"time","s")&&is_string(units,"angle","rad"),"unsupported units");
  const auto& frame=sp.at("frame");
  ensure(is_string(frame,"origin","head-left virtual cushion-nose intersection")&&
         is_string(frame,"x_positive","across the width toward head-right")&&
         is_string(frame,"y_positive","toward foot end")&&
         is_string(frame,"z_positive","up")&&
         is_string(frame,"z_zero","cloth_surface"),"unsupported coordinate frame");
  ensure(is_string(op,"phase","awaiting_stroke"),"not a settled stroke-decision state");
  ensure(op.at("balls_complete").boolean(),"partial ball snapshots are unsupported");
  ensure(is_string(op.at("legal"),"status","ready"),"rule context is not ready");
  ensure(op.at("pending_tasks").array().empty(),"pending adjudication or admin work");
  ensure(std::find_if(op.at("allowed_actions").array().begin(),
          op.at("allowed_actions").array().end(),[](const Value& v){
            return v.is_string()&&v.string()=="stroke";})
          !=op.at("allowed_actions").array().end(),"stroke is not allowed");
  ensure(is_string(op.at("rule_state"),"game","nine_ball"),"rule_state game mismatch");
  ensure(is_string(op.at("rule_state"),"push_out_window","unavailable"),
         "push-out decision state not supported by ordinary-shot bridge");
  ensure(string_at(op,"actor_id")==string_at(sp,"player_id"),"observation actor is not this AI");
  ensure(string_at(op,"actor_id")==string_at(op.at("match"),"striker_id"),
         "striker and decision actor disagree");
  const auto& contexts=op.at("legal").at("contexts").array();
  ensure(contexts.size()==1&&is_string(contexts[0],"mode","ordinary"),
         "only one ordinary nine-ball legal context supported");
  ensure(is_string(contexts[0].at("first_contact"),"requirement","required"),
         "unsupported first contact policy");
  ensure(contexts[0].at("declarations").array().empty(),
         "declarations require a rule-aware adapter");
  ensure(contexts[0].at("placement_permission_id").is_null(),
         "cue-ball placement is not supported by the static demo adapter");
  ensure(op.at("legal").at("placement_permissions").array().empty(),
         "unexpected placement permission");
  ensure(op.at("options").array().empty(),"pending rules choice");
  Assets out;
  for(const auto& asset:sp.at("assets").array()){
    const std::string kind=string_at(asset,"kind");
    if(kind=="table"){ensure(!out.table,"duplicate table asset");out.table=&asset;}
    if(kind=="rules"){ensure(!out.rules,"duplicate rules asset");out.rules=&asset;}
  }
  ensure(out.table&&out.rules,"missing table or rules asset");
  ensure(is_string(*out.table,"schema_id","urn:billiards:demo:table:1")&&
         is_string(out.table->at("content"),"geometry_model","ideal_rectangular_demo"),
         "table asset is not the recognized planar demo contract");
  ensure(is_string(*out.rules,"schema_id","urn:billiards:demo:rules:1")&&
         is_string(out.rules->at("content"),"ruleset_id","wpa-nine-2025-09-15"),
         "unrecognized demo rules asset");
  return out;
}
Value make_casp_geometry_request(const Value& session,
                                 const Value& obs,const Value& config){
  Assets assets=inspect_session(session,obs);
  ensure(is_string(config,"model","ideal_rectangular_demo"),
         "adapter configuration must explicitly opt into ideal_rectangular_demo");
  const double pocket_width=number_at(config,"pocket_entry_width_m");
  ensure(pocket_width>0 && pocket_width<0.5,"invalid explicit pocket entry width");
  const auto& sp=session.at("payload"), &op=obs.at("payload");
  const auto& table=assets.table->at("content");
  double w=number_at(table,"width_m"), l=number_at(table,"length_m");
  ensure(w>0 && l>0 && w<l,"unsupported demo table dimensions");
  ensure(number_at(table,"surface_z_m")==0,"nonzero cloth reference height");
  std::map<std::string,Value> catalogue;
  std::set<int> numbers;
  std::string cue_id;double r=-1;
  for(const auto& ball:sp.at("ball_catalogue").array()){
    std::string id=string_at(ball,"ball_id");
    ensure(catalogue.emplace(id,ball).second,"duplicate catalogue ID");
    double radius=number_at(ball,"radius_m");
    ensure(radius>0,"invalid ball radius");
    if(r<0)r=radius;
    ensure(std::abs(radius-r)<1e-10,"different ball radii unsupported");
    if(is_string(ball,"category","cue")){
      ensure(cue_id.empty()&&ball.at("number").is_null(),"invalid cue identity");
      cue_id=id;
    }else{
      ensure(is_string(ball,"category","numbered"),"unexpected ball category");
      int n=static_cast<int>(ball.at("number").number());
      ensure(n>=1 && n<=9 && ball.at("number").number()==n &&
             numbers.insert(n).second,"invalid numbered ball");
    }
  }
  ensure(catalogue.size()==10 && numbers.size()==9 && !cue_id.empty(),
         "nine-ball catalogue must contain cue and balls 1..9");
  Arr pockets; std::set<std::string> pocket_ids;
  for(const auto& po:table.at("pockets").array()){
    std::string id=string_at(po,"pocket_id");
    ensure(pocket_ids.insert(id).second,"duplicate pocket ID");
    const auto p=xyz3(po.at("centre_m"));
    ensure(std::abs(p[2])<=ZERO_TOL && p[0]>=-ZERO_TOL&&p[0]<=w+ZERO_TOL&&
           p[1]>=-ZERO_TOL&&p[1]<=l+ZERO_TOL,"pocket outside planar table");
    Vec2 converted=player_to_casp({p[0],p[1]},w,l);
    pockets.emplace_back(Obj{{"id",id},{"center_m",Arr{converted.x,converted.y}},
                             {"entry_width_m",pocket_width}});
  }
  ensure(pockets.size()==6,"expected exactly six demo pockets");
  Arr balls;std::set<std::string> seen;
  for(const auto& b:op.at("balls").array()){
    std::string id=string_at(b,"ball_id");
    auto it=catalogue.find(id);
    ensure(it!=catalogue.end()&&seen.insert(id).second,"unknown or duplicate observed ball");
    std::string loc=string_at(b,"location");
    Obj entry{{"id",id}};
    if(id==cue_id)entry.emplace("kind","cue");
    else {
      entry.emplace("kind","numbered");
      entry.emplace("number",it->second.at("number"));
    }
    std::string status;
    if(loc=="on_table"){
      ensure(is_string(b.at("position_m"),"status","known"),
             "unknown on-table position cannot be assumed");
      ensure(zero_vec3(b.at("linear_velocity_mps"))&&
             zero_vec3(b.at("angular_velocity_radps")),
             "moving or unknown-motion ball not a settled static snapshot");
      auto p=xyz3(b.at("position_m").at("value"));
      ensure(std::abs(p[2]-r)<=1e-8,"non-planar/airborne ball is unsupported");
      ensure(p[0]>=r-1e-8 && p[0]<=w-r+1e-8 &&
             p[1]>=r-1e-8 && p[1]<=l-r+1e-8,
             "ball outside ideal rectangular cue-centre domain");
      Vec2 q=player_to_casp({p[0],p[1]},w,l);
      entry.emplace("pos_m",Arr{q.x,q.y});
      status="on_table";
    }else{
      ensure(!is_string(b.at("position_m"),"status","known"),
             "non-table ball must not expose live in-table coordinates");
      if(loc=="pocketed")status="potted";
      else if(loc=="off_table")status="off_table";
      else ensure(false,"unknown or in-hand location unsupported");
      entry.emplace("pos_m",nullptr);
    }
    entry.emplace("status",status);
    balls.emplace_back(std::move(entry));
  }
  ensure(seen.size()==catalogue.size(),"partial/missing ball catalogue entries");
  // The authoritative legal context must agree with the derived lowest in-play number.
  int lowest=10;std::string lowest_id;
  for(const auto& b:balls){
    if(!is_string(b,"status","on_table")||!is_string(b,"kind","numbered"))continue;
    int n=static_cast<int>(b.at("number").number());
    if(n<lowest){lowest=n;lowest_id=string_at(b,"id");}
  }
  const auto& allowed=op.at("legal").at("contexts").array()[0].at("first_contact")
                        .at("allowed_ball_ids").array();
  ensure(lowest<10 && allowed.size()==1 && allowed[0].string()==lowest_id &&
         string_at(op.at("rule_state"),"lowest_on_table_ball_id")==lowest_id,
         "authoritative target set disagrees with in-play lowest number");

  const auto& players=sp.at("players").array();
  ensure(players.size()==2&&players[0].string()!=players[1].string() &&
         (string_at(op,"actor_id")==players[0].string() ||
          string_at(op,"actor_id")==players[1].string()),"invalid player set");
  Obj hand{{"active",false},{"zone_id",nullptr}};
  Obj foul_counts; // No invented counts; analysis only, never advanced to next rule state.
  Obj specific{{"push_out_state","unavailable"},
               {"consecutive_fouls",Value(std::move(foul_counts))}};
  return Obj{
    {"protocol","casp/1.0"},
    {"request_id",string_at(obs,"message_id")},
    {"environment",Obj{
      {"mode","inline"},
      {"table",Obj{{"bed",Obj{{"length_m",l},{"width_m",w}}},
                   {"pockets",std::move(pockets)}}},
      {"ball_model",Obj{{"radius_m",r}}}
    }},
    {"balls",std::move(balls)},
    {"rules",Obj{{"game","nine_ball"},{"profile","demo.wpa.nine_ball.geometry_only"},
                 {"edition","2025-09-15"}}},
    {"game_state",Obj{{"match",Obj{{"players",players}}},
                      {"current_player_id",string_at(op,"actor_id")},
                      {"stage","analysis_only"},
                      {"cue_ball_in_hand",std::move(hand)},
                      {"rule_state",Obj{{"nine_ball",std::move(specific)}}},
                      {"pending_decision",nullptr}}},
    {"decision",Obj{{"kind","geometry_only"}}}
  };
}
Value analyze_player_observation(const Value& session,
                                 const Value& obs,const Value& config){
  auto request=make_casp_geometry_request(session,obs,config);
  auto casp_result=analyze(request);
  const auto& table=session.at("payload").at("assets").array();
  double w=0,l=0;
  for(const auto& asset:table)if(is_string(asset,"kind","table")){
    w=number_at(asset.at("content"),"width_m");
    l=number_at(asset.at("content"),"length_m");
  }
  Obj geometry=casp_result.at("analysis").at("static").object();
  Arr converted_vis;
  for(const auto& element:geometry.at("cue_first_contact_visibility").array()){
    Obj e=element.object(), v=e.at("visibility").object();
    std::vector<AngleInterval> intervals;
    for(const auto& segment:v.at("angle_intervals").array())
      intervals.push_back({number_at(segment,"min_rad"),number_at(segment,"max_rad")});
    v["angle_intervals"]=intervals_json(casp_intervals_to_player(intervals));
    e["visibility"]=std::move(v);
    converted_vis.emplace_back(std::move(e));
  }
  geometry["cue_first_contact_visibility"]=std::move(converted_vis);
  Arr converted_pots;
  for(const auto& candidate:geometry.at("straight_pot_candidates").array()){
    Obj c=candidate.object();
    Vec2 ghost=xy2(c.at("ghost_ball_center_m"));
    Vec2 gp=casp_to_player(ghost,w,l);
    // Cloth z=0 and catalogue radius gives the fixed planar ball-centre height.
    double radius=number_at(request.at("environment").at("ball_model"),"radius_m");
    c["ghost_ball_center_m"]=Arr{gp.x,gp.y,radius};
    c["azimuth_rad"]=casp_angle_to_player(c.at("azimuth_rad").number());
    converted_pots.emplace_back(std::move(c));
  }
  geometry["straight_pot_candidates"]=std::move(converted_pots);
  geometry["coordinate_frame"]="player_table_xyz";
  geometry["analysis_scope"]="planar_static_geometry_only";
  return Obj{
    {"protocol","casp-bridge/0.1"},
    {"type","geometry_preview"},
    {"source",Obj{
      {"session_id",string_at(obs,"session_id")},
      {"observation_message_id",string_at(obs,"message_id")},
      {"decision_id",string_at(obs.at("payload"),"decision_id")},
      {"actor_id",string_at(obs.at("payload"),"actor_id")},
      {"state_rev",obs.at("payload").at("state_rev")}
    }},
    {"geometry",std::move(geometry)},
    {"limitations",Arr{
      "Demonstration ideal rectangle and centre-only pocket paths, not physical pot assurance.",
      "Pocket width is explicit adapter configuration, not inferred from the session.",
      "No certified rules adjudication, action execution, or stroke optimization.",
      "Asset hashes and rule/physics/actuator semantics are not verified by this bridge."
    }}
  };
}
} // namespace casp::bridge
