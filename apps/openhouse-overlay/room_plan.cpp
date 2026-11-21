// 518: see room_plan.hpp.
#include "room_plan.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>

#include "body_model.hpp"

namespace openhouse::viewer {
namespace {
using json = nlohmann::json;
constexpr double kPi = 3.14159265358979323846;

Vec3 Sub(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec3 Add(const Vec3& a, const Vec3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec3 Mul(const Vec3& a, double k) { return {a[0] * k, a[1] * k, a[2] * k}; }
double Dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
double Length(const Vec3& a) { return std::sqrt(Dot(a, a)); }

const Base* PlacedBase(const State& s, const std::string& serial) {
  for (const auto& b : s.bases)
    if (b.serial == serial && b.placed) return &b;
  return nullptr;
}

// The shortest distance between the segments p1-q1 and p2-q2 (Ericson, Real-Time Collision
// Detection 5.1.9).
double SegmentDistance(const Vec3& p1, const Vec3& q1, const Vec3& p2, const Vec3& q2) {
  const Vec3 d1 = Sub(q1, p1), d2 = Sub(q2, p2), r = Sub(p1, p2);
  const double a = Dot(d1, d1), e = Dot(d2, d2), f = Dot(d2, r);
  double s = 0, t = 0;
  const double tiny = 1e-12;
  if (a <= tiny && e <= tiny) return Length(r);
  if (a <= tiny) {
    t = std::clamp(f / e, 0.0, 1.0);
  } else {
    const double c = Dot(d1, r);
    if (e <= tiny) {
      s = std::clamp(-c / a, 0.0, 1.0);
    } else {
      const double b = Dot(d1, d2), denom = a * e - b * b;
      s = denom > tiny ? std::clamp((b * f - c * e) / denom, 0.0, 1.0) : 0.0;
      t = (b * s + f) / e;
      if (t < 0) { t = 0; s = std::clamp(-c / a, 0.0, 1.0); }
      else if (t > 1) { t = 1; s = std::clamp((b - c) / a, 0.0, 1.0); }
    }
  }
  return Length(Sub(Add(p1, Mul(d1, s)), Add(p2, Mul(d2, t))));
}

// Whether the segment a-b, in a box's own axes, passes through the box lo..hi (slabs).
bool SegmentHitsBox(const Vec3& a, const Vec3& b, const Vec3& lo, const Vec3& hi) {
  double enter = 0, leave = 1;
  for (int k = 0; k < 3; ++k) {
    const double d = b[k] - a[k];
    if (std::abs(d) < 1e-12) {
      if (a[k] < lo[k] || a[k] > hi[k]) return false;
      continue;
    }
    double t0 = (lo[k] - a[k]) / d, t1 = (hi[k] - a[k]) / d;
    if (t0 > t1) std::swap(t0, t1);
    enter = std::max(enter, t0);
    leave = std::min(leave, t1);
    if (enter > leave) return false;
  }
  return true;
}
}  // namespace

const std::vector<BodyPart>& BodyParts() {
  static const std::vector<BodyPart> parts = {
      {"head", "Head"}, {"chest", "Chest"}, {"hip", "Hip"},
      {"left_hand", "Left hand"}, {"right_hand", "Right hand"}, {"left_elbow", "Left elbow"}, {"right_elbow", "Right elbow"},
      {"left_knee", "Left knee"}, {"right_knee", "Right knee"}, {"left_foot", "Left foot"}, {"right_foot", "Right foot"}};
  return parts;
}

Vec3 PlanFrame::ToWorld(double x, double z, double aboveFloor) const {
  const double c = std::cos(yaw), s = std::sin(yaw);
  return {origin[0] + x * c + z * s, floorY + aboveFloor, origin[2] - x * s + z * c};
}

Vec3 PlanFrame::ToPlan(const Vec3& world) const {
  const double c = std::cos(yaw), s = std::sin(yaw);
  const double dx = world[0] - origin[0], dz = world[2] - origin[2];
  return {dx * c - dz * s, world[1] - floorY, dx * s + dz * c};
}

Vec3 PlanFrame::FromAnchor(const Vec3& local) const {
  const double c = std::cos(yaw), s = std::sin(yaw);
  return {origin[0] + local[0] * c + local[2] * s, origin[1] + local[1], origin[2] - local[0] * s + local[2] * c};
}

Vec3 PlanFrame::ToAnchor(const Vec3& world) const {
  const double c = std::cos(yaw), s = std::sin(yaw);
  const double dx = world[0] - origin[0], dz = world[2] - origin[2];
  return {dx * c - dz * s, world[1] - origin[1], dx * s + dz * c};
}

PlanFrame RoomPlan::Frame(const State& s) const {
  PlanFrame f;
  const Base* a = PlacedBase(s, anchorA_);
  const Base* b = PlacedBase(s, anchorB_);
  if (!a || !b) return f;
  f.valid = true;
  f.origin = a->p;
  f.yaw = std::atan2(b->p[0] - a->p[0], b->p[2] - a->p[2]);
  if (floor_) {
    f.floorY = a->p[1] + *floor_;
    f.floorKnown = true;
  } else {
    // Not told yet: a little under the lowest device, as the map's own grid.
    f.floorY = a->p[1] - 2.0;
    for (const auto& d : s.devices)
      if (d.valid && d.connected) f.floorY = std::min(f.floorY, d.p[1] - 0.2);
  }
  return f;
}

bool RoomPlan::ChooseAnchors(const State& s) {
  if (!anchorA_.empty() && !anchorB_.empty()) return true;
  // The same two whoever asks: the first by serial, and the one farthest from it along the floor.
  const Base* a = nullptr;
  for (const auto& b : s.bases)
    if (b.placed && (!a || b.serial < a->serial)) a = &b;
  const Base* far = nullptr;
  double best = 0.25;  // m: closer than that gives no direction
  if (a)
    for (const auto& b : s.bases) {
      if (!b.placed || &b == a) continue;
      const double d = std::hypot(b.p[0] - a->p[0], b.p[2] - a->p[2]);
      if (d > best) { best = d; far = &b; }
    }
  if (!a || !far) return false;
  anchorA_ = a->serial;
  anchorB_ = far->serial;
  return true;
}

void RoomPlan::SetFloor(const State& s, double worldY) {
  if (const Base* a = PlacedBase(s, anchorA_)) floor_ = worldY - a->p[1];
}

std::string RoomPlan::PartOf(const Device& d) const {
  if (const auto it = parts.find(d.serial); it != parts.end()) return it->second == "none" ? std::string() : it->second;
  if (d.role == "controller" && (d.hand == "left_hand" || d.hand == "right_hand")) return d.hand;
  return GuessPart(d);  // its name, or what Space Calibrator 518 knows (body_model.hpp)
}

std::array<Vec3, 8> RoomPlan::Corners(const Block& b, const PlanFrame& f) const {
  std::array<Vec3, 8> out{};
  const double c = std::cos(b.yawDeg * kPi / 180), s = std::sin(b.yawDeg * kPi / 180);
  static const double sx[4] = {-1, 1, 1, -1}, sz[4] = {-1, -1, 1, 1};
  for (int k = 0; k < 4; ++k) {
    const double ux = sx[k] * b.w / 2, uz = sz[k] * b.d / 2;
    const double x = b.x + ux * c + uz * s, z = b.z - ux * s + uz * c;
    out[size_t(k)] = f.ToWorld(x, z, b.bottom);
    out[size_t(k) + 4] = f.ToWorld(x, z, b.bottom + b.h);
  }
  return out;
}

std::vector<Pill> RoomPlan::Player(const State& s) const { return BuildBody(s, *this); }

std::string RoomPlan::Blocking(const PlanFrame& f, const std::vector<Pill>& pills, const Vec3& base, const Device& device) const {
  const Vec3 to = Sub(base, device.p);
  const double distance = Length(to);
  if (distance < 0.2) return {};
  // From a little off the device: it sits on what it is worn on, not inside it.
  const Vec3 start = Add(device.p, Mul(to, 0.06 / distance));
  if (showBlocks && f.valid) {
    const Vec3 a = f.ToPlan(start), b = f.ToPlan(base);
    for (const auto& block : blocks) {
      const double c = std::cos(block.yawDeg * kPi / 180), s = std::sin(block.yawDeg * kPi / 180);
      const auto own = [&](const Vec3& p) {  // the block's own axes: x, up from its bottom, z
        const double dx = p[0] - block.x, dz = p[2] - block.z;
        return Vec3{dx * c - dz * s, p[1] - block.bottom, dx * s + dz * c};
      };
      if (SegmentHitsBox(own(a), own(b), {-block.w / 2, 0, -block.d / 2}, {block.w / 2, block.h, block.d / 2})) return block.name;
    }
  }
  if (showPlayer) {
    for (const auto& pill : pills) {
      // Not a pill the device is inside (a controller in its own forearm): from in there every
      // base station is hidden. A tracker sits on its pill's skin (body_model.hpp), so its own
      // body part does hide what is behind it.
      if (SegmentDistance(device.p, device.p, pill.a, pill.b) < pill.radius * 0.8) continue;
      if (SegmentDistance(start, base, pill.a, pill.b) < pill.radius) return "the body";
    }
  }
  return {};
}

json RoomPlan::ToJson() const {
  json j = json::object();
  j["anchors"] = json::array({anchorA_, anchorB_});
  if (floor_) j["floor"] = *floor_;
  j["showBlocks"] = showBlocks;
  j["showPlayer"] = showPlayer;
  json list = json::array();
  for (const auto& b : blocks)
    list.push_back({{"name", b.name}, {"x", b.x}, {"z", b.z}, {"bottom", b.bottom}, {"w", b.w}, {"d", b.d}, {"h", b.h}, {"yaw", b.yawDeg}});
  j["blocks"] = std::move(list);
  json worn = json::object();
  for (const auto& [serial, part] : parts) worn[serial] = part;
  j["parts"] = std::move(worn);
  j["showOutlines"] = showOutlines;
  j["showInVr"] = showInVr;
  j["outlines"] = OutlinesToJson(outlines);
  return j;
}

void RoomPlan::FromJson(const json& j) {
  const int keep = selected, keepOutline = selectedOutline;
  *this = RoomPlan();
  if (!j.is_object()) return;
  if (const auto a = j.find("anchors"); a != j.end() && a->is_array() && a->size() == 2 && (*a)[0].is_string() && (*a)[1].is_string()) {
    anchorA_ = (*a)[0].get<std::string>();
    anchorB_ = (*a)[1].get<std::string>();
  }
  if (const auto fl = j.find("floor"); fl != j.end() && fl->is_number()) floor_ = fl->get<double>();
  showBlocks = j.value("showBlocks", true);
  showPlayer = j.value("showPlayer", true);
  if (const auto list = j.find("blocks"); list != j.end() && list->is_array())
    for (const auto& b : *list) {
      if (!b.is_object()) continue;
      Block x;
      x.name = b.value("name", x.name);
      x.x = b.value("x", 0.0); x.z = b.value("z", 0.0); x.bottom = b.value("bottom", 0.0);
      x.w = std::max(0.02, b.value("w", 1.0)); x.d = std::max(0.02, b.value("d", 1.0)); x.h = std::max(0.02, b.value("h", 1.0));
      x.yawDeg = b.value("yaw", 0.0);
      blocks.push_back(std::move(x));
    }
  if (const auto worn = j.find("parts"); worn != j.end() && worn->is_object())
    for (const auto& [serial, part] : worn->items())
      if (part.is_string() && !part.get<std::string>().empty()) parts[serial] = part.get<std::string>();
  showOutlines = j.value("showOutlines", true);
  showInVr = j.value("showInVr", false);
  if (const auto traced = j.find("outlines"); traced != j.end()) outlines = OutlinesFromJson(*traced);
  selected = keep < int(blocks.size()) ? keep : -1;
  selectedOutline = keepOutline < int(outlines.size()) ? keepOutline : -1;
}

RoomPlan& ThePlan() {
  static RoomPlan plan;
  return plan;
}

int ImportLocalParts(RoomPlan* plan) {
  const char* appdata = std::getenv("APPDATA");
  if (!appdata || !*appdata) return 0;
  std::ifstream in(std::filesystem::path(appdata) / "SpiderPair" / "state.json");
  if (!in) return 0;
  const json j = json::parse(in, nullptr, false);
  if (!j.is_object() || !j.contains("devices") || !j["devices"].is_object()) return 0;
  int added = 0;
  for (const auto& [serial, device] : j["devices"].items()) {
    if (!device.is_object() || plan->parts.count(serial)) continue;
    const std::string role = device.value("role", std::string());
    for (const auto& part : BodyParts())
      if (role == part.id) { plan->parts[serial] = role; ++added; }
  }
  return added;
}

}  // namespace openhouse::viewer
