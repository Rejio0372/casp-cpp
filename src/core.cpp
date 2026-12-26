#include "casp/core.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace casp {
using json::Value;
using Object=Value::Object;
using Array=Value::Array;
constexpr double PI=3.1415926535897932384626433832795;
constexpr double TAU=2*PI;
constexpr double EPS=1e-8;
// Metres. Contact classification and accepted small overlaps must agree everywhere.
constexpr double CONTACT_TOL_M=1e-6;
// Numerical ordering is deliberately much tighter than physical contact classification.
constexpr double RAY_ORDER_TOL_M=1e-10;
constexpr double ANGLE_TOL_RAD=1e-12;
static Vec2 operator-(Vec2 a, Vec2 b){return {a.x-b.x,a.y-b.y};}
static Vec2 operator*(Vec2 a,double t){return {a.x*t,a.y*t};}
static double dot(Vec2 a,Vec2 b){return a.x*b.x+a.y*b.y;}
static double norm(Vec2 a){return std::sqrt(dot(a,a));}
static double distance(Vec2 a,Vec2 b){return norm(a-b);}
static Vec2 unit(Vec2 a){auto d=norm(a);if(d<EPS)throw std::runtime_error("zero direction");return a*(1/d);}
static double wrap(double a){a=std::fmod(a,TAU);return a<0?a+TAU:a;}
static double signed_angle(double a){return std::atan2(std::sin(a),std::cos(a));}
static Value vecjson(Vec2 v){return Array{v.x,v.y};}
static Vec2 vec(const Value& v){auto &a=v.array();if(a.size()!=2)throw std::runtime_error("position must be [x,y]");return {a[0].number(),a[1].number()};}
static std::string str(const Value& v,const std::string& field){return v.at(field).string();}
static bool has(const Value& v,const std::string& field){return v.find(field)!=nullptr;}
static double num(const Value& v,const std::string& field){return v.at(field).number();}
static bool boolfield(const Value& v,const std::string& field){return v.at(field).boolean();}
static void require(bool condition,const std::string &msg){if(!condition)throw std::runtime_error(msg);}
static std::string nullable_string(const Value& v,const std::string& field){auto p=v.find(field);return (!p||p->is_null())?"":p->string();}
static std::string canonical_game(const std::string& game){
  require(game=="nine_ball"||game=="chinese_eight_ball"||game=="snooker","unsupported game: "+game);
  return game;
}

