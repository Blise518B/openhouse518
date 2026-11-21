// 518: the outline recorder's own test (outline.hpp): the pen, a stroke's clean-up, the box
// around an outline, the settings file. No ImGui, no OpenVR, no driver: `build-518.bat test`.
#include "outline.hpp"

#include <nlohmann/json.hpp>

#include <cmath>
#include <cstdio>
#include <vector>

using namespace openhouse::viewer;

namespace {
int g_failed = 0;

void Check(bool ok, const char* what) {
  if (!ok) { std::printf("FAILED: %s\n", what); ++g_failed; }
}

bool Near(double a, double b, double within) { return std::abs(a - b) <= within; }

// A hand at 20 samples a second (the driver's telemetry): rests, and walks straight lines.
struct Hand {
  Tracer* tracer;
  double now = 0;
  Vec3 at{};
  std::vector<Tracer::Event> events;

  void Feed(bool tracked = true, bool held = false) {
    const Tracer::Event e = tracer->Feed(now, at, tracked, held);
    if (e != Tracer::Event::None) events.push_back(e);
    now += 0.05;
  }
  void Rest(double seconds, bool held = false) {
    for (int i = 0; i < int(seconds * 20); ++i) Feed(true, held);
  }
  void Walk(const Vec3& to, double speed, bool held = false) {
    const Vec3 from = at;
    const double length = std::sqrt((to[0] - from[0]) * (to[0] - from[0]) + (to[1] - from[1]) * (to[1] - from[1]) + (to[2] - from[2]) * (to[2] - from[2]));
    const int steps = std::max(1, int(length / speed * 20));
    for (int i = 1; i <= steps; ++i) {
      const double t = double(i) / steps;
      at = {from[0] + (to[0] - from[0]) * t, from[1] + (to[1] - from[1]) * t, from[2] + (to[2] - from[2]) * t};
      Feed(true, held);
    }
  }
  int Count(Tracer::Event e) const {
    int n = 0;
    for (const auto x : events) n += x == e;
    return n;
  }
};

void HoldStillPen() {
  Tracer tracer;
  tracer.Start("pen", Tracer::Pen::HoldStill);
  Hand hand{&tracer};
  hand.at = {0, 1, 0};
  hand.Rest(3);  // where trace mode was switched on: starts nothing
  Check(hand.events.empty() && !tracer.Down(), "resting where trace mode came on starts nothing");
  hand.Walk({1, 0.5, 0}, 1.0);  // to the bed's corner
  Check(!tracer.Down() && tracer.Current().empty(), "the way there is not recorded");
  hand.Rest(1.2);
  Check(tracer.Down() && hand.Count(Tracer::Event::Down) == 1, "a second of rest puts the pen down");
  hand.Walk({3, 0.5, 0}, 0.4);  // along its long side
  hand.Walk({3, 0.5, 1.4}, 0.4);  // and its foot end
  Check(tracer.Moving() && Near(tracer.CurrentLength(), 3.4, 0.05), "the stroke grows with the hand");
  hand.Rest(2);
  Check(!tracer.Down() && hand.Count(Tracer::Event::Up) == 1, "resting again lifts the pen");
  Check(tracer.Strokes().size() == 1, "one stroke kept");
  if (tracer.Strokes().size() == 1) {
    const Stroke& stroke = tracer.Strokes()[0];
    Check(stroke.size() == 3, "two straight sides are three points after the clean-up");
    Check(Near(Length(stroke), 3.4, 0.03), "at their length");
    Check(Near(stroke.front()[0], 1, 0.01) && Near(stroke.back()[2], 1.4, 0.03), "from the first rest to the last");
  }
  hand.Rest(4);
  Check(hand.Count(Tracer::Event::Down) == 1, "the hand has to leave a stroke's end before the next starts");
  // Away, an idle hand: down after a second, up again on its own, nothing kept.
  hand.Walk({3, 1, 3}, 1.0);
  hand.Rest(8);
  Check(hand.Count(Tracer::Event::Down) == 2 && hand.Count(Tracer::Event::UpNothing) == 1 && tracer.Strokes().size() == 1,
        "a hand that only hangs still draws nothing");
  hand.Rest(8);
  Check(hand.Count(Tracer::Event::Down) == 2, "and is not asked again while it hangs there");
  // A hidden device's frozen pose is not a rest; a long loss lifts the pen.
  hand.Walk({0, 1, 3}, 1.0);
  for (int i = 0; i < 60; ++i) hand.Feed(false);
  Check(hand.Count(Tracer::Event::Down) == 2, "an untracked pose puts no pen down");
  hand.Rest(1.2);
  hand.Walk({0, 1, 2}, 0.4);
  for (int i = 0; i < 60; ++i) hand.Feed(false);
  Check(!tracer.Down() && tracer.Strokes().size() == 2, "tracking lost for long lifts the pen and keeps the stroke");
  tracer.RemoveLastStroke();
  Check(tracer.Strokes().size() == 1 && Near(tracer.Drawn(), 3.4, 0.03), "a stroke taken back");
  const std::vector<Stroke> taken = tracer.Take();
  Check(taken.size() == 1 && !tracer.On(), "Take hands the strokes over and ends trace mode");
}

void TriggerPen() {
  Tracer tracer;
  tracer.Start("pen", Tracer::Pen::Trigger);
  Hand hand{&tracer};
  hand.at = {0, 1, 0};
  hand.Rest(5);
  hand.Walk({1, 1, 0}, 0.5);
  Check(hand.events.empty(), "without the trigger nothing is drawn, however still the hand");
  hand.Walk({2, 1, 0}, 0.5, true);
  Check(tracer.Down() && hand.Count(Tracer::Event::Down) == 1, "the trigger puts the pen down");
  hand.Rest(3, true);
  Check(tracer.Down(), "and holds it down while the hand rests");
  hand.Rest(0.1);
  Check(!tracer.Down() && tracer.Strokes().size() == 1 && Near(Length(tracer.Strokes()[0]), 1.0, 0.03), "letting go keeps the stroke");
  hand.Walk({2.03, 1, 0}, 0.5, true);
  hand.Rest(0.1);
  Check(hand.Count(Tracer::Event::UpNothing) == 1 && tracer.Strokes().size() == 1, "a tap is too short to keep");
}

void BoxAndFile() {
  // Two sides of a 2.0 x 1.4 m bed turned 30 degrees, traced at 0.5 m.
  const double c = std::cos(30 * 3.14159265358979 / 180), s = std::sin(30 * 3.14159265358979 / 180);
  const auto corner = [&](double u, double v) { return Vec3{5 + u * c + v * s, 0.5, -3 - u * s + v * c}; };
  Outline bed;
  bed.name = "Bed";
  bed.strokes.push_back({corner(-1, -0.7), corner(1, -0.7), corner(1, 0.7)});
  bed.SetPivot();
  Footprint fit = Fit(bed);
  Check(fit.valid && Near(fit.w, 2.0, 0.01) && Near(fit.d, 1.4, 0.01), "the box around two sides is the whole bed");
  Check(Near(fit.yawDeg, 30, 0.1) && Near(fit.x, 5, 0.01) && Near(fit.z, -3, 0.01), "where it stands, turned as it is");
  Check(Near(fit.low, 0.5, 1e-9) && Near(fit.high, 0.5, 1e-9), "at the height it was traced");
  // Moved and turned by hand: the box follows.
  bed.x = 0.25;
  bed.up = -0.1;
  bed.yawDeg = 10;
  fit = Fit(bed);
  Check(Near(fit.yawDeg, 40, 0.1) && Near(fit.w, 2.0, 0.01) && Near(fit.high, 0.4, 1e-9), "an outline moved by hand is fitted where it is now");
  // One straight line: a box with no depth, not none.
  Outline line;
  line.strokes.push_back({{0, 1, 0}, {1, 1, 1}});
  line.SetPivot();
  fit = Fit(line);
  Check(fit.valid && Near(std::max(fit.w, fit.d), std::sqrt(2.0), 0.01) && Near(std::min(fit.w, fit.d), 0, 0.01), "a single line fits too");

  const nlohmann::json j = OutlinesToJson({bed, line});
  const std::vector<Outline> back = OutlinesFromJson(nlohmann::json::parse(j.dump()));
  Check(back.size() == 2 && back[0].name == "Bed" && back[0].strokes.size() == 1 && back[0].strokes[0].size() == 3, "the settings file keeps them");
  if (back.size() == 2) {
    Check(Near(back[0].strokes[0][1][0], bed.strokes[0][1][0], 0.0006) && Near(back[0].yawDeg, 10, 1e-9) && Near(back[0].up, -0.1, 1e-9),
          "to the millimetre, with how they were moved");
    Check(Near(back[0].pivot[0], bed.pivot[0], 0.001), "and what they turn about");
  }
  Check(OutlinesFromJson(nlohmann::json::parse(R"([{"name":"x","strokes":["1 2"]}, 5, {"strokes":"no"}])")).empty(), "a broken entry is left out");

  // A wobbly line of 400 points is a handful after the clean-up, none of them far from it.
  Stroke wobble;
  for (int i = 0; i <= 400; ++i) wobble.push_back({i * 0.005, 1 + 0.004 * std::sin(i * 0.9), 0});
  Stroke clean = wobble;
  Simplify(&clean, 0.012);
  Check(clean.size() <= 4 && Near(Length(clean), 2.0, 0.02), "the clean-up drops what the hand's wobble added");
}
}  // namespace

int main() {
  HoldStillPen();
  TriggerPen();
  BoxAndFile();
  std::printf(g_failed ? "%d checks failed\n" : "outline: all checks passed\n", g_failed);
  return g_failed ? 1 : 0;
}
