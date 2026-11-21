// 518: SteamVR's input for trace mode (outline.hpp): the trigger of the controller that traces
// as the pen, and a buzz in that hand when the pen goes down or comes up.
//
// The driver's telemetry carries no buttons, so this goes through SteamVR's own input: an action
// manifest with one "pen" action and one "buzz" action per hand, written beside the program
// (input/) and bound to the trigger by default; SteamVR's controller bindings can move it to
// another button. The dashboard overlay is SteamVR's client anyway (TraceInput); the desktop window
// becomes one only while a trace wants the trigger (DesktopPen). A tracker has no trigger and
// traces with Tracer::Pen::HoldStill.
#pragma once
#include <cstdint>
#include <string>

namespace openhouse::overlay {

class TraceInput {
 public:
  // After VR_Init, once: writes the manifest and hands it to SteamVR. False: no trigger to read
  // (Error() says why), trace mode then holds still.
  bool Start();
  bool Ready() const { return ready_; }
  const std::string& Error() const { return error_; }

  // While trace mode is on, once per loop: reads both triggers, plays what Buzz still owes.
  void Update(double now);
  bool Held(const std::string& hand) const { return hand == "left_hand" ? left_ : hand == "right_hand" ? right_ : false; }
  // `times` short buzzes in that hand ("left_hand" / "right_hand").
  void Buzz(const std::string& hand, int times, double now);

 private:
  void Pulse(const std::string& hand);

  bool ready_ = false, left_ = false, right_ = false;
  std::string error_;
  uint64_t set_ = 0, penLeft_ = 0, penRight_ = 0, buzzLeft_ = 0, buzzRight_ = 0;
  std::string owedHand_;
  int owed_ = 0;
  double nextBuzz_ = 0;
};

// The desktop window's pen. The window is no SteamVR client: while a trace wants the trigger it
// joins the running SteamVR as a background app (that never starts SteamVR), reads the same
// actions, and leaves again when the trace ends. No SteamVR, or no input from it: Possible() turns
// false for a few seconds and the trace goes on by holding still.
class DesktopPen {
 public:
  ~DesktopPen() { Leave(); }
  // Once per loop. wanted: a trace with the trigger as its pen is on.
  void Tick(bool wanted, double now);
  bool Possible(double now) const { return now >= failedUntil_; }
  bool Held(const std::string& hand) const { return joined_ && input_.Held(hand); }
  void Buzz(const std::string& hand, int times, double now) { if (joined_) input_.Buzz(hand, times, now); }

 private:
  void Leave();

  TraceInput input_;
  bool joined_ = false;
  double failedUntil_ = 0;
};

}  // namespace openhouse::overlay