State parse_state(const Value& input){
  require(input.is_object(),"request must be object");
  require(str(input,"protocol")=="casp/1.0","unsupported CASP protocol");
  State s;s.request_id=str(input,"request_id");require(!s.request_id.empty(),"empty request_id");
  auto &env=input.at("environment");require(str(env,"mode")=="inline","reference mode requires external environment registry, not available in v0.1");
  auto &table=env.at("table");auto &bed=table.at("bed");
  s.table.length_m=num(bed,"length_m");s.table.width_m=num(bed,"width_m");
  s.table.ball_radius_m=num(env.at("ball_model"),"radius_m");
  require(s.table.length_m>0&&s.table.width_m>0&&s.table.ball_radius_m>0,"nonpositive geometry");
  require(s.table.ball_radius_m*10<std::min(s.table.length_m,s.table.width_m),"unreasonable ball size");
  for(auto &p:table.at("pockets").array()){
    Pocket po{str(p,"id"),vec(p.at("center_m")),num(p,"entry_width_m")};
    require(!po.id.empty()&&po.entry_width_m>0,"invalid pocket");
    s.table.pockets.push_back(po);
  }
  require(s.table.pockets.size()==6,"v0.1 needs six defined pocket openings");
  std::set<std::string> pocket_ids;
  for(auto &p:s.table.pockets)require(pocket_ids.insert(p.id).second,"duplicate pocket id");
  s.rules=input.at("rules");s.game=canonical_game(str(s.rules,"game"));
  require(has(s.rules,"profile")&&has(s.rules,"edition"),"rules need profile and edition");
  s.game_state=input.at("game_state");s.stage=str(s.game_state,"stage");
  s.current_player=str(s.game_state,"current_player_id");
  auto &match=s.game_state.at("match");auto &players=match.at("players").array();
  require(players.size()==2,"two players required");
  require(players[0].string()!=players[1].string(),"duplicate player ids");
  require(players[0].string()==s.current_player||players[1].string()==s.current_player,"current player not in match");
  auto &rs=s.game_state.at("rule_state");
  auto &specific=rs.at(s.game);
  if(s.game=="nine_ball"){
    specific.at("consecutive_fouls").object();
    str(specific,"push_out_state");
  }else if(s.game=="chinese_eight_ball"){
    bool open=boolfield(specific,"table_open");auto &groups=specific.at("groups");
    std::string a=nullable_string(groups,players[0].string()),b=nullable_string(groups,players[1].string());
    require((a.empty()||a=="solid"||a=="stripe")&&(b.empty()||b=="solid"||b=="stripe"),"invalid group");
    require(open?(a.empty()&&b.empty()):((a=="solid"&&b=="stripe")||(a=="stripe"&&b=="solid")),"inconsistent eight-ball groups");
  }else{
    static const std::set<std::string> ons{"red","color_choice","yellow","green","brown","blue","pink","black","respotted_black"};
    require(ons.count(str(specific,"on"))!=0,"invalid snooker 'on' state");
    specific.at("frame_points").object();
    boolfield(specific,"free_ball_available");
  }
  std::set<std::string> ids,numbers,colors;int cue_count=0,red_count=0;
  for(auto &b:input.at("balls").array()){
    Ball ball;ball.id=str(b,"id");ball.kind=str(b,"kind");ball.status=str(b,"status");
    require(ids.insert(ball.id).second,"duplicate ball id: "+ball.id);
    require(ball.status=="on_table"||ball.status=="potted"||ball.status=="off_table"||ball.status=="in_hand"||ball.status=="pending_respot","invalid ball status");
    ball.on_table=ball.status=="on_table";
    auto pos=b.find("pos_m");
    require(pos!=nullptr,"ball missing pos_m: "+ball.id);
    if(ball.on_table){ball.pos=vec(*pos);}else require(pos->is_null(),"non-table ball must have null position");
    if(ball.kind=="cue"){
      ++cue_count;require(!has(b,"number")&&!has(b,"color"),"cue cannot have number or color");
    }else if(ball.kind=="numbered"){
      auto raw=num(b,"number");ball.number=static_cast<int>(raw);
      require(ball.number==raw,"ball number must be integer");
      require(numbers.insert(std::to_string(ball.number)).second,"duplicate numbered ball");
      require((s.game=="nine_ball"&&ball.number>=1&&ball.number<=9)||(s.game=="chinese_eight_ball"&&ball.number>=1&&ball.number<=15),"invalid numbered ball");
    }else if(ball.kind=="red"){
      ++red_count;require(s.game=="snooker","red in nonsnooker game");
    }else if(ball.kind=="color"){
      require(s.game=="snooker","colored ball in nonsnooker game");
      ball.color=str(b,"color");
      require(ball.color=="yellow"||ball.color=="green"||ball.color=="brown"||ball.color=="blue"||ball.color=="pink"||ball.color=="black","invalid snooker color");
      require(colors.insert(ball.color).second,"duplicate snooker color");
    }else throw std::runtime_error("invalid ball kind: "+ball.kind);
    if(s.game=="snooker")require(ball.kind!="numbered","numbered ball in snooker");
    else require(ball.kind=="cue"||ball.kind=="numbered","invalid ball for numbered game");
    if(ball.on_table){
      double r=s.table.ball_radius_m;
      require(std::abs(ball.pos.x)<=s.table.length_m/2+r+EPS&&std::abs(ball.pos.y)<=s.table.width_m/2+r+EPS,"ball center outside table bounding rectangle: "+ball.id);
    }
    s.balls.push_back(std::move(ball));
  }
  require(cue_count==1,"exactly one cue ball required");
  if(s.game=="snooker")require(red_count<=15,"too many reds");
  const auto &cue=*std::find_if(s.balls.begin(),s.balls.end(),[](const Ball&b){return b.kind=="cue";});
  auto &hand=s.game_state.at("cue_ball_in_hand");bool in_hand=boolfield(hand,"active");
  require((cue.status=="in_hand")==in_hand,"cue_ball_in_hand mismatch with cue status");
  if(in_hand)require(has(hand,"zone_id")&&!hand.at("zone_id").is_null(),"in-hand needs zone_id");
  for(std::size_t i=0;i<s.balls.size();i++)if(s.balls[i].on_table){
    for(std::size_t j=0;j<i;j++)if(s.balls[j].on_table)
      require(distance(s.balls[i].pos,s.balls[j].pos)>=2*s.table.ball_radius_m-CONTACT_TOL_M,"overlapping balls: "+s.balls[i].id+", "+s.balls[j].id);
  }
  require(input.at("decision").is_object(),"decision must be object");
  return s;
}

