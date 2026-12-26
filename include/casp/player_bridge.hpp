#pragma once
#include "casp/core.hpp"

namespace casp::bridge {
// A geometry-only adapter for the archived billiards/1.0 DEMO assets.
// Does not execute moves, assess fouls, or act as a referee.
Vec2 player_to_casp(Vec2 player_xy, double width_m, double length_m);
Vec2 casp_to_player(Vec2 casp_xy, double width_m, double length_m);
double player_angle_to_casp(double player_angle_rad);
double casp_angle_to_player(double casp_angle_rad);
std::vector<AngleInterval> casp_intervals_to_player(const std::vector<AngleInterval>& intervals);
json::Value make_casp_geometry_request(const json::Value& session,
                                       const json::Value& observation,
                                       const json::Value& config);
json::Value analyze_player_observation(const json::Value& session,
                                       const json::Value& observation,
                                       const json::Value& config);
} // namespace casp::bridge
