#include "casp/core.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
using casp::json::Value;
static int passed=0;
void yes(bool x,const std::string&msg){if(!x)throw std::runtime_error("FAIL: "+msg);++passed;}
void throws(const std::string& str){try{(void)casp::json::parse(str);throw std::runtime_error("expected JSON exception");}catch(const std::runtime_error&e){if(std::string(e.what())=="expected JSON exception")throw;}
  ++passed;}
Value base(){
 return casp::json::parse(R"({"protocol":"casp/1.0","request_id":"unit-01", 
   "environment":{"mode":"inline","table":{"bed":{"length_m":2.54,"width_m":1.27},
   "pockets":[{"id":"TL","center_m":[-1.27,0.635],"entry_width_m":0.11},{"id":"TM","center_m":[0,0.635],"entry_width_m":0.11},{"id":"TR","center_m":[1.27,0.635],"entry_width_m":0.11},
   {"id":"BL","center_m":[-1.27,-0.635],"entry_width_m":0.11},{"id":"BM","center_m":[0,-0.635],"entry_width_m":0.11},{"id":"BR","center_m":[1.27,-0.635],"entry_width_m":0.11}]},
   "ball_model":{"radius_m":0.028575}},
   "balls":[{"id":"cue","kind":"cue","status":"on_table","pos_m":[-0.7,0]},
            {"id":"b1","kind":"numbered","number":1,"status":"on_table","pos_m":[0.0,0.0]},
            {"id":"b9","kind":"numbered","number":9,"status":"on_table","pos_m":[0.4,0.30]}],
   "rules":{"game":"nine_ball","profile":"wpa.nine_ball","edition":"2025-09-15"},
   "game_state":{"match":{"players":["p1","p2"]},"current_player_id":"p1","stage":"normal","cue_ball_in_hand":{"active":false,"zone_id":null},
    "rule_state":{"nine_ball":{"push_out_state":"unavailable","consecutive_fouls":{"p1":0,"p2":0}}},"pending_decision":null},
    "decision":{"kind":"shot"}})");
}
int main(){try{
  auto v=casp::json::parse(R"({"x":"\uD83C\uDFB1","n":1.25e-2,"a":[true,null]})");
  yes(v.at("x").string().size()==4,"UTF8 surrogate decoding");
  yes(std::abs(v.at("n").number()-0.0125)<1e-12,"number parse");
  yes(casp::json::parse(casp::json::dump(v)).at("x").string()==v.at("x").string(),"JSON roundtrip");
  throws(R"({"x":1,"x":2})"); throws(R"([1,])");throws(R"({"x":NaN})");throws(R"("\uD800")");
  auto s=base();auto st=casp::parse_state(s);
  yes(st.balls.size()==3,"ball parse");
  auto vis=casp::line_of_first_contact(st,st.balls[0],st.balls[1]);
  yes(vis.visible_fraction>0.99,"unblocked first-contact cone");
  auto out=casp::analyze(s);
  yes(out.at("analysis").at("static").at("pairwise").array().size()==3,"3 pair distances");
  yes(!out.at("analysis").at("static").at("straight_pot_candidates").array().empty(),"found a geometric straight-pot candidate");
  // Add a blocking ball between the cue and b1; nine-ball identity is still valid.
  auto &o=std::get<Value::Object>(s.data);auto &bs=std::get<Value::Array>(o.at("balls").data);
  bs.push_back(casp::json::parse(R"({"id":"b2","kind":"numbered","number":2,"status":"on_table","pos_m":[-0.3,0]})"));
  st=casp::parse_state(s);
  vis=casp::line_of_first_contact(st,st.balls[0],st.balls[1]);
  yes(vis.visible_fraction<0.01,"direct shot fully obstructed");
  // D2 events + basic nine-ball foul and legal contact.
  bs.pop_back();
  o["event_log"]=casp::json::parse(R"([{"time_s":0,"type":"cue_strike"},{"time_s":0.2,"type":"ball_ball","a":"cue","b":"b1"},{"time_s":0.4,"type":"ball_cushion","ball":"b1"},{"time_s":1,"type":"shot_end"}])");
  out=casp::analyze(s);
  yes(out.at("analysis").at("dynamic").at("preliminary_verdict").at("status").string()=="legal_normal_shot","nine-ball normal legal stroke");
  o["event_log"]=casp::json::parse(R"([{"time_s":0.2,"type":"ball_ball","a":"cue","b":"b9"},{"time_s":0.4,"type":"ball_cushion","ball":"b9"}])");
  out=casp::analyze(s);
  yes(out.at("analysis").at("dynamic").at("preliminary_verdict").at("status").string()=="foul_normal_shot","wrong first ball nine-ball");
  o["event_log"]=casp::json::parse(R"([{"time_s":0.2,"type":"ball_ball","a":"cue","b":"b1"}])");
  out=casp::analyze(s);
  yes(out.at("analysis").at("dynamic").at("preliminary_verdict").at("status").string()=="foul_normal_shot","missing rail nine-ball");
  // duplicate ID validation
  auto duplicate=casp::json::parse(casp::json::dump(s));
  auto &dup=std::get<Value::Array>(std::get<Value::Object>(duplicate.data).at("balls").data);
  dup.push_back(dup[0]);
  bool bad=false;try{casp::parse_state(duplicate);}catch(const std::exception&){bad=true;}
  yes(bad,"duplicate ID rejected");
  // Chinese eight ball legal group and wrong-first contact
  auto chinese=base();auto &co=std::get<Value::Object>(chinese.data);
  std::get<Value::Object>(co.at("rules").data)["game"]="chinese_eight_ball";
  auto &cgs=std::get<Value::Object>(co.at("game_state").data);
  cgs["rule_state"]=casp::json::parse(R"({"chinese_eight_ball":{"table_open":false,"groups":{"p1":"solid","p2":"stripe"},"break_completed":true}})");
  auto &cbs=std::get<Value::Array>(co.at("balls").data);
  std::get<Value::Object>(cbs[2].data)["number"]=9;
  co["event_log"]=casp::json::parse(R"([{"time_s":0.3,"type":"ball_ball","a":"cue","b":"b9"},{"time_s":0.4,"type":"ball_cushion","ball":"b9"}])");
  out=casp::analyze(chinese);
  yes(out.at("analysis").at("dynamic").at("preliminary_verdict").at("status").string()=="foul_normal_shot","Chinese 8 wrong group");
  // Snooker red first is legal (no rail needed).
  auto sn=base();auto &so=std::get<Value::Object>(sn.data);
  std::get<Value::Object>(so.at("rules").data)["game"]="snooker";
  auto &sg=std::get<Value::Object>(so.at("game_state").data);
  sg["rule_state"]=casp::json::parse(R"({"snooker":{"on":"red","free_ball_available":false,"frame_points":{"p1":0,"p2":0}}})");
  auto &sb=std::get<Value::Array>(so.at("balls").data);
  sb[1]=casp::json::parse(R"({"id":"red_01","kind":"red","status":"on_table","pos_m":[0,0]})");
  sb[2]=casp::json::parse(R"({"id":"black","kind":"color","color":"black","status":"on_table","pos_m":[0.4,0.3]})");
  so["event_log"]=casp::json::parse(R"([{"time_s":0.2,"type":"ball_ball","a":"cue","b":"red_01"}])");
  out=casp::analyze(sn);
  yes(out.at("analysis").at("dynamic").at("preliminary_verdict").at("status").string()=="legal_normal_shot","snooker red no-rail necessary");
  std::cout<<"PASS: "<<passed<<" tests\n";return 0;
 }catch(const std::exception&e){std::cerr<<e.what()<<'\n';return 1;}
}
