#include "casp/core.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

using casp::Ball;
using casp::State;
using casp::Vec2;
using casp::Visibility;
using casp::json::Value;
constexpr double PI=3.1415926535897932384626433832795;
constexpr double TAU=2*PI;
constexpr double R=.028575;
constexpr double CONTACT_TOL=1e-6;
static int assertions=0;
static std::size_t ray_comparisons=0;

static void yes(bool value,const std::string& label){
  if(!value)throw std::runtime_error("FAIL: "+label);
  ++assertions;
}
static double wrap(double x){x=std::fmod(x,TAU);return x<0?x+TAU:x;}
static double distance(Vec2 a,Vec2 b){return std::hypot(a.x-b.x,a.y-b.y);}
static State layout(std::initializer_list<Vec2> positions){
  State s;s.game="nine_ball";s.table.length_m=2.54;s.table.width_m=1.27;s.table.ball_radius_m=R;
  int i=0;
  for(Vec2 p:positions){
    Ball b;b.id=i==0?"cue":"b"+std::to_string(i);b.kind=i==0?"cue":"numbered";
    b.status="on_table";b.on_table=true;b.pos=p;b.number=i==0?-1:i;
    s.balls.push_back(b);++i;
  }
  return s;
}
static bool contains(const Visibility& v,double angle){
  angle=wrap(angle);
  for(auto range:v.intervals)if(angle>=range.min_rad&&angle<=range.max_rad)return true;
  return false;
}
static bool near_endpoint(const Visibility& v,double angle){
  for(auto interval:v.intervals)for(double endpoint:{interval.min_rad,interval.max_rad})
    if(std::abs(std::atan2(std::sin(angle-endpoint),std::cos(angle-endpoint)))<1e-8)return true;
  return false;
}

// Independent per-ray oracle, using cross products instead of the production
// angular partition. It checks the same documented contact/tie conventions.
static double hit(Vec2 origin,Vec2 centre,double angle){
  double dx=centre.x-origin.x,dy=centre.y-origin.y;
  double ux=std::cos(angle),uy=std::sin(angle),projection=dx*ux+dy*uy;
  if(std::hypot(dx,dy)<=2*R+CONTACT_TOL)
    return projection>0?0:std::numeric_limits<double>::infinity();
  double perpendicular=dx*uy-dy*ux;
  double discriminant=4*R*R-perpendicular*perpendicular;
  if(discriminant<0)return std::numeric_limits<double>::infinity();
  double arrival=projection-std::sqrt(discriminant);
  return arrival>=0?arrival:std::numeric_limits<double>::infinity();
}
static bool oracle(const State& s,double angle){
  Vec2 source=s.balls[0].pos;
  double dx=std::cos(angle),dy=std::sin(angle);
  double xmax=s.table.length_m/2-R,ymax=s.table.width_m/2-R;
  double exit=std::numeric_limits<double>::infinity();
  if(dx>0)exit=std::min(exit,(xmax-source.x)/dx);
  else if(dx<0)exit=std::min(exit,(-xmax-source.x)/dx);
  if(dy>0)exit=std::min(exit,(ymax-source.y)/dy);
  else if(dy<0)exit=std::min(exit,(-ymax-source.y)/dy);
  double target=hit(source,s.balls[1].pos,angle);
  if(!std::isfinite(target)||target>exit+1e-10)return false;
  for(std::size_t i=2;i<s.balls.size();++i)
    if(hit(source,s.balls[i].pos,angle)<target-1e-10)return false;
  return true;
}
static void compare_rays(const State& s,const std::string& label){
  auto v=casp::line_of_first_contact(s,s.balls[0],s.balls[1]);
  yes(v.model_applicable&&!v.touching,label+" applicable");
  double angle=std::atan2(s.balls[1].pos.y-s.balls[0].pos.y,s.balls[1].pos.x-s.balls[0].pos.x);
  double half=std::asin(2*R/distance(s.balls[0].pos,s.balls[1].pos));
  auto compare=[&](double a){
    if(near_endpoint(v,a))return; // Interval endpoints encode closure, not isolated tangency events.
    ++ray_comparisons;
    if(contains(v,a)!=oracle(s,a))
      throw std::runtime_error("ray mismatch: "+label+" angle="+std::to_string(a));
  };
  for(int i=0;i<400;++i)compare(angle-half+(2*half)*(i+.5)/400);
  for(int i=0;i<128;++i)compare(TAU*(i+.5)/128);
  yes(v.visible_fraction>=0&&v.visible_fraction<=1,label+" fraction bounded");
}