// Distance of the first intersection of a forward ray with an expanded ball.
static double ray_hit(Vec2 origin,Vec2 dir,Vec2 ball,double expanded_radius){
  Vec2 d=ball-origin;double proj=dot(d,dir);
  // An initially touching blocker is hit immediately only when moving into it.
  // The same tolerance is used by the angular half-plane partition below.
  if(norm(d)<=expanded_radius+CONTACT_TOL_M)
    return proj>0?0:std::numeric_limits<double>::infinity();
  if(proj<-expanded_radius)return std::numeric_limits<double>::infinity();
  double discriminant=proj*proj-dot(d,d)+expanded_radius*expanded_radius;
  double disc_tol=64*std::numeric_limits<double>::epsilon()*
      std::max(dot(d,d),expanded_radius*expanded_radius);
  if(discriminant<-disc_tol)return std::numeric_limits<double>::infinity();
  double t=proj-std::sqrt(std::max(0.0,discriminant));
  return t>=-EPS?std::max(0.0,t):std::numeric_limits<double>::infinity();
}
static double wall_hit(const Table& t,Vec2 origin,Vec2 direction){
  // Rectangular rail approximation; pocket-mouth cutouts are not modeled here.
  double xmax=t.length_m/2-t.ball_radius_m,ymax=t.width_m/2-t.ball_radius_m;
  // Callers must establish model applicability; clamp only boundary round-off.
  if(std::abs(origin.x)>xmax+RAY_ORDER_TOL_M||std::abs(origin.y)>ymax+RAY_ORDER_TOL_M)return 0;
  origin.x=std::clamp(origin.x,-xmax,xmax);origin.y=std::clamp(origin.y,-ymax,ymax);
  double best=std::numeric_limits<double>::infinity();
  if(direction.x>0)best=std::min(best,(xmax-origin.x)/direction.x);
  else if(direction.x<0)best=std::min(best,(-xmax-origin.x)/direction.x);
  if(direction.y>0)best=std::min(best,(ymax-origin.y)/direction.y);
  else if(direction.y<0)best=std::min(best,(-ymax-origin.y)/direction.y);
  return best>=0?best:std::numeric_limits<double>::infinity();
}
Visibility line_of_first_contact(const State& s,const Ball& source,const Ball& target){
  Visibility out;require(source.on_table&&target.on_table&&source.id!=target.id,"visibility needs two distinct in-table balls");
  double d=distance(source.pos,target.pos),rr=2*s.table.ball_radius_m;
  out.touching=d<=rr+CONTACT_TOL_M;
  double xmax=s.table.length_m/2-s.table.ball_radius_m;
  double ymax=s.table.width_m/2-s.table.ball_radius_m;
  if(std::abs(source.pos.x)>xmax+RAY_ORDER_TOL_M||std::abs(source.pos.y)>ymax+RAY_ORDER_TOL_M){
    out.model_applicable=false;out.unavailable_reason="source_outside_rectangular_cue_center_domain";return out;
  }
  if(out.touching)return out;
  double angle=std::atan2(target.pos.y-source.pos.y,target.pos.x-source.pos.x);
  double half=std::asin(std::min(1.0,rr/d));
  std::vector<double> edges{-half,half};
  auto add_edge=[&](double delta){
    // Tangent sectors can straddle the signed-angle branch cut.
    for(double shifted:{delta-TAU,delta,delta+TAU})
      if(shifted>-half&&shifted<half)edges.push_back(shifted);
  };
  auto add_point=[&](Vec2 point){
    Vec2 v=point-source.pos;if(norm(v)>EPS)
      add_edge(signed_angle(std::atan2(v.y,v.x)-angle));
  };
  for(const auto &b:s.balls){
    if(!b.on_table||b.id==source.id||b.id==target.id)continue;
    Vec2 offset=b.pos-source.pos;double db=norm(offset);
    if(db<EPS)continue; // near-touching blockers still obstruct their angular sector
    double diff=signed_angle(std::atan2(offset.y,offset.x)-angle);
    double bh=db<=rr+CONTACT_TOL_M?PI/2:std::asin(std::min(1.0,rr/db));
    add_edge(diff-bh);add_edge(diff+bh);
    // First-arrival order can change where the expanded target/blocker circles
    // intersect, even if neither circle begins or ends its angular silhouette.
    Vec2 between=b.pos-target.pos;double separation=norm(between);
    if(separation>EPS&&separation<=2*rr){
      double h=std::sqrt(std::max(0.0,rr*rr-separation*separation/4));
      Vec2 middle{(target.pos.x+b.pos.x)/2,(target.pos.y+b.pos.y)/2};
      Vec2 perpendicular{-between.y/separation,between.x/separation};
      add_point({middle.x+h*perpendicular.x,middle.y+h*perpendicular.y});
      add_point({middle.x-h*perpendicular.x,middle.y-h*perpendicular.y});
    }
  }
  // Target-circle / finite wall-segment intersections are the other places at
  // which target arrival can cross the first wall arrival.
  for(double x:{-xmax,xmax}){
    double offset=x-target.pos.x,h2=rr*rr-offset*offset;
    double h2_tol=64*std::numeric_limits<double>::epsilon()*std::max(rr*rr,offset*offset);
    if(h2>=-h2_tol){double h=std::abs(h2)<=h2_tol?0:std::sqrt(h2);
      for(double y:{target.pos.y-h,target.pos.y+h})
        if(y>=-ymax&&y<=ymax)add_point({x,y});
    }
  }
  for(double y:{-ymax,ymax}){
    double offset=y-target.pos.y,h2=rr*rr-offset*offset;
    double h2_tol=64*std::numeric_limits<double>::epsilon()*std::max(rr*rr,offset*offset);
    if(h2>=-h2_tol){double h=std::abs(h2)<=h2_tol?0:std::sqrt(h2);
      for(double x:{target.pos.x-h,target.pos.x+h})
        if(x>=-xmax&&x<=xmax)add_point({x,y});
    }
  }
  std::sort(edges.begin(),edges.end());
  edges.erase(std::unique(edges.begin(),edges.end(),[](double x,double y){return std::abs(x-y)<ANGLE_TOL_RAD;}),edges.end());
  auto visible=[&](double delta){
    Vec2 direction{std::cos(angle+delta),std::sin(angle+delta)};
    double arrival=ray_hit(source.pos,direction,target.pos,rr);
    if(!std::isfinite(arrival)||arrival>wall_hit(s.table,source.pos,direction)+RAY_ORDER_TOL_M)return false;
    for(const auto &b:s.balls){if(!b.on_table||b.id==source.id||b.id==target.id)continue;
      if(ray_hit(source.pos,direction,b.pos,rr)<arrival-RAY_ORDER_TOL_M)return false;
    }
    return true;
  };
  std::vector<std::pair<double,double>> raw;
  for(std::size_t i=1;i<edges.size();i++){
    double a=edges[i-1],b=edges[i];if(b-a<ANGLE_TOL_RAD)continue;
    if(visible((a+b)/2)){out.visible_fraction+=(b-a)/(2*half);raw.emplace_back(a,b);}
  }
  // Merge adjacent visible angular sectors; split any wrap through 0/2pi.
  std::vector<std::pair<double,double>> merged;
  for(auto [a,b]:raw){
    if(!merged.empty()&&a-merged.back().second<=ANGLE_TOL_RAD)merged.back().second=b;
    else merged.emplace_back(a,b);
  }
  for(auto [a,b]:merged){
    double start=wrap(angle+a),end=wrap(angle+b);
    if(start<=end)out.intervals.push_back({start,end});
    else{out.intervals.push_back({start,TAU});out.intervals.push_back({0,end});}
  }
  std::sort(out.intervals.begin(),out.intervals.end(),[](auto&a,auto&b){return a.min_rad<b.min_rad;});
  out.visible_fraction=std::clamp(out.visible_fraction,0.0,1.0);
  return out;
}
static bool segment_clear(const State& s,Vec2 start,Vec2 end,const std::set<std::string>&exclude){
  double length=distance(start,end);if(length<EPS)return false;
  Vec2 dir=unit(end-start);
  for(const auto &b:s.balls){
    if(!b.on_table||exclude.count(b.id))continue;
    double t=ray_hit(start,dir,b.pos,2*s.table.ball_radius_m);
    if(t<length-1e-6)return false;
  }
  return true;
}
static const Ball* cue_ball(const State& s){
  for(auto &b:s.balls)if(b.kind=="cue")return &b;
  return nullptr;
}
static bool legal_target(const State& s,const Ball& b){
  if(!b.on_table||b.kind=="cue")return false;
  if(s.game=="nine_ball"){
    int minnum=999;
    for(auto &x:s.balls)if(x.on_table&&x.number>0)minnum=std::min(minnum,x.number);
    return b.number==minnum;
  }
  if(s.game=="chinese_eight_ball"){
    const auto &state=s.game_state.at("rule_state").at("chinese_eight_ball");
    if(boolfield(state,"table_open"))return b.number!=8;
    auto group=str(state.at("groups"),s.current_player);
    bool own_remaining=false;
    for(auto &x:s.balls)if(x.on_table&&x.number>0&&x.number!=8){
      if((group=="solid"&&x.number<=7)||(group=="stripe"&&x.number>=9))own_remaining=true;
    }
    if(!own_remaining)return b.number==8;
    return b.number!=8&&((group=="solid"&&b.number<=7)||(group=="stripe"&&b.number>=9));
  }
  auto &state=s.game_state.at("rule_state").at("snooker");
  auto on=str(state,"on");
  if(boolfield(state,"free_ball_available"))return true; // legal selection must be validated by separate free-ball rule handler
  if(on=="red")return b.kind=="red";
  if(on=="color_choice")return b.kind=="color";
  if(on=="respotted_black")return b.color=="black";
  return b.color==on;
}
static Value visibility_json(const Visibility& v){
  Array ranges;for(auto a:v.intervals)ranges.push_back(Object{{"min_rad",a.min_rad},{"max_rad",a.max_rad}});
  return Object{{"touching",v.touching},{"model_applicable",v.model_applicable},
    {"unavailable_reason",v.model_applicable?Value(nullptr):Value(v.unavailable_reason)},
    {"visible_fraction",v.model_applicable?Value(v.visible_fraction):Value(nullptr)},
    {"angle_intervals",std::move(ranges)}};
}
static Value geometry(const State& s){
  Array pairwise,visibility,candidates;
  double r=s.table.ball_radius_m;
  for(std::size_t i=0;i<s.balls.size();i++)if(s.balls[i].on_table)
    for(std::size_t j=i+1;j<s.balls.size();j++)if(s.balls[j].on_table){
      const auto &a=s.balls[i],&b=s.balls[j];double gap=distance(a.pos,b.pos)-2*r;
      pairwise.push_back(Object{{"a",a.id},{"b",b.id},{"center_distance_m",distance(a.pos,b.pos)},
        {"surface_gap_m",gap},{"touching",gap<=CONTACT_TOL_M}});
    }
  auto cue=cue_ball(s);if(cue->on_table){
    for(const auto &target:s.balls){if(!target.on_table||target.kind=="cue")continue;
      Visibility v=line_of_first_contact(s,*cue,target);
      visibility.push_back(Object{{"target_ball_id",target.id},{"legal_initial_target",legal_target(s,target)},
        {"visibility",visibility_json(v)}});
      if(!v.model_applicable)continue;
      if(!legal_target(s,target))continue;
      for(const auto &p:s.table.pockets){
        // Idealized straight-line ghost-ball calculation, not a dynamical pot guarantee.
        Vec2 toward=p.center-target.pos;
        if(norm(toward)<2*r)continue;
        Vec2 travel=unit(toward),ghost=target.pos-travel*(2*r);
        if(std::abs(ghost.x)>s.table.length_m/2-r+1e-7||std::abs(ghost.y)>s.table.width_m/2-r+1e-7)continue;
        Vec2 impact=ghost-cue->pos;if(norm(impact)<EPS)continue;
        double cosine=dot(unit(impact),travel);
        if(cosine<=1e-7)continue;
        if(!segment_clear(s,cue->pos,ghost,{cue->id,target.id}))continue;
        if(!segment_clear(s,target.pos,p.center,{cue->id,target.id}))continue;
        // Ensure ray would first reach the intended ghost point and not the target sooner.
        auto contact=ray_hit(cue->pos,unit(impact),target.pos,2*r);
        if(std::abs(contact-norm(impact))>1e-4)continue;
        candidates.push_back(Object{{"target_ball_id",target.id},{"pocket_id",p.id},
          {"ghost_ball_center_m",vecjson(ghost)},
          {"azimuth_rad",wrap(std::atan2(impact.y,impact.x))},
          {"cut_angle_rad",std::acos(std::clamp(cosine,-1.0,1.0))},
          {"object_travel_m",norm(toward)},
          {"certainty","geometric_centerline_only"}});
      }
    }
  }
  return Object{{"pairwise",std::move(pairwise)},
    {"cue_first_contact_visibility",std::move(visibility)},
    {"straight_pot_candidates",std::move(candidates)},
    {"geometry_model","ideal_spheres_and_rectangular_rails_v0.1"},
    {"contact_tolerance_m",CONTACT_TOL_M},{"ray_order_tolerance_m",RAY_ORDER_TOL_M}};
}

