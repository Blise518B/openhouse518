// 518: the room map's camera, as much of it as a feature drawing on the map needs (views.cpp
// has the camera itself; trace_ui.hpp and track_log_ui.hpp draw through this).
#pragma once
#include <array>

#include <imgui.h>

namespace openhouse::viewer {

struct MapView {
  const void* camera = nullptr;
  bool (*project)(const void* camera, const std::array<double, 3>& world, ImVec2* out) = nullptr;  // false: behind the camera
  bool Project(const std::array<double, 3>& world, ImVec2* out) const { return project(camera, world, out); }
};

}  // namespace openhouse::viewer
