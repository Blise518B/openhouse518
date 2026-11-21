// 518: trace mode in the UI (outline.hpp): the "Outlines" section of the room plan's panel
// (switching trace mode on, what the pen is doing, an outline's name, place and turn, a block
// made from it) and the outlines on the room map.
//
// Everything of the feature that draws lives here; the rest of the app calls four things:
// Poll (ui.cpp, per telemetry poll), Panel (ui.cpp, in the room plan's panel), Draw (views.cpp,
// on the map) and, from both loops, SetTriggers / TakeBuzz (main.cpp).
#pragma once
#include <string>

#include <imgui.h>

#include "map_view.hpp"
#include "outline.hpp"
#include "room_plan.hpp"
#include "telemetry_client.hpp"

namespace openhouse::viewer {

class TraceMode {
 public:
  bool On() const { return tracer_.On(); }
  const Tracer& Recorder() const { return tracer_; }  // the strokes, for whoever else shows them (vr_view.hpp)

  // Both loops: whether SteamVR's triggers can be read, and which are held.
  void SetTriggers(bool readable, bool left, bool right) { readable_ = readable; left_ = left; right_ = right; }
  // A trace is on with the trigger as its pen: the desktop window joins SteamVR for it (trace_input.hpp).
  bool WantsTrigger() const { return tracer_.On() && tracer_.PenKind() == Tracer::Pen::Trigger; }
  // The hand of the controller that traces ("left_hand", "right_hand"; "" a tracker), and the
  // buzzes it is owed since the last call.
  const std::string& Hand() const { return hand_; }
  int TakeBuzz() { const int n = buzz_; buzz_ = 0; return n; }

  // Per telemetry poll: the traced device's pose to the recorder, a sound for what the pen did.
  void Poll(bool connected, const State& s);
  // The room plan panel's section. towardName: the base station the plan's z points at.
  // True: the plan changed (save it).
  bool Panel(const State& s, const PlanFrame& frame, const std::string& towardName);
  // On the room map, under the device markers.
  void Draw(ImDrawList* draw, const MapView& view, const PlanFrame& frame) const;

 private:
  const Device* Chosen(const State& s) const;  // the device the next trace is made with
  bool Save();                                 // the strokes kept so far become an outline; trace mode off
  bool MakeBlock(const Outline& o, const PlanFrame& frame);
  bool TriggerFor(const Device* d) const;      // its trigger can be the pen

  Tracer tracer_;
  bool readable_ = false, left_ = false, right_ = false;
  std::string hand_;
  int buzz_ = 0;
  double lastState_ = -1;   // the driver's time of the state fed last
  bool tracked_ = false;    // the traced device, in that state
  std::string with_;        // the device chosen in the panel ("": the right hand)
  bool holdStill_ = false;  // the pen chosen in the panel: hold still although a trigger could be read
  bool noTrigger_ = false;  // this trace began with the trigger and lost it: say so
  int nameFor_ = -2;        // the outline the name field edits
  char name_[48] = "";
  bool fromEnvironment_ = false;
  double saveAfter_ = 0, saveFrom_ = -1;  // OPENHOUSE_OVERLAY_TRACE (testing): seconds until it saves on its own
};

// The one trace mode every part of the app talks to.
TraceMode& TheTrace();

}  // namespace openhouse::viewer
