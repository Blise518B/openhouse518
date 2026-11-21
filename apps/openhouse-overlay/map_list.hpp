// 518: the devices and base stations listed left of the room map. A click on one keeps its links
// drawn on the map, as a click on its marker does; pointing at one shows them for the moment. Each
// device's line says what it is doing right now (tracking, hidden for a moment, lost, off), and
// under the list the one in focus has its base stations by name: which it tracks from, how much
// light each gives, and what of the room plan stands in the way.
//
// The map and the list share one focus (this file): views.cpp reads `pinned` and `hovered` and
// tells back what it drew (Rows); ui.cpp shows the list (Panel) and its switch. Nothing runs while
// the room map isn't shown.
#pragma once
#include <string>
#include <vector>

#include <imgui.h>

#include "telemetry_client.hpp"

namespace openhouse::viewer {

struct MapFocusRow {
  std::string name;           // the base station (a device in focus) or the device (a base station in focus)
  const char* text = "";      // "main", "used", "lights it, not used", ...
  double sensors = -1;        // lit by it in the last half second; -1 no light now
  std::string behind;         // what stands between them: a block's name, "the body"; "" nothing
  ImVec4 color{1, 1, 1, 1};
};

class MapFocus {
 public:
  std::string pinned;   // the device or base station whose links stay drawn
  std::string hovered;  // the one pointed at in the list this frame; "" none
  bool open = true;     // the list is shown (not saved)

  // views.cpp, each frame: the links it drew for `serial` ("" none), to fill in.
  std::vector<MapFocusRow>& Rows(const std::string& serial, std::size_t count);
  // ui.cpp, before the map's own child: the list, as high as the map (ImGui's meaning of
  // `height`). True: a setting it shows changed (save).
  bool Panel(const State& s, float height);

 private:
  std::string shown_;  // whose rows these are
  std::vector<MapFocusRow> rows_;
};

// The one focus the map and the list share.
MapFocus& TheMapFocus();

}  // namespace openhouse::viewer
