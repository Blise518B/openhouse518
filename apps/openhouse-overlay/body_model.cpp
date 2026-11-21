// 518: see body_model.hpp.
#include "body_model.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <utility>

#include "names.hpp"
#include "room_plan.hpp"

namespace openhouse::viewer {
namespace {
using json = nlohmann::json;
using Quat = std::array<double, 4>;  // w x y z

// An average adult, in metres. Radii first.
constexpr double kHeadR = 0.10, kTrunkR = 0.13, kUpperArmR = 0.045, kForearmR = 0.04, kThighR = 0.075, kShinR = 0.055, kFootR = 0.045;
constexpr double kOff = 0.02;          // a tracker's base stands this far off the body (strap, plate, cloth)
constexpr double kEyesToHead = 0.09;   // from between the eyes back to the head's middle
constexpr double kNeck = 0.14;         // the head's middle down to the neck
constexpr double kShoulder = 0.18;     // the neck out to a shoulder
constexpr double kShoulderDrop = 0.03; // and down
constexpr double kHipJoint = 0.09;     // the pelvis' middle out to a hip joint
constexpr double kHipDrop = 0.06;      // and down
constexpr double kUpperArm = 0.29, kForearm = 0.27, kThigh = 0.43, kShin = 0.43;
constexpr double kFootBack = 0.10, kFootFront = 0.08;  // a foot, behind and ahead of the tracker on its top

enum Part { Head, Chest, Hip, LeftHand, RightHand, LeftElbow, RightElbow, LeftKnee, RightKnee, LeftFoot, RightFoot, kParts };
const char* const kIds[kParts] = {"head", "chest", "hip", "left_hand", "right_hand", "left_elbow", "right_elbow",
                                  "left_knee", "right_knee", "left_foot", "right_foot"};

Vec3 Sub(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec3 Add(const Vec3& a, const Vec3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec3 Mul(const Vec3& a, double k) { return {a[0] * k, a[1] * k, a[2] * k}; }
double Dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec3 Cross(const Vec3& a, const Vec3& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
double Length(const Vec3& a) { return std::sqrt(Dot(a, a)); }
// a made one long; `otherwise` when it has no direction.
Vec3 Unit(const Vec3& a, const Vec3& otherwise) {
  const double n = Length(a);
  return n > 1e-6 ? Mul(a, 1 / n) : otherwise;
}
// a without its part along the unit vector n.
Vec3 Across(const Vec3& a, const Vec3& n) { return Sub(a, Mul(n, Dot(a, n))); }

Vec3 Rotate(const Quat& q, const Vec3& v) {
  const Vec3 u{q[1], q[2], q[3]};
  const Vec3 t = Mul(Cross(u, v), 2);
  return Add(Add(v, Mul(t, q[0])), Cross(u, t));
}
Quat Times(const Quat& a, const Quat& b) {
  return {a[0] * b[0] - a[1] * b[1] - a[2] * b[2] - a[3] * b[3], a[0] * b[1] + a[1] * b[0] + a[2] * b[3] - a[3] * b[2],
          a[0] * b[2] - a[1] * b[3] + a[2] * b[0] + a[3] * b[1], a[0] * b[3] + a[1] * b[2] - a[2] * b[1] + a[3] * b[0]};
}
Quat Conjugate(const Quat& q) { return {q[0], -q[1], -q[2], -q[3]}; }

// The joint between two bones of lengths l1 (from a) and l2 (to c), bent toward `pole`.
Vec3 TwoBone(const Vec3& a, const Vec3& c, double l1, double l2, const Vec3& pole) {
  const Vec3 to = Sub(c, a);
  const double d = Length(to);
  if (d < 1e-6) return Add(a, Mul(Unit(pole, {0, -1, 0}), l1));
  const Vec3 along = Mul(to, 1 / d);
  if (d >= l1 + l2) return Add(a, Mul(along, d * l1 / (l1 + l2)));  // stretched: a straight limb
  const double x = std::clamp((l1 * l1 - l2 * l2 + d * d) / (2 * d), -l1, l1);
  const double h = std::sqrt(std::max(0.0, l1 * l1 - x * x));
  Vec3 side = Across(pole, along);
  if (Length(side) < 1e-3) side = Across(std::abs(along[1]) < 0.9 ? Vec3{0, 1, 0} : Vec3{1, 0, 0}, along);
  return Add(Add(a, Mul(along, x)), Mul(Unit(side, {1, 0, 0}), h));
}

std::filesystem::path SpaceCalibratorFolder() {
  const char* appdata = std::getenv("APPDATA");
  return appdata && *appdata ? std::filesystem::path(appdata) / "space-calibrator" : std::filesystem::path();
}

json ReadJson(const std::filesystem::path& file) {
  std::ifstream in(file);
  if (!in) return json();
  return json::parse(in, nullptr, false, true);
}

WornHints ReadHints() {
  WornHints hints;
  const std::filesystem::path folder = SpaceCalibratorFolder();
  if (folder.empty()) return hints;
  if (const json j = ReadJson(folder / "head_mount.json"); j.is_object() && j.contains("target_serial") && j["target_serial"].is_string()) {
    HeadMount mount;
    mount.serial = j["target_serial"].get<std::string>();
    mount.p = {j.value("x", 0.0), j.value("y", 0.0), j.value("z", 0.0)};
    mount.q = {j.value("qw", 1.0), j.value("qx", 0.0), j.value("qy", 0.0), j.value("qz", 0.0)};
    const double n = std::sqrt(mount.q[0] * mount.q[0] + mount.q[1] * mount.q[1] + mount.q[2] * mount.q[2] + mount.q[3] * mount.q[3]);
    // A mount farther than half a metre from the eyes is no mount.
    if (!mount.serial.empty() && n > 0.5 && Length(mount.p) < 0.5) {
      for (auto& c : mount.q) c /= n;
      hints.head = std::move(mount);
    }
  }
  if (const json j = ReadJson(folder / "guard.json"); j.is_object())
    if (const auto ik = j.find("ik"); ik != j.end() && ik->is_object()) {
      const auto text = [&](const char* key) {
        const auto it = ik->find(key);
        return it != ik->end() && it->is_string() ? it->get<std::string>() : std::string();
      };
      hints.hip = text("hip");
      hints.footLeft = text("foot_left");
      hints.footRight = text("foot_right");
    }
  return hints;
}

struct HintCache {
  WornHints hints;
  bool fixed = false;  // set by a test
  bool read = false;
  std::chrono::steady_clock::time_point at;
};
HintCache& Cache() {
  static HintCache cache;
  return cache;
}

int IndexOf(const std::string& part) {
  for (int i = 0; i < kParts; ++i)
    if (part == kIds[i]) return i;
  return -1;
}
}  // namespace

const WornHints& LocalWornHints() {
  HintCache& cache = Cache();
  if (cache.fixed) return cache.hints;
  const auto now = std::chrono::steady_clock::now();
  if (!cache.read || now - cache.at > std::chrono::seconds(60)) {
    cache.hints = ReadHints();
    cache.read = true;
    cache.at = now;
  }
  return cache.hints;
}

void SetWornHintsForTest(const WornHints& hints) {
  Cache().hints = hints;
  Cache().fixed = true;
}

std::string PartFromName(const std::string& name) {
  // Words of letters, lower case: "Foot L" -> foot, l; "left-knee (new)" -> left, knee, new.
  std::vector<std::string> words;
  std::string word;
  for (const char raw : name + " ") {
    const unsigned char c = static_cast<unsigned char>(raw);
    if (std::isalpha(c)) { word += char(std::tolower(c)); continue; }
    if (!word.empty()) words.push_back(std::move(word));
    word.clear();
  }
  const auto has = [&](std::initializer_list<const char*> any) {
    for (const auto& w : words)
      for (const char* a : any)
        if (w == a) return true;
    return false;
  };
  const bool left = has({"left", "l", "links", "li"}), right = has({"right", "r", "rechts", "re"});
  const auto sided = [&](const char* part) { return left == right ? std::string() : std::string(left ? "left_" : "right_") + part; };
  if (has({"head", "headset", "hmd", "kopf"})) return "head";
  if (has({"chest", "brust"})) return "chest";
  if (has({"hip", "hips", "waist", "pelvis", "huefte"})) return "hip";
  if (has({"foot", "feet", "ankle", "fuss"})) return sided("foot");
  if (has({"knee", "thigh", "knie"})) return sided("knee");
  if (has({"elbow", "arm", "upperarm", "ellbogen"})) return sided("elbow");
  if (has({"hand", "controller"})) return sided("hand");
  return {};
}

std::string GuessPart(const Device& d) {
  if (d.role == "hmd") return "head";
  // The name first: it is what the user reads. Kept per device until the name changes.
  static std::map<std::string, std::pair<std::string, std::string>> named;  // serial -> its name, the part in it
  const std::string& name = TheNames().Of(d.serial);
  auto it = named.find(d.serial);
  if (it == named.end() || it->second.first != name) it = named.insert_or_assign(d.serial, std::pair{name, PartFromName(name)}).first;
  if (!it->second.second.empty()) return it->second.second;
  const WornHints& hints = LocalWornHints();
  if (hints.head && hints.head->serial == d.serial) return "head";
  if (!hints.hip.empty() && hints.hip == d.serial) return "hip";
  if (!hints.footLeft.empty() && hints.footLeft == d.serial) return "left_foot";
  if (!hints.footRight.empty() && hints.footRight == d.serial) return "right_foot";
  return {};
}

std::vector<Pill> BuildBody(const State& s, const RoomPlan& plan) {
  struct Worn {
    const Device* d = nullptr;
    Vec3 out{};  // its sensors' side, in the room: away from the body
  };
  Worn w[kParts];
  for (const auto& d : s.devices) {
    if (!d.valid || !d.connected) continue;
    const int i = IndexOf(plan.PartOf(d));
    if (i >= 0) w[i] = {&d, Rotate(d.q, {0, 0, -1})};  // the sensors' side: the pose's own -z (body_model.hpp)
  }
  const auto has = [&](int part) { return w[part].d != nullptr; };
  // The middle of the body part a device is on: behind a tracker's base, at a controller itself.
  const auto middle = [&](int part, double radius) {
    const Worn& x = w[part];
    return x.d->role == "controller" ? x.d->p : Sub(x.d->p, Mul(x.out, radius + kOff));
  };
  std::vector<Pill> pills;
  const auto pill = [&](const Vec3& a, const Vec3& b, double radius, int partA, int partB) {
    pills.push_back({a, b, radius, kIds[partA], kIds[partB]});
  };

  // The head: where the headset is when Space Calibrator knows the tracker's mount, else behind
  // the tracker.
  const Vec3 up{0, 1, 0};
  std::optional<Vec3> head, headUp, headFront, eyes;
  if (has(Head)) {
    const Device& d = *w[Head].d;
    const WornHints& hints = LocalWornHints();
    if (d.role == "hmd") {
      eyes = d.p;
      headUp = Rotate(d.q, {0, 1, 0});
      headFront = Rotate(d.q, {0, 0, -1});
    } else if (hints.head && hints.head->serial == d.serial) {
      // The headset the tracker is mounted on. The half turn about the tracker's x is what fits the
      // live poses (2026-11-21): with it the headset is upright on a standing wearer and the eyes come
      // out 10 cm under the tracker, where the mount has 11; its looking direction then comes out
      // reversed against hip, feet and hands, so only its up and the eyes' place are used.
      const Quat headset = Times(Times(d.q, Quat{0, 1, 0, 0}), Conjugate(hints.head->q));
      eyes = Sub(d.p, Rotate(headset, hints.head->p));
      headUp = Rotate(headset, {0, 1, 0});
    } else {
      head = middle(Head, kHeadR);
      headFront = w[Head].out;
    }
  }
  const std::optional<Vec3> pelvis = has(Hip) ? std::optional<Vec3>(middle(Hip, kTrunkR)) : std::nullopt;
  const std::optional<Vec3> chest = has(Chest) ? std::optional<Vec3>(middle(Chest, kTrunkR)) : std::nullopt;

  // The body's own up (along the spine), front and right: they hold lying down as well.
  const std::optional<Vec3> top = head ? head : eyes;  // the head's middle is a few cm behind the eyes
  Vec3 spine = up;
  if (pelvis && top) spine = Unit(Sub(*top, *pelvis), up);
  else if (pelvis && chest) spine = Unit(Sub(*chest, *pelvis), up);
  else if (chest && top) spine = Unit(Sub(*top, *chest), up);
  else if (headUp) spine = *headUp;
  Vec3 front{0, 0, 0}, right{0, 0, 0};
  bool facing = false;
  const auto face = [&](const Vec3& candidate) {
    if (facing) return;
    const Vec3 f = Across(candidate, spine);
    if (Length(f) < 0.3) return;  // it points along the spine: says nothing about the front
    front = Unit(f, front);
    right = Cross(front, spine);
    facing = true;
  };
  if (has(Hip) && w[Hip].d->role != "controller") face(w[Hip].out);
  if (has(Chest) && w[Chest].d->role != "controller") face(w[Chest].out);
  if (headFront) face(*headFront);
  if (!facing) {
    // No tracker says: the right is where the right hand or foot is.
    for (const auto& [l, r] : {std::pair{LeftHand, RightHand}, std::pair{LeftFoot, RightFoot}}) {
      if (!has(l) || !has(r)) continue;
      const Vec3 across = Across(Sub(w[r].d->p, w[l].d->p), spine);
      if (Length(across) < 0.05) continue;
      right = Unit(across, right);
      front = Cross(spine, right);
      facing = true;
      break;
    }
  }

  // The eyes are known, not the head's middle: it is behind them, the way the body's back is.
  if (eyes && !head) head = facing ? Sub(*eyes, Mul(Unit(Across(front, headUp ? *headUp : up), front), kEyesToHead)) : *eyes;

  // The trunk hangs from the neck.
  std::optional<Vec3> neck;
  if (head) {
    pill(*head, *head, kHeadR, Head, Head);
    neck = Sub(*head, Mul(spine, kNeck));
  } else if (chest) {
    neck = Add(*chest, Mul(spine, 0.20));
  }
  if (neck && chest && pelvis) {
    pill(*neck, *chest, kTrunkR, Head, Chest);
    pill(*chest, *pelvis, kTrunkR, Chest, Hip);
  } else if (neck && pelvis) {
    pill(*neck, *pelvis, kTrunkR, Head, Hip);
  } else if (neck && chest) {
    pill(*neck, *chest, kTrunkR, Head, Chest);
  } else if (chest && pelvis) {
    pill(*chest, *pelvis, kTrunkR, Chest, Hip);
  }

  // Arms: the shoulder, an elbow (along the upper arm a tracker is on, else solved), the hand.
  for (const int sign : {-1, 1}) {
    const int hand = sign < 0 ? LeftHand : RightHand, arm = sign < 0 ? LeftElbow : RightElbow;
    if (!neck || (!has(hand) && !has(arm))) continue;
    const Vec3 shoulder = Add(Sub(*neck, Mul(spine, kShoulderDrop)), Mul(right, sign * kShoulder));
    Vec3 elbow;
    if (has(arm)) {
      elbow = Add(shoulder, Mul(Unit(Sub(middle(arm, kUpperArmR), shoulder), Mul(spine, -1)), kUpperArm));
    } else {
      const Vec3 pole = Add(Add(Mul(spine, -1), Mul(front, -0.5)), Mul(right, sign * 0.4));  // down, a little back and out
      elbow = TwoBone(shoulder, w[hand].d->p, kUpperArm, kForearm, pole);
    }
    pill(shoulder, elbow, kUpperArmR, arm, arm);
    if (has(hand)) pill(elbow, w[hand].d->p, kForearmR, arm, hand);
  }

  // Legs. Which foot (and knee) is on which side is read from where they are, not from their
  // names: two tools on this PC already disagree about left and right.
  if (pelvis) {
    struct Side { int foot = -1, knee = -1; } sides[2];  // 0 left, 1 right
    const auto sort = [&](int a, int b, int Side::* slot, double radius) {
      const auto across = [&](int part) { return Dot(Sub(middle(part, radius), *pelvis), right); };
      if (has(a) && has(b)) {
        const bool swapped = facing && across(a) > across(b);  // a is the "left" one by name
        sides[swapped ? 1 : 0].*slot = a;
        sides[swapped ? 0 : 1].*slot = b;
      } else if (has(a) || has(b)) {
        const int part = has(a) ? a : b;
        const double x = facing ? across(part) : 0;
        const bool onRight = std::abs(x) > 0.03 ? x > 0 : part == b;
        sides[onRight ? 1 : 0].*slot = part;
      }
    };
    sort(LeftFoot, RightFoot, &Side::foot, kFootR);
    sort(LeftKnee, RightKnee, &Side::knee, kThighR);
    for (int k = 0; k < 2; ++k) {
      const Side& side = sides[k];
      if (side.foot < 0 && side.knee < 0) continue;
      const double sign = k == 0 ? -1 : 1;
      const Vec3 joint = Add(Sub(*pelvis, Mul(spine, kHipDrop)), Mul(right, sign * kHipJoint));
      const std::optional<Vec3> ankle = side.foot >= 0 ? std::optional<Vec3>(middle(side.foot, kFootR)) : std::nullopt;
      Vec3 knee;
      if (side.knee >= 0) knee = Add(joint, Mul(Unit(Sub(middle(side.knee, kThighR), joint), Mul(spine, -1)), kThigh));
      else knee = TwoBone(joint, *ankle, kThigh, kShin, front);  // a knee bends forward
      const int kneePart = side.knee >= 0 ? side.knee : (k == 0 ? LeftKnee : RightKnee);
      pill(joint, knee, kThighR, Hip, kneePart);
      if (!ankle) continue;
      pill(knee, *ankle, kShinR, kneePart, side.foot);
      // The foot under the tracker on its top, toes the way the body faces.
      const Vec3 toes = Across(front, w[side.foot].out);
      if (facing && w[side.foot].d->role != "controller" && Length(toes) > 0.3) {
        const Vec3 t = Unit(toes, front);
        pill(Sub(*ankle, Mul(t, kFootBack)), Add(*ankle, Mul(t, kFootFront)), kFootR, side.foot, side.foot);
      } else {
        pill(*ankle, *ankle, kFootR, side.foot, side.foot);
      }
    }
  }
  return pills;
}

}  // namespace openhouse::viewer