static Value input(const State& s){
  using O=Value::Object;using A=Value::Array;
  A pockets;
  int index=0;
  for(double x:{-1.27,0.0,1.27})for(double y:{-.635,.635})
    pockets.push_back(O{{"id","p"+std::to_string(index++)},{"center_m",A{x,y}},{"entry_width_m",.11}});
  A balls;
  for(const auto& b:s.balls){
    O item{{"id",b.id},{"kind",b.kind},{"status",b.status},{"pos_m",A{b.pos.x,b.pos.y}}};
    if(b.kind=="numbered")item.emplace("number",b.number);
    balls.push_back(item);
  }
  return O{{"protocol","casp/1.0"},{"request_id","geometry-regression"},
    {"environment",O{{"mode","inline"},{"table",O{{"bed",O{{"length_m",2.54},{"width_m",1.27}}},{"pockets",pockets}}},
                     {"ball_model",O{{"radius_m",R}}}}},
    {"balls",balls},{"rules",O{{"game","nine_ball"},{"profile","wpa.nine_ball"},{"edition","2025-09-15"}}},
    {"game_state",O{{"match",O{{"players",A{"p1","p2"}}}},{"current_player_id","p1"},{"stage","normal"},
      {"cue_ball_in_hand",O{{"active",false},{"zone_id",nullptr}}},{"pending_decision",nullptr},
      {"rule_state",O{{"nine_ball",O{{"push_out_state","unavailable"},{"consecutive_fouls",O{{"p1",0},{"p2",0}}}}}}}}},
    {"decision",O{{"kind","shot"}}}};
}

