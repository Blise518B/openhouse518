// 518: the tracking record in the UI (track_log.hpp): recording it while the driver runs, and
// on the room map the places where devices lost tracking (how they were turned, which base
// stations they had) and the floor coloured by how tracking went there.
//
// One process records: whichever of the dashboard overlay and the desktop window started first
// (the overlay, when SteamVR starts both). The other shows the recorder's file. A session is
// saved once a minute and when the program ends, as <settings folder>/tracking/<start>.json;
// the newest 60 are kept.
//
// The rest of the app calls three things, each one line marked `// 518`: Poll (ui.cpp), Panel
// (ui.cpp, in the room plan's panel) and Draw (views.cpp, on the map).
#pragma once
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

#include <imgui.h>

#include "map_view.hpp"
#include "room_plan.hpp"
#include "telemetry_client.hpp"
#include "track_log.hpp"

namespace openhouse::viewer {

class Tracking {
 public:
  ~Tracking();  // what was recorded since the last save is saved

  void Poll(double now, bool connected, const State& s);
  // The driver's log as the client holds it (`received`: lines ever received): what of the new
  // lines is worth keeping goes into the record. stateTime: the driver's clock of the latest state.
  void Notes(const std::deque<LogLine>& logs, uint64_t received, double stateTime);
  void Panel(const State& s);
  // On the room map, under the device markers. hovered: the mouse is over the map.
  void Draw(ImDrawList* draw, const MapView& view, const PlanFrame& frame, const State& s, bool hovered);

 private:
  enum class Colour { Hidden, Stations, OneStation };
  struct Tile { int ix = 0, iz = 0; ImU32 colour = 0; };

  const TrackSession& Shown() const { return viewing_.empty() && recorder_ ? record_.session : loaded_; }
  void Decide(double now);    // whether this process records; this session's file
  void ListFiles();
  void Retile(const TrackSession& session);

  bool decided_ = false, recorder_ = false;
  TrackRecorder record_;
  std::string folder_, file_;
  double nextSave_ = 0, nextFollow_ = 0, lastState_ = -1;
  uint64_t notesSeen_ = 0;

  // What the map shows.
  bool show_ = false, losses_ = true;
  Colour colour_ = Colour::Hidden;
  std::string device_, base_;  // "": every device; the base station of Colour::OneStation
  float longerThan_ = 0.3f;    // s: shorter losses are left off the map
  std::string viewing_;        // an earlier session's file; "": this session
  TrackSession loaded_;        // that file, or the recorder's when this process doesn't record
  std::vector<std::string> files_;
  std::vector<Tile> tiles_;    // the floor's colours, made anew twice a second
  double tilesAt_ = -1;
  bool opened_ = false, pointNewest_ = false;  // OPENHOUSE_OVERLAY_TRACKING (testing)
};

// The one of the process.
Tracking& TheTracking();

}  // namespace openhouse::viewer