static Value summarize_events(const State& s,const Value& event_log){
  require(event_log.is_array(),"event_log must be an array");
  Array first_contacts,potted;std::set<std::string> firstids,railballs,pottedids;
  std::string cue=cue_ball(s)->id;double first_time=std::numeric_limits<double>::infinity(),prior=-1;
  bool cue_scratch=false,off_table=false;std::string first_event_type;
  std::vector<std::pair<double,std::string>> rails;
  for(const auto &e:event_log.array()){
    double t=num(e,"time_s");require(t>=0&&t+1e-9>=prior,"event_log must be ordered by time");prior=t;
    std::string type=str(e,"type");
    if(type=="ball_ball"){
      std::string a=str(e,"a"),b=str(e,"b");
      require(a!=b,"ball_ball self collision");
      require(std::any_of(s.balls.begin(),s.balls.end(),[&](const Ball&x){return x.id==a;}),"unknown ball in event");
      require(std::any_of(s.balls.begin(),s.balls.end(),[&](const Ball&x){return x.id==b;}),"unknown ball in event");
      if(a==cue||b==cue){
        auto other=a==cue?b:a;
        if(t<first_time-1e-6){first_time=t;firstids.clear();}
        if(std::abs(t-first_time)<=1e-6)firstids.insert(other);
      }
    }else if(type=="ball_cushion"){
      std::string ball=str(e,"ball");
      require(std::any_of(s.balls.begin(),s.balls.end(),[&](const Ball&x){return x.id==ball;}),"unknown ball in cushion event");
      rails.emplace_back(t,ball);railballs.insert(ball);
    }else if(type=="ball_pocket"){
      std::string ball=str(e,"ball");std::string pocket=str(e,"pocket");
      require(std::any_of(s.balls.begin(),s.balls.end(),[&](const Ball&x){return x.id==ball;}),"unknown ball in pocket event");
      require(std::any_of(s.table.pockets.begin(),s.table.pockets.end(),[&](const Pocket&p){return p.id==pocket;}),"unknown pocket in event");
      if(pottedids.insert(ball).second)potted.push_back(Object{{"ball_id",ball},{"pocket_id",pocket},{"time_s",t}});
      if(ball==cue)cue_scratch=true;
    }else if(type=="ball_off_table"){
      std::string ball=str(e,"ball");
      require(std::any_of(s.balls.begin(),s.balls.end(),[&](const Ball&x){return x.id==ball;}),"unknown ball in off-table event");
      off_table=true;
    }else if(type=="cue_strike"||type=="shot_end"){}
    else throw std::runtime_error("unsupported event type: "+type);
  }
  for(const auto &id:firstids)first_contacts.push_back(id);
  bool rail_after=false;for(auto [t,b]:rails)if(t>first_time+1e-6){(void)b;rail_after=true;break;}
  Array rail_ids;for(auto &id:railballs)rail_ids.push_back(id);
  Object summary{{"first_cue_contact_ball_ids",std::move(first_contacts)},
    {"distinct_rail_contact_ball_ids",std::move(rail_ids)},
    {"potted",std::move(potted)},
    {"cue_scratch",cue_scratch},
    {"any_ball_off_table",off_table},
    {"rail_after_first_contact",rail_after}};
  // Conservative preliminary verdict, not a complete official referee.
  std::string status="requires_full_ruleset";std::string reason="special rules, declarations and referee judgement not implemented";
  if(s.stage=="normal"&&s.game_state.at("pending_decision").is_null()){
    const Ball* found=nullptr;
    bool all_legal=!firstids.empty();
    for(auto &id:firstids){
      found=nullptr;for(auto &b:s.balls)if(b.id==id){found=&b;break;}
      if(!found||!legal_target(s,*found))all_legal=false;
    }
    if(cue_scratch||off_table){status="foul_normal_shot";reason="scratch or ball left table";}
    else if(firstids.empty()){status="foul_normal_shot";reason="cue did not contact any object ball";}
    else if(!all_legal){status="foul_normal_shot";reason="first contacted a non-target ball";}
    else if(s.game!="snooker"&&pottedids.empty()&&!rail_after){status="foul_normal_shot";reason="no pot and no rail after first contact";}
    else if(s.game=="nine_ball"&&str(s.game_state.at("rule_state").at("nine_ball"),"push_out_state")=="unavailable"){
      status="legal_normal_shot";reason="basic nine-ball contact and rail/pot checks passed";
    }else if(s.game=="chinese_eight_ball"&&!boolfield(s.game_state.at("rule_state").at("chinese_eight_ball"),"table_open")&&
             !std::any_of(s.balls.begin(),s.balls.end(),[&](const Ball& b){return b.number==8&&pottedids.count(b.id)!=0;})){
      status="legal_normal_shot";reason="basic Chinese eight-ball contact and rail/pot checks passed";
    }else if(s.game=="snooker"&&!boolfield(s.game_state.at("rule_state").at("snooker"),"free_ball_available")&&pottedids.empty()){
      status="legal_normal_shot";reason="basic snooker first-contact check passed";
    }
  }
  summary.emplace("preliminary_verdict",Object{{"status",status},{"reason",reason},
      {"is_complete_referee",false}});
  return summary;
}
Value analyze(const Value& input){
  auto s=parse_state(input);
  Object output{{"protocol","casp/1.0"},{"request_id",s.request_id},
    {"implementation","casp-cpp/0.1.2"},
    {"analysis",Object{{"static",geometry(s)}}}};
  if(auto events=input.find("event_log")){
    auto &analysis=std::get<Object>(output.at("analysis").data);
    analysis.emplace("dynamic",summarize_events(s,*events));
  }
  return output;
}
} // namespace casp
