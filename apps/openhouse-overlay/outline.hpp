// 518: outlines traced by hand, for the room plan (room_plan.hpp).
//
// In trace mode a device held in the hand is the pen: where it goes while the pen is down is
// recorded as strokes, and the strokes are kept as an outline on the room map: the contour of a
// piece of furniture as it really stands, to set the plan's blocks against or to make one from.
//
// The pen is down while the controller's trigger is held (trace_input.hpp: the SteamVR dashboard
// overlay only) or, with no trigger to read (a tracker, the desktop window), from where the hand
// was held still for a moment until it is held still again.
//
// Points are in the plan's own frame (room_plan.hpp, hung on two base stations) with heights from
// anchor A, not from the floor: a room reset or a floor set later moves nothing.
//
// Nothing here knows ImGui, OpenVR or the telemetry: the recorder is fed points and a clock
// (outline_test.cpp runs it without any of them).
#pragma once
#include <array>
#include <cstddef>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

namespace openhouse::viewer {

using Vec3 = std::array<double, 3>;
using Stroke = std::vector<Vec3>;

double Length(const Stroke& stroke);
// Fewer points for the same line: none of those left out lies farther than `tolerance` from it
// (Ramer-Douglas-Peucker).
void Simplify(Stroke* stroke, double tolerance);

struct Outline {
  std::string name = "Outline";
  std::vector<Stroke> strokes;              // as traced: x, height above anchor A, z
  double x = 0, z = 0, up = 0, yawDeg = 0;  // moved and turned since, by hand
  Vec3 pivot{};                             // what it turns about: the middle of its points

  void SetPivot();  // after its strokes changed
  // A traced point where the outline is now. Made once per outline, used per point.
  struct Placement {
    double c = 1, s = 0;
    Vec3 pivot{}, shift{};
    Vec3 Of(const Vec3& p) const {
      const double dx = p[0] - pivot[0], dz = p[2] - pivot[2];
      return {pivot[0] + dx * c + dz * s + shift[0], p[1] + shift[1], pivot[2] - dx * s + dz * c + shift[2]};
    }
  };
  Placement Placed() const;
  std::size_t Points() const;
  double Length() const;
};

// The tightest upright box around an outline where it is now: what a block made from it takes.
// Its middle, sizes and turn as a Block's (room_plan.hpp); low and high above anchor A.
struct Footprint {
  bool valid = false;
  double x = 0, z = 0, w = 0, d = 0, yawDeg = 0, low = 0, high = 0;
};
Footprint Fit(const Outline& outline);

// overlay.json, "room" > "outlines". A stroke is one string of whole millimetres, "x y z x y z":
// a line of the file per stroke instead of one per number.
nlohmann::json OutlinesToJson(const std::vector<Outline>& outlines);
std::vector<Outline> OutlinesFromJson(const nlohmann::json& j);

// Trace mode's recorder: samples of the pen in, strokes out.
class Tracer {
 public:
  enum class Pen { HoldStill, Trigger };
  enum class Event { None, Down, Up, UpNothing };  // UpNothing: too short to keep

  static constexpr double kRestRadius = 0.03;  // m: the hand is still while it stays within this
  static constexpr double kDownAfter = 1.0;    // s still: the pen goes down (HoldStill)
  static constexpr double kUpAfter = 1.5;      // s still after moving: the pen comes up (HoldStill)
  static constexpr double kIdleAfter = 5.0;    // s down without moving: up again, nothing kept (HoldStill)
  static constexpr double kLeave = 0.15;       // m: the hand leaves where it was before it can start a stroke
  static constexpr double kStep = 0.01;        // m between recorded points
  static constexpr double kMinStroke = 0.10;   // m: a shorter stroke is dropped
  static constexpr double kTolerance = 0.012;  // m: Simplify, when a stroke ends
  static constexpr double kLostAfter = 2.0;    // s without tracking: the pen comes up
  static constexpr std::size_t kMaxPoints = 6000, kMaxStrokes = 64;

  void Start(std::string serial, Pen pen);  // trace mode on, nothing traced yet
  void Stop();                              // off; what was traced is dropped
  std::vector<Stroke> Take();               // off; the finished strokes
  bool On() const { return on_; }
  const std::string& Serial() const { return serial_; }
  Pen PenKind() const { return pen_; }
  // The trigger can't be read after all: the trace goes on by holding still, what is kept stays.
  void HoldStillInstead() {
    if (!on_ || pen_ == Pen::HoldStill) return;
    if (down_) Lift();
    pen_ = Pen::HoldStill;
    haveRest_ = false;
  }

  // One sample of the pen. now: the sample's time (s); p: where it is, in the plan's frame;
  // tracked: p is a real pose (not a guess while hidden); held: the trigger (Pen::Trigger).
  Event Feed(double now, const Vec3& p, bool tracked, bool held);

  bool Down() const { return down_; }
  bool Moving() const { return down_ && moved_; }  // a stroke is growing
  bool HaveAt() const { return haveAt_; }
  const Vec3& At() const { return at_; }  // the pen's last tracked place
  const std::vector<Stroke>& Strokes() const { return strokes_; }
  const Stroke& Current() const { return current_; }  // the stroke under way, not simplified yet
  double CurrentLength() const { return currentLength_; }
  double Drawn() const { return finishedLength_ + currentLength_; }  // m, all of it
  void RemoveLastStroke();

 private:
  Event Lift();
  void Append(const Vec3& p);

  bool on_ = false, down_ = false, moved_ = false;
  bool haveAt_ = false, haveRest_ = false, haveLeave_ = false;
  std::string serial_;
  Pen pen_ = Pen::HoldStill;
  Vec3 at_{}, restAt_{}, leave_{};
  double restSince_ = 0, last_ = 0, lastTracked_ = 0;
  std::size_t restIndex_ = 0;  // current_'s size when the hand last came to rest
  std::vector<Stroke> strokes_;
  Stroke current_;
  double currentLength_ = 0, finishedLength_ = 0;
};

}  // namespace openhouse::viewer
