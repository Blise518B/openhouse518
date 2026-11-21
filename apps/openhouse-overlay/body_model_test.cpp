// 518: the test of the player's body (body_model.hpp): the part a name tells, the trunk behind a
// hip tracker, knees bent forward, legs that don't cross when the names have left and right the
// wrong way round, the head where Space Calibrator's mount puts it, and what the body hides from a
// tracker on its front. No SteamVR, no ImGui: `build-518.bat test`.
#include "body_model.hpp"

#include <cmath>
#include <cstdio>

#include "names.hpp"
#include "room_plan.hpp"

using namespace openhouse::viewer;

namespace {
int g_failed = 0;

void Check(bool ok, const char* what) {
  if (!ok) { std::printf("FAILED: %s\n", what); ++g_failed; }
}

bool Near(const Vec3& a, const Vec3& b, double within) {
  return std::abs(a[0] - b[0]) <= within && std::abs(a[1] - b[1]) <= within && std::abs(a[2] - b[2]) <= within;
}
bool Finite(const Vec3& a) { return std::isfinite(a[0]) && std::isfinite(a[1]) && std::isfinite(a[2]); }

// How a tracker is turned (w x y z): its sensors (its own -z) the way the body faces (-z), or up.
constexpr std::array<double, 4> kFacing{1, 0, 0, 0};
const std::array<double, 4> kUp{std::sqrt(0.5), std::sqrt(0.5), 0, 0};

Device Make(const char* serial, const char* role, const char* hand, const Vec3& p, const std::array<double, 4>& q) {
  Device d;
  d.serial = serial;
  d.role = role;
  d.hand = hand;
  d.connected = d.valid = true;
  d.p = p;
  d.q = q;
  return d;
}

// Someone standing at the origin, facing -z, the floor at 0: trackers on the front of the head and
// the hip and on top of the feet, a controller in each hand. hip: how high the hip tracker is.
State Standing(double hip = 1.0) {
  State s;
  s.devices = {Make("HEAD", "tracker", "", {0, hip + 0.65, -0.12}, kFacing), Make("HIP", "tracker", "", {0, hip, -0.15}, kFacing),
               Make("FOOT-A", "tracker", "", {-0.12, 0.11, -0.05}, kUp), Make("FOOT-B", "tracker", "", {0.12, 0.11, -0.05}, kUp),
               Make("HAND-L", "controller", "left_hand", {-0.30, hip, -0.30}, kFacing),
               Make("HAND-R", "controller", "right_hand", {0.30, hip, -0.30}, kFacing)};
  return s;
}

const Pill* Find(const std::vector<Pill>& pills, const char* partA, const char* partB) {
  for (const auto& p : pills)
    if (p.partA == partA && p.partB == partB) return &p;
  return nullptr;
}

void PartsFromNames() {
  Check(PartFromName("Hip") == "hip", "a name: Hip");
  Check(PartFromName("Foot L") == "left_foot", "a name: Foot L");
  Check(PartFromName("foot (r)") == "right_foot", "a name: foot (r)");
  Check(PartFromName("Left knee") == "left_knee", "a name: Left knee");
  Check(PartFromName("Right upper arm") == "right_elbow", "a name: Right upper arm");
  Check(PartFromName("Head") == "head", "a name: Head");
  Check(PartFromName("Tracker 3").empty(), "a name that names no part");
  Check(PartFromName("Foot").empty(), "a foot without a side is no part");
  Check(PartFromName("Shelf").empty(), "a word that only holds a part's letters");
}

void Body() {
  SetWornHintsForTest({});
  TheNames().Replace({{"HEAD", "Head"}, {"HIP", "Hip"}, {"FOOT-A", "Foot L"}, {"FOOT-B", "Foot R"}});
  RoomPlan plan;
  State s = Standing();
  Check(plan.PartOf(s.devices[1]) == "hip" && plan.PartOf(s.devices[2]) == "left_foot" && plan.PartOf(s.devices[5]) == "right_hand",
        "parts come from the names, a controller's from its hand");
  std::vector<Pill> pills = plan.Player(s);
  const Pill* trunk = Find(pills, "head", "hip");
  Check(trunk && Near(trunk->b, {0, 1.0, 0}, 0.011), "the pelvis is behind the hip tracker, not at it");
  const Pill* head = Find(pills, "head", "head");
  Check(head && Near(head->a, {0, 1.65, 0}, 0.011), "the head is behind the tracker on its front");
  const Pill* thighL = Find(pills, "hip", "left_knee");
  const Pill* thighR = Find(pills, "hip", "right_knee");
  Check(thighL && thighR && thighL->a[0] < 0 && thighR->a[0] > 0, "a leg on each side");
  bool finite = true;
  for (const auto& p : pills) finite = finite && Finite(p.a) && Finite(p.b);
  Check(finite && pills.size() >= 10, "a whole body: head, trunk, two arms, two legs, two feet");

  // Squatting: the knees go forward (-z), in front of both the hip and the feet.
  s = Standing(0.55);
  pills = plan.Player(s);
  thighL = Find(pills, "hip", "left_knee");
  Check(thighL && thighL->b[2] < -0.25 && thighL->b[2] < thighL->a[2] - 0.2, "a knee bends forward");
  const Pill* armR = Find(pills, "right_elbow", "right_hand");
  Check(armR && armR->a[1] < 1.2, "an elbow hangs below the shoulder");

  // The names have left and right the wrong way round: the legs still don't cross.
  TheNames().Replace({{"HEAD", "Head"}, {"HIP", "Hip"}, {"FOOT-A", "Foot R"}, {"FOOT-B", "Foot L"}});
  s = Standing();
  pills = plan.Player(s);
  bool straight = true;
  int shins = 0;
  for (const auto& p : pills) {
    const bool shin = (p.partA == "left_knee" || p.partA == "right_knee") && (p.partB == "left_foot" || p.partB == "right_foot");
    if (!shin) continue;
    ++shins;
    straight = straight && (p.a[0] > 0) == (p.b[0] > 0);
  }
  Check(shins == 2 && straight, "each foot hangs from the hip joint on its own side, whatever it is called");

  // What the body hides. From the hip tracker a base station behind the player is behind the
  // trunk; one in front is in the clear. A controller isn't hidden by the forearm it ends.
  TheNames().Replace({{"HEAD", "Head"}, {"HIP", "Hip"}, {"FOOT-A", "Foot L"}, {"FOOT-B", "Foot R"}});
  pills = plan.Player(s);
  const PlanFrame none;
  Check(plan.Blocking(none, pills, {0, 2.0, 3.0}, s.devices[1]) == "the body", "a base station behind the player is hidden from the hip tracker");
  Check(plan.Blocking(none, pills, {0, 2.0, -3.0}, s.devices[1]).empty(), "one in front of the player is not");
  Check(plan.Blocking(none, pills, {3.0, 2.0, -0.2}, s.devices[1]).empty(), "nor one straight to the side");
  Check(plan.Blocking(none, pills, {2.0, 2.0, -3.0}, s.devices[5]).empty(), "a controller isn't hidden by its own forearm");
  Check(plan.Blocking(none, pills, {-3.0, 1.2, 2.0}, s.devices[5]) == "the body", "the right hand is hidden from a base station behind the player's left");

  // Lying on the back, head toward -x: trackers face up. The body lies along x, nothing breaks.
  State lying;
  lying.devices = {Make("HEAD", "tracker", "", {-0.65, 0.35, 0}, kUp), Make("HIP", "tracker", "", {0, 0.30, 0}, kUp),
                   Make("FOOT-A", "tracker", "", {0.85, 0.20, 0.12}, kFacing), Make("FOOT-B", "tracker", "", {0.85, 0.20, -0.12}, kFacing)};
  pills = plan.Player(lying);
  finite = !pills.empty();
  double highest = 0;
  for (const auto& p : pills) {
    finite = finite && Finite(p.a) && Finite(p.b);
    highest = std::max({highest, p.a[1], p.b[1]});
  }
  trunk = Find(pills, "head", "hip");
  Check(finite && trunk && std::abs(trunk->a[1] - trunk->b[1]) < 0.1 && highest < 0.75, "lying down the body lies down");
}

void Mount() {
  // Space Calibrator's mount: the tracker 11 cm above the eyes and 3 cm ahead. The tracker's pose
  // as the telemetry gives it is half a turn about its own x from the one the mount was learned
  // with, so a tracker turned exactly that way sits on a level headset.
  WornHints hints;
  hints.head = HeadMount{"HEAD", {0, 0.11, -0.03}, {1, 0, 0, 0}};
  SetWornHintsForTest(hints);
  TheNames().Replace({});
  RoomPlan plan;
  State s;
  s.devices = {Make("HEAD", "tracker", "", {0, 1.76, -0.03}, {0, 1, 0, 0}), Make("HIP", "tracker", "", {0, 1.0, -0.15}, kFacing)};
  plan.parts["HIP"] = "hip";
  Check(plan.PartOf(s.devices[0]) == "head", "the tracker Space Calibrator has on the headset is worn on the head");
  const std::vector<Pill> pills = plan.Player(s);
  const Pill* head = Find(pills, "head", "head");
  Check(head && Near(head->a, {0, 1.65, 0.09}, 0.012), "the head is behind the eyes of the headset the tracker is mounted on");
  SetWornHintsForTest({});
}
}  // namespace

int main() {
  PartsFromNames();
  Body();
  Mount();
  std::printf(g_failed ? "%d checks failed\n" : "body model: all checks passed\n", g_failed);
  return g_failed ? 1 : 0;
}