int main(){try{
  auto s=layout({{-.7,0},{0,0},{0,.07}});
  auto v=casp::line_of_first_contact(s,s.balls[0],s.balls[1]);
  double half=std::asin(2*R/.7);
  double intersection_angle=std::atan2(.035,.7-std::sqrt(4*R*R-.035*.035));
  yes(!contains(v,.06),"expanded-circle front intersection blocks .06 radians");
  yes(contains(v,.04),"visible side of circle intersection remains visible");
  yes(std::abs(v.intervals.front().max_rad-intersection_angle)<1e-10,"exact front-intersection angular boundary");
  yes(std::abs(v.visible_fraction-(half+intersection_angle)/(2*half))<1e-9,"partial visible fraction");
  yes(v.intervals.size()==2,"zero-angle wrap splits output intervals");
  compare_rays(s,"circle crossing");

  for(auto& b:s.balls){b.pos.x=-b.pos.x;b.pos.y=-b.pos.y;}
  v=casp::line_of_first_contact(s,s.balls[0],s.balls[1]);
  yes(!contains(v,PI+.06)&&contains(v,PI+.04),"half-turn symmetry");
  compare_rays(s,"half-turn crossing");
  s=layout({{-.7,0},{0,0},{0,-.07}});
  v=casp::line_of_first_contact(s,s.balls[0],s.balls[1]);
  yes(!contains(v,TAU-.06)&&contains(v,TAU-.04),"mirror symmetry across zero");
  compare_rays(s,"mirror crossing");

  const double xmax=2.54/2-R,ymax=1.27/2-R;
  for(Vec2 target:std::vector<Vec2>{{xmax+.04,.1},{-xmax-.04,.1},{.1,ymax+.04},{.1,-ymax-.04},{xmax+.02,ymax+.02}}){
    s=layout({{0,0},target});v=casp::line_of_first_contact(s,s.balls[0],s.balls[1]);
    yes(v.visible_fraction>0&&v.visible_fraction<1,"wall clips the expanded target circle");
    compare_rays(s,"wall/circle intersection");
  }
  s=layout({{0,0},{xmax+2*R,0}});
  v=casp::line_of_first_contact(s,s.balls[0],s.balls[1]);
  yes(v.visible_fraction<1e-8,"isolated wall tangency has zero angular measure");
  s=layout({{xmax,0},{0,0}});compare_rays(s,"source on right rail");
  s=layout({{xmax,ymax},{0,0}});compare_rays(s,"source at rectangular corner inward");
  s=layout({{xmax,ymax},{xmax-.08,ymax+.05}});compare_rays(s,"source at rectangular corner direction split");
  s=layout({{xmax,0},{xmax+.03,.1}});compare_rays(s,"source at rail direction split");
  s=layout({{xmax+1e-4,0},{0,0}});
  v=casp::line_of_first_contact(s,s.balls[0],s.balls[1]);
  yes(!v.model_applicable&&!v.unavailable_reason.empty(),"outside-source geometry is explicitly unavailable");
  auto output=casp::analyze(input(s));
  const auto& static_output=output.at("analysis").at("static");
  yes(static_output.at("cue_first_contact_visibility").array()[0].at("visibility").at("visible_fraction").is_null(),
      "outside-source visibility is not fabricated as a known fraction");
  yes(static_output.at("straight_pot_candidates").array().empty(),"no candidates from unsupported source position");

  for(double gap:{-5e-7,0.0,5e-7,5e-6}){
    s=layout({{-.7,0},{-.7+2*R+gap,0}});
    output=casp::analyze(input(s));
    const auto& st=output.at("analysis").at("static");
    bool pair=st.at("pairwise").array()[0].at("touching").boolean();
    bool visibility=st.at("cue_first_contact_visibility").array()[0].at("visibility").at("touching").boolean();
    yes(pair==visibility,"pairwise and visibility contact tolerances agree");
    yes(pair==(gap<=CONTACT_TOL),"contact tolerance has documented metre units");
  }
  s=layout({{-.7,0},{-.7+2*R-2e-6,0}});
  bool rejected=false;try{(void)casp::parse_state(input(s));}catch(const std::exception&){rejected=true;}
  yes(rejected,"overlap beyond shared tolerance rejected");
  for(double gap:{-5e-7,0.0,5e-7,2e-6}){
    s=layout({{0,0},{.5,0},{0,2*R+gap}});
    compare_rays(s,"initial blocker contact");
    v=casp::line_of_first_contact(s,s.balls[0],s.balls[1]);
    yes(!contains(v,.04)&&contains(v,TAU-.04),"touching blocker inward/away directions");
  }
  s=layout({{-.7,0},{0,0},{.3,0}});compare_rays(s,"blocker behind target");
  s=layout({{-.7,0},{0,0},{0,4*R}});compare_rays(s,"expanded circles externally tangent");
  s=layout({{-.7,0},{0,0},{-.3,0}});compare_rays(s,"fully blocked");
  s=layout({{-.7,0},{0,0},{0,.07},{.1,-.06}});
  auto original=casp::line_of_first_contact(s,s.balls[0],s.balls[1]);
  std::swap(s.balls[2],s.balls[3]);
  auto reordered=casp::line_of_first_contact(s,s.balls[0],s.balls[1]);
  yes(std::abs(original.visible_fraction-reordered.visible_fraction)<1e-12,"blocker order invariant");
  compare_rays(s,"multiple blockers");

  std::mt19937 rng(20261017);
  std::uniform_real_distribution<double> px(-1.1,1.1),py(-.45,.45);
  for(int trial=0;trial<200;++trial){
    s=layout({});int count=2+static_cast<int>(rng()%7);
    for(int i=0;i<count;++i){
      Vec2 p;
      bool clear=false;
      for(int attempt=0;attempt<1000&&!clear;++attempt){
        p={px(rng),py(rng)};clear=true;
        for(const auto& b:s.balls)if(distance(p,b.pos)<2*R+.002)clear=false;
      }
      if(!clear)throw std::runtime_error("could not generate separated fixture");
      Ball b;b.id=i==0?"cue":"b"+std::to_string(i);b.kind=i==0?"cue":"numbered";
      b.status="on_table";b.on_table=true;b.pos=p;b.number=i;
      s.balls.push_back(b);
    }
    compare_rays(s,"deterministic generated layout "+std::to_string(trial));
  }
  std::cout<<"PASS: "<<assertions<<" geometry assertions; "<<ray_comparisons<<" independent ray comparisons\n";
  return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
