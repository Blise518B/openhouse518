// 518: the room plan inside VR: its blocks, its outlines and a trace under way as panels in
// SteamVR's world, where they stand in the room, in any game; and blocks grabbed there with a
// controller (vr_scene.hpp has the geometry, the fit and the grab; this is the SteamVR side).
//
// Only the dashboard overlay can do it (the desktop window is no SteamVR client): it reads the
// headset's and the devices' poses from SteamVR, finds where the driver's room is in the play
// space, and keeps a pool of world overlays for the panels. Nothing is asked of SteamVR while
// nothing is shown, and a panel that hasn't changed is not sent again.
//
// The rest of the app calls: Panel (ui.cpp, in the room plan's panel), TakeChanged (ui.cpp, to
// save a block moved in VR), and from the dashboard overlay's loop Start / Tick / Stop and the
// small getters (main.cpp).
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "telemetry_client.hpp"
#include "vr_scene.hpp"

namespace openhouse::overlay {

class VrView {
 public:
  static constexpr std::size_t kMaxPanels = 64;  // SteamVR has 128 overlays for every program together

  // The room plan panel's "In VR" section, in either window. True: the plan changed (save it).
  bool Panel();

  // ---- the dashboard overlay's loop ----
  void Start();  // after VR_Init
  void Stop();   // before VR_Shutdown: takes the panels out of the world
  // triggers: SteamVR's input can be read (trace_input.hpp); left, right: held now.
  void Tick(double now, bool connected, const viewer::State& s, bool triggers, bool left, bool right);
  bool WantsTriggers() const { return started_ && grab_; }  // grabbing is on: read the triggers
  bool Fast() const { return fast_; }                       // a trace or grabbing is shown: don't idle
  bool TakeChanged() { const bool c = changed_; changed_ = false; return c; }  // a block was let go of
  std::string TakeBuzz() { std::string hand; hand.swap(buzz_); return hand; }  // the hand that just grabbed

 private:
  struct Slot {  // one world overlay, and what it was last told
    uint64_t handle = 0;
    bool made = false, shown = false;
    int pxW = 0, pxH = 0;
    uint32_t fill = 0, edge = 0;
    float width = 0;
    float m[12] = {};
  };
  void Pairs(double now, const viewer::State& s, const void* poses);
  void Apply(double now);
  void HideAll();

  bool started_ = false, grab_ = false, fast_ = false, changed_ = false, triggers_ = false;
  std::string buzz_;
  viewer::RoomToPlay fit_;
  viewer::RoomMap drawn_;  // the fit the panels are placed with: follows fit_ in steps, not in jitter
  bool haveDrawn_ = false;
  viewer::BlockGrab grabber_;
  std::vector<Slot> slots_;
  std::vector<viewer::Quad> quads_;
  std::vector<uint8_t> pixels_;
  std::vector<std::string> serials_;  // SteamVR's device index -> serial
  viewer::Stroke live_;               // the stroke under way, coarse
  std::size_t liveFrom_ = 0;          // its length in points when live_ was made
  double nextWork_ = 0, nextPair_ = 0, nextSerials_ = 0, nextLive_ = 0, retryAt_ = 0;
  int offStreak_ = 0;
  std::size_t shown_ = 0, leftOut_ = 0;
  bool full_ = false;  // SteamVR gave no more overlays
};

// The one of the process.
VrView& TheVrView();

}  // namespace openhouse::overlay
