#pragma once
#include "casp/json.hpp"
#include <string>
#include <vector>

namespace casp {
struct Vec2 {double x{},y{};};
struct AngleInterval {double min_rad{},max_rad{};};
struct Visibility {
  bool touching=false;
  bool model_applicable=true;
  std::string unavailable_reason;
  double visible_fraction=0;
  std::vector<AngleInterval> intervals;
};
struct Ball {std::string id,kind,status,color;int number=-1;Vec2 pos;bool on_table=false;};
struct Pocket {std::string id;Vec2 center;double entry_width_m=0;};
struct Table {double length_m=0,width_m=0,ball_radius_m=0;std::vector<Pocket> pockets;};
struct State {std::string request_id,game,stage,current_player;Table table;std::vector<Ball> balls;json::Value rules,game_state;};
State parse_state(const json::Value& input);
Visibility line_of_first_contact(const State& s, const Ball& source, const Ball& target);
json::Value analyze(const json::Value& input);
} // namespace casp
