#include "views.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <imgui.h>
#include <string>
#include <vector>

#include "map_list.hpp"   // 518
#include "names.hpp"      // 518
#include "room_plan.hpp"  // 518
#include "trace_ui.hpp"   // 518
#include "track_log_ui.hpp"  // 518

namespace openhouse::viewer {
namespace {
const ImVec4 kGood{0.36f, 0.80f, 0.45f, 1}, kWarn{1.00f, 0.78f, 0.30f, 1}, kBad{1.00f, 0.42f, 0.40f, 1},
    kInfo{0.45f, 0.70f, 1.00f, 1}, kOff{0.55f, 0.58f, 0.62f, 1};

ImU32 U32(const ImVec4& c) { return ImGui::ColorConvertFloat4ToU32(c); }

// "LHB-D7B1AD76" -> "D7B1AD76".
std::string Short(const std::string& serial) {
  const auto dash = serial.find('-');
  return dash == std::string::npos ? serial : serial.substr(dash + 1);
}

std::string BaseLabel(const State& s, const std::string& serial) {
  if (const std::string& own = TheNames().Of(serial); !own.empty()) return own;  // 518
  for (const auto& b : s.bases)
    if (b.serial == serial && !b.channel.empty()) return "ch " + b.channel + " (" + Short(serial) + ")";
  return Short(serial);
}

std::string DeviceName(const Device& d) {
  if (const std::string& own = TheNames().Of(d.serial); !own.empty()) return own;  // 518
  std::string kind = d.role == "hmd" ? "Headset" : d.role == "controller" ? "Controller" : "Tracker";
  if (d.hand == "left_hand") kind += " (left)";
  else if (d.hand == "right_hand") kind += " (right)";
  return kind;
}

// What the user should read for a device's tracking state.
void StateText(const Device& d) {
  if (!d.connected) { ImGui::TextColored(kOff, "Off"); return; }
  if (!d.enabled) { ImGui::TextColored(kOff, "Disabled"); return; }
  if (d.state == "tracking") ImGui::TextColored(kGood, "Tracking");
  else if (d.state == "coasting") ImGui::TextColored(kWarn, "Briefly hidden");
  else if (d.state == "lost") ImGui::TextColored(kBad, "Lost - no base sees it");
  else if (d.state == "acquiring") ImGui::TextColored(kInfo, "Finding its place");
  else ImGui::TextColored(kOff, "Waiting for light");
}

int SeenBy(const Device& d) {
  int n = 0;
  for (const auto& c : d.coverage) n += c.sensors >= 3;
  return n;
}

// A base's placement in plain words.
void PlacementText(const Base& b, double settleSigma) {
  if (b.origin) ImGui::TextColored(kGood, "Reference point");
  else if (b.locked) ImGui::TextColored(kGood, "Locked");
  else if (!b.placed) ImGui::TextColored(kWarn, "Not placed yet");
  else if (b.learned) ImGui::TextColored(kGood, "Placed (%.1f mm)", b.sigma * 1000);
  else ImGui::TextColored(kWarn, "Learning (%.0f mm, needs %.0f)", b.sigma * 1000, settleSigma * 1000);
}

}  // namespace

void DrawConnection(const TelemetryClient& client) {
  if (client.Connected()) {
    ImGui::TextColored(kGood, "Connected");
    ImGui::SameLine();
    ImGui::TextDisabled("to openhouse %s in %s (pid %d)", client.Version().empty() ? "(older than 1.0)" : client.Version().c_str(),
                        client.Host().empty() ? "?" : client.Host().c_str(), client.Pid());
  } else {
    ImGui::TextColored(kBad, "Not connected");
    ImGui::SameLine();
    ImGui::TextDisabled("Start SteamVR (or Monado) with the openhouse driver; retrying on port %d", client.Port());
  }
}

void DrawRoom(const State& s) {
  int visible = 0;
  std::string waiting;
  const Base* worst = nullptr;
  for (const auto& b : s.bases) {
    if (!b.seen) continue;
    ++visible;
    if (b.origin || (b.placed && b.learned)) continue;  // as the driver settles
    if (!worst || b.sigma > worst->sigma) worst = &b;
  }
  if (visible == 0) {
    ImGui::TextColored(kWarn, "No base stations seen yet");
    ImGui::TextDisabled("Turn the base stations on and point a tracked device at them.");
    return;
  }
  if (s.room.settled) {
    ImGui::TextColored(kGood, "Room ready");
    ImGui::SameLine();
    ImGui::TextDisabled("- all %d visible base stations are placed", visible);
  } else {
    ImGui::TextColored(kWarn, "Room still learning");
    if (worst) {
      ImGui::SameLine();
      ImGui::TextDisabled("- waiting for %s", BaseLabel(s, worst->serial).c_str());
      ImGui::TextWrapped("Move a controller or tracker where that base station and another one both see it, "
                         "slowly, for a minute.");
    }
  }
}

void DrawDevices(const State& s, Detail detail) {
  const bool adv = detail == Detail::Advanced;
  const int columns = adv ? 8 : 5;
  if (!ImGui::BeginTable("devices", columns, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp))
    return;
  ImGui::TableSetupColumn("Device");
  ImGui::TableSetupColumn("Serial");
  ImGui::TableSetupColumn("Status");
  ImGui::TableSetupColumn("Battery");
  ImGui::TableSetupColumn("Seen by");
  if (adv) {
    ImGui::TableSetupColumn("Position (m)");
    ImGui::TableSetupColumn("Speed");
    ImGui::TableSetupColumn("Tracking from");
  }
  ImGui::TableHeadersRow();
  for (const auto& d : s.devices) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(DeviceName(d).c_str());
    ImGui::TableNextColumn();
    ImGui::TextDisabled("%s", d.serial.c_str());
    ImGui::TableNextColumn();
    StateText(d);
    ImGui::TableNextColumn();
    if (d.battery) ImGui::TextColored(*d.battery <= 15 ? kBad : *d.battery <= 30 ? kWarn : kGood, "%d%%%s", *d.battery, d.charging ? " +" : "");
    else ImGui::TextDisabled("-");
    ImGui::TableNextColumn();
    const int seen = SeenBy(d);
    if (!d.connected) ImGui::TextDisabled("-");
    else ImGui::TextColored(seen >= 2 ? kGood : seen == 1 ? kWarn : kBad, "%d base%s", seen, seen == 1 ? "" : "s");
    if (ImGui::IsItemHovered() && !d.coverage.empty()) {
      ImGui::BeginTooltip();
      for (const auto& c : d.coverage) ImGui::Text("%s: %.1f sensors lit", BaseLabel(s, c.base).c_str(), c.sensors);
      ImGui::EndTooltip();
    }
    if (adv) {
      ImGui::TableNextColumn();
      if (d.valid) ImGui::Text("%.2f %.2f %.2f", d.p[0], d.p[1], d.p[2]);
      else ImGui::TextDisabled("-");
      ImGui::TableNextColumn();
      ImGui::Text("%.2f m/s", std::sqrt(d.v[0] * d.v[0] + d.v[1] * d.v[1] + d.v[2] * d.v[2]));
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(d.primary.empty() ? "-" : BaseLabel(s, d.primary).c_str());
    }
  }
  ImGui::EndTable();

  if (!adv) return;
  // Per device: how much of each base's light it gets right now.
  for (const auto& d : s.devices) {
    if (!d.connected || d.coverage.empty()) continue;
    if (!ImGui::TreeNode(d.serial.c_str(), "%s %s: light per base", DeviceName(d).c_str(), d.serial.c_str())) continue;
    for (const auto& c : d.coverage) {
      const bool inFilter = std::find(d.bases.begin(), d.bases.end(), c.base) != d.bases.end();
      char overlay[64];
      std::snprintf(overlay, sizeof overlay, "%.1f sensors, %d sweeps", c.sensors, c.frames);
      ImGui::ProgressBar(float(std::min(c.sensors / 12.0, 1.0)), ImVec2(220, 0), overlay);
      ImGui::SameLine();
      ImGui::Text("%s%s", BaseLabel(s, c.base).c_str(), inFilter ? "" : "  (not used yet)");
    }
    ImGui::TreePop();
  }
}

void DrawBases(const State& s, Detail detail) {
  const bool adv = detail == Detail::Advanced;
  if (!ImGui::BeginTable("bases", adv ? 7 : 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp))
    return;
  ImGui::TableSetupColumn("Channel");
  ImGui::TableSetupColumn("Serial");
  ImGui::TableSetupColumn("Seen");
  ImGui::TableSetupColumn("Placement");
  if (adv) {
    ImGui::TableSetupColumn("Evidence");
    ImGui::TableSetupColumn("Position (m)");
    ImGui::TableSetupColumn("Faults");
  }
  ImGui::TableHeadersRow();
  for (const auto& b : s.bases) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(b.channel.empty() ? "?" : b.channel.c_str());
    ImGui::TableNextColumn();
    ImGui::TextDisabled("%s", b.serial.c_str());
    ImGui::TableNextColumn();
    if (b.seen) ImGui::TextColored(kGood, "Yes");
    else ImGui::TextColored(kOff, "Not this session");
    ImGui::TableNextColumn();
    PlacementText(b, s.room.settleSigma);
    if (adv) {
      ImGui::TableNextColumn();
      ImGui::Text("%d keyframes", b.observations);
      ImGui::TableNextColumn();
      if (b.placed) ImGui::Text("%.2f %.2f %.2f", b.p[0], b.p[1], b.p[2]);
      else ImGui::TextDisabled("-");
      ImGui::TableNextColumn();
      if (b.faults) ImGui::TextColored(kBad, "0x%02x", b.faults);
      else ImGui::TextDisabled("none");
    }
  }
  ImGui::EndTable();
}

void DrawReceivers(const State& s) {
  if (s.receivers.empty()) { ImGui::TextDisabled("No wireless receivers (dongles) plugged in"); return; }
  for (const auto& [serial, connected] : s.receivers)
    ImGui::BulletText("%s: %s", serial.c_str(), connected.empty() ? "no device paired/connected" : connected.c_str());
}

namespace {
using V3 = std::array<double, 3>;
V3 Rotate(const std::array<double, 4>& q, const V3& v) {  // q: w x y z
  const double w = q[0], x = q[1], y = q[2], z = q[3];
  const V3 u{x, y, z};
  const V3 t{2 * (u[1] * v[2] - u[2] * v[1]), 2 * (u[2] * v[0] - u[0] * v[2]), 2 * (u[0] * v[1] - u[1] * v[0])};
  return {v[0] + w * t[0] + (u[1] * t[2] - u[2] * t[1]), v[1] + w * t[1] + (u[2] * t[0] - u[0] * t[2]),
          v[2] + w * t[2] + (u[0] * t[1] - u[1] * t[0])};
}
V3 Add(const V3& a, const V3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }

// An orbit camera around a target, perspective-projected onto a rectangle.
struct Camera {
  double yaw = 0.6, pitch = 0.55, distance = 7;
  V3 target{0, 1, 0};
  ImVec2 origin, size;
  // false when behind the camera. 518: *scale, pixels a metre spans at that point.
  bool Project(const V3& p, ImVec2* out, float* scale = nullptr) const {
    const double cy = std::cos(yaw), sy = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch);
    const V3 eye{target[0] + distance * cp * sy, target[1] + distance * sp, target[2] + distance * cp * cy};
    // camera basis: forward toward target
    V3 f{target[0] - eye[0], target[1] - eye[1], target[2] - eye[2]};
    const double fn = std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    for (auto& c : f) c /= fn;
    V3 r{f[2], 0, -f[0]};  // forward x up(0,1,0), normalized
    const double rn = std::hypot(r[0], r[2]);
    r = {-r[0] / rn, 0, -r[2] / rn};
    const V3 u{r[1] * f[2] - r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] - r[1] * f[0]};
    const V3 d{p[0] - eye[0], p[1] - eye[1], p[2] - eye[2]};
    const double z = d[0] * f[0] + d[1] * f[1] + d[2] * f[2];
    if (z < 0.05) return false;
    const double x = d[0] * r[0] + d[1] * r[1] + d[2] * r[2], y = d[0] * u[0] + d[1] * u[1] + d[2] * u[2];
    const double focal = std::min(size.x, size.y) * 1.1;
    *out = ImVec2(float(origin.x + size.x / 2 + focal * x / z), float(origin.y + size.y / 2 - focal * y / z));
    if (scale) *scale = float(focal / z);
    return true;
  }
};

void Line3(ImDrawList* draw, const Camera& cam, const V3& a, const V3& b, ImU32 color, float width = 1) {
  ImVec2 pa, pb;
  if (cam.Project(a, &pa) && cam.Project(b, &pb)) draw->AddLine(pa, pb, color, width);
}

// ---- 518: the links between a device and its base stations ----
// One link: a base station in the device's filter (what it tracks from), or one that only
// lights it. Drawn as a line on the map and listed in the tooltip.
struct Link {
  const Device* device = nullptr;
  const Base* base = nullptr;
  bool used = false, primary = false;
  double sensors = 0;  // of the device, lit by the base, in the last half second
  int frames = 0;
  std::string behind;  // what of the room plan stands between them: a block, "the body"; "" nothing
};

// A line with gaps: a link the room plan says is blocked.
void DashedLine3(ImDrawList* draw, const Camera& cam, const V3& a, const V3& b, ImU32 color, float width) {
  const double length = std::sqrt((b[0] - a[0]) * (b[0] - a[0]) + (b[1] - a[1]) * (b[1] - a[1]) + (b[2] - a[2]) * (b[2] - a[2]));
  const int pieces = std::max(2, int(length / 0.12));
  for (int k = 0; k < pieces; k += 2) {
    const double t0 = double(k) / pieces, t1 = double(k + 1) / pieces;
    Line3(draw, cam, {a[0] + (b[0] - a[0]) * t0, a[1] + (b[1] - a[1]) * t0, a[2] + (b[2] - a[2]) * t0},
          {a[0] + (b[0] - a[0]) * t1, a[1] + (b[1] - a[1]) * t1, a[2] + (b[2] - a[2]) * t1}, color, width);
  }
}

// The room plan's blocks: see-through faces, far ones first, then their edges and names.
void DrawBlocks(ImDrawList* draw, const Camera& cam, const RoomPlan& plan, const PlanFrame& frame) {
  struct Face { ImVec2 corner[4]; float depth; ImU32 color; };
  std::vector<Face> faces;
  static const int kFaces[6][4] = {{0, 1, 2, 3}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
  for (size_t i = 0; i < plan.blocks.size(); ++i) {
    const auto corners = plan.Corners(plan.blocks[i], frame);
    ImVec2 at[8];
    float scale[8];
    bool all = true;
    for (int k = 0; k < 8; ++k) all = cam.Project(corners[size_t(k)], &at[k], &scale[k]) && all;
    if (!all) continue;  // partly behind the camera: left out rather than drawn wrong
    const bool chosen = int(i) == plan.selected;
    const ImU32 fill = chosen ? IM_COL32(255, 220, 140, 46) : IM_COL32(150, 170, 200, 34);
    for (const auto& f : kFaces) {
      Face face;
      float nearness = 0;
      for (int k = 0; k < 4; ++k) { face.corner[k] = at[f[k]]; nearness += scale[f[k]]; }
      face.depth = nearness;  // a bigger scale is nearer
      face.color = fill;
      faces.push_back(face);
    }
  }
  std::sort(faces.begin(), faces.end(), [](const Face& a, const Face& b) { return a.depth < b.depth; });
  for (const auto& face : faces) draw->AddConvexPolyFilled(face.corner, 4, face.color);
  for (size_t i = 0; i < plan.blocks.size(); ++i) {
    const auto corners = plan.Corners(plan.blocks[i], frame);
    const bool chosen = int(i) == plan.selected;
    const ImU32 edge = chosen ? IM_COL32(255, 220, 140, 255) : IM_COL32(150, 170, 200, 200);
    for (int k = 0; k < 4; ++k) {
      Line3(draw, cam, corners[size_t(k)], corners[size_t((k + 1) % 4)], edge, chosen ? 2.f : 1.2f);
      Line3(draw, cam, corners[size_t(k) + 4], corners[size_t((k + 1) % 4) + 4], edge, chosen ? 2.f : 1.2f);
      Line3(draw, cam, corners[size_t(k)], corners[size_t(k) + 4], edge, chosen ? 2.f : 1.2f);
    }
    V3 top{0, 0, 0};
    for (int k = 4; k < 8; ++k) for (int c = 0; c < 3; ++c) top[size_t(c)] += corners[size_t(k)][size_t(c)] / 4;
    ImVec2 p;
    if (cam.Project(top, &p)) {
      const ImVec2 text = ImGui::CalcTextSize(plan.blocks[i].name.c_str());
      draw->AddText({p.x - text.x / 2, p.y - text.y / 2}, edge, plan.blocks[i].name.c_str());
    }
  }
}

// The player: each pill a thick line with round ends, as wide as it is at that distance.
void DrawPlayer(ImDrawList* draw, const Camera& cam, const std::vector<Pill>& pills) {
  const ImU32 body = IM_COL32(120, 200, 255, 95), rim = IM_COL32(120, 200, 255, 190);
  for (const auto& pill : pills) {
    ImVec2 a, b;
    float sa = 0, sb = 0;
    if (!cam.Project(pill.a, &a, &sa) || !cam.Project(pill.b, &b, &sb)) continue;
    const float ra = std::max(1.5f, float(pill.radius) * sa), rb = std::max(1.5f, float(pill.radius) * sb);
    draw->AddLine(a, b, body, ra + rb);
    draw->AddCircleFilled(a, ra, body);
    draw->AddCircleFilled(b, rb, body);
    draw->AddCircle(a, ra, rim);
    draw->AddCircle(b, rb, rim);
  }
}

const Base* FindBase(const State& s, const std::string& serial) {
  for (const auto& b : s.bases)
    if (b.serial == serial) return &b;
  return nullptr;
}

// Every link of one device (base == nullptr) or of one base station (device == nullptr).
std::vector<Link> Links(const State& s, const Device* device, const Base* base) {
  std::vector<Link> links;
  for (const auto& d : s.devices) {
    if (device && &d != device) continue;
    if (!d.connected) continue;
    auto add = [&](const std::string& serial) -> Link* {
      for (auto& l : links)
        if (l.device == &d && l.base->serial == serial) return &l;
      const Base* b = FindBase(s, serial);
      if (!b || (base && b != base)) return nullptr;
      links.push_back({&d, b});
      return &links.back();
    };
    for (const auto& serial : d.bases)
      if (Link* l = add(serial)) { l->used = true; l->primary = serial == d.primary; }
    for (const auto& c : d.coverage)
      if (c.frames > 0)
        if (Link* l = add(c.base)) { l->sensors = c.sensors; l->frames = c.frames; }
  }
  return links;
}

// Green: tracked from and well lit. Amber: tracked from, little light. Grey: tracked from, no
// light now (a slot held for it). Blue: lights the device, not one of its four.
ImVec4 LinkColor(const Link& l) {
  if (!l.used) return kInfo;
  if (l.frames > 0 && l.sensors >= 3) return kGood;
  if (l.frames > 0) return kWarn;
  return kOff;
}

const char* LinkText(const Link& l) {
  if (l.primary) return "main";
  if (!l.used) return "lights it, not used";
  return l.frames > 0 ? "used" : "used, no light now";
}
}  // namespace

void DrawMap(const State& s) {
  static Camera cam;
  static bool framed = false;
  ImDrawList* draw = ImGui::GetWindowDrawList();
  cam.origin = ImGui::GetCursorScreenPos();
  ImVec2 size = ImGui::GetContentRegionAvail();
  cam.size = ImVec2(std::max(size.x, 120.f), std::max(size.y, 120.f));
  ImGui::InvisibleButton("map", cam.size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
  const ImGuiIO& io = ImGui::GetIO();
  // Frame the room once there is something to frame (and on double-click).
  auto frame = [&] {
    double lo[3] = {1e9, 1e9, 1e9}, hi[3] = {-1e9, -1e9, -1e9};
    int n = 0;
    auto take = [&](const V3& p) { for (int k = 0; k < 3; ++k) { lo[k] = std::min(lo[k], p[k]); hi[k] = std::max(hi[k], p[k]); } ++n; };
    for (const auto& b : s.bases) if (b.placed) take(b.p);
    for (const auto& d : s.devices) if (d.valid) take(d.p);
    if (!n) return false;
    cam.target = {(lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, (lo[2] + hi[2]) / 2};
    cam.distance = std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2], 3.0}) * 1.6;
    return true;
  };
  if (!framed) framed = frame();
  if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) frame();
  if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
    cam.yaw -= io.MouseDelta.x * 0.008;
    cam.pitch = std::clamp(cam.pitch + io.MouseDelta.y * 0.008, -1.4, 1.5);
  }
  if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Right)) {
    const double k = cam.distance * 0.0015;
    cam.target[0] -= (std::cos(cam.yaw) * io.MouseDelta.x) * k;
    cam.target[2] += (std::sin(cam.yaw) * io.MouseDelta.x) * k;
    cam.target[1] += io.MouseDelta.y * k;
  }
  if (ImGui::IsItemHovered() && io.MouseWheel != 0) cam.distance = std::clamp(cam.distance * std::pow(0.88, io.MouseWheel), 0.5, 60.0);

  // 518: the device or base station under the mouse, and the one clicked: its links stay drawn
  // until it is clicked again (or empty floor is).
  std::string& pinned = TheMapFocus().pinned;  // 518: the list beside the map pins it too (map_list.hpp)
  static ImVec2 pressedAt;
  // OPENHOUSE_OVERLAY_FOCUS=<serial> (testing, with OPENHOUSE_OVERLAY_SNAPSHOT): the one clicked.
  static bool focusFromEnvironment = false;
  if (!focusFromEnvironment) {
    focusFromEnvironment = true;
    if (const char* serial = std::getenv("OPENHOUSE_OVERLAY_FOCUS")) pinned = serial;
  }
  std::string under;
  {
    const float reach = ImGui::GetFontSize() * 1.2f;
    float best = reach * reach;
    const auto consider = [&](const V3& p, const std::string& serial) {
      ImVec2 at;
      if (!cam.Project(p, &at)) return;
      const float dx = at.x - io.MousePos.x, dy = at.y - io.MousePos.y;
      if (dx * dx + dy * dy < best) { best = dx * dx + dy * dy; under = serial; }
    };
    if (ImGui::IsItemHovered()) {
      for (const auto& d : s.devices) if (d.valid && d.connected) consider(d.p, d.serial);
      for (const auto& b : s.bases) if (b.placed) consider(b.p, b.serial);
    }
    if (ImGui::IsItemActivated()) pressedAt = io.MousePos;
    if (ImGui::IsItemDeactivated() && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
      const float dx = io.MousePos.x - pressedAt.x, dy = io.MousePos.y - pressedAt.y;
      if (dx * dx + dy * dy < 16) pinned = under == pinned ? std::string() : under;  // a click, not a drag
    }
  }
  const std::string& listed = TheMapFocus().hovered;  // 518: the one pointed at in the list
  const std::string& focus = !under.empty() ? under : !listed.empty() ? listed : pinned;
  const Device* focusDevice = nullptr;
  const Base* focusBase = nullptr;
  if (!focus.empty()) {
    for (const auto& d : s.devices) if (d.serial == focus && d.valid && d.connected) focusDevice = &d;
    if (const Base* b = focusDevice ? nullptr : FindBase(s, focus); b && b->placed) focusBase = b;
  }
  // 518: the room plan (room_plan.hpp): its blocks and the player, and what of them stands
  // between a device and a base station.
  RoomPlan& plan = ThePlan();
  const PlanFrame planFrame = plan.Frame(s);
  const std::vector<Pill> pills = plan.showPlayer ? plan.Player(s) : std::vector<Pill>();
  std::vector<Link> links = focusDevice || focusBase ? Links(s, focusDevice, focusBase) : std::vector<Link>();
  bool anyBehind = false;
  for (auto& l : links) {
    if (l.device->valid && l.base->placed) l.behind = plan.Blocking(planFrame, pills, l.base->p, *l.device);
    anyBehind |= !l.behind.empty();
  }
  {  // 518: the list beside the map says the same in words (map_list.hpp)
    auto& rows = TheMapFocus().Rows(focusDevice || focusBase ? focus : std::string(), links.size());
    for (size_t i = 0; i < links.size(); ++i) {
      const Link& l = links[i];
      rows[i].name = focusDevice ? BaseLabel(s, l.base->serial) : DeviceName(*l.device);
      rows[i].text = LinkText(l);
      rows[i].sensors = l.frames > 0 ? l.sensors : -1;
      rows[i].behind = l.behind;
      rows[i].color = LinkColor(l);
    }
  }
  const ImU32 ring = IM_COL32(255, 255, 255, 230);

  const ImVec2 end(cam.origin.x + cam.size.x, cam.origin.y + cam.size.y);
  draw->AddRectFilled(cam.origin, end, IM_COL32(18, 21, 26, 255), 4);
  draw->PushClipRect(cam.origin, end, true);
  // Floor grid at the lowest device/base height minus a little: the room's own floor
  // isn't known here, so it is only a reference for direction and scale (1 m).
  double floorY = cam.target[1] - 1.5;
  for (const auto& d : s.devices) if (d.valid) floorY = std::min(floorY, d.p[1] - 0.2);
  if (planFrame.valid && planFrame.floorKnown) floorY = planFrame.floorY;  // 518: the floor the user set
  const int half = 6;
  const double gx = std::round(cam.target[0]), gz = std::round(cam.target[2]);
  for (int k = -half; k <= half; ++k) {
    const ImU32 c = k == 0 ? IM_COL32(70, 78, 90, 255) : IM_COL32(40, 45, 52, 255);
    Line3(draw, cam, {gx + k, floorY, gz - half}, {gx + k, floorY, gz + half}, c);
    Line3(draw, cam, {gx - half, floorY, gz + k}, {gx + half, floorY, gz + k}, c);
  }
  // 518: the room plan, then the links of the one in focus, under the markers. Thick: the main
  // base station. With gaps: the plan has something in the way.
  // 518: what else draws on the map, through the camera (map_view.hpp): the tracking record
  // under the plan (track_log_ui.hpp), traced outlines over it (trace_ui.hpp).
  const MapView mapView{&cam, [](const void* c, const V3& p, ImVec2* out) { return static_cast<const Camera*>(c)->Project(p, out); }};
  TheTracking().Draw(draw, mapView, planFrame, s, ImGui::IsItemHovered());
  if (plan.showBlocks && planFrame.valid) DrawBlocks(draw, cam, plan, planFrame);
  DrawPlayer(draw, cam, pills);
  TheTrace().Draw(draw, mapView, planFrame);
  for (const auto& l : links) {
    if (!l.device->valid || !l.base->placed) continue;
    ImVec4 color = LinkColor(l);
    if (!l.used || l.frames == 0) color.w = 0.6f;
    const float width = l.primary ? 3.5f : l.used ? 2.f : 1.f;
    if (l.behind.empty()) Line3(draw, cam, l.device->p, l.base->p, U32(color), width);
    else DashedLine3(draw, cam, l.device->p, l.base->p, U32(color), width);
  }
  // Base stations: a small pyramid along the direction they sweep (-z of the base).
  for (const auto& b : s.bases) {
    if (!b.placed) continue;
    const ImU32 col = U32(!b.seen ? kOff : (b.origin || b.learned) ? kGood : kWarn);
    const V3 tip = b.p;
    const double l = 0.35, w = 0.18;
    const V3 corners[4] = {Add(tip, Rotate(b.q, {-w, -w, -l})), Add(tip, Rotate(b.q, {w, -w, -l})),
                           Add(tip, Rotate(b.q, {w, w, -l})), Add(tip, Rotate(b.q, {-w, w, -l}))};
    for (int k = 0; k < 4; ++k) {
      Line3(draw, cam, tip, corners[k], col, 1.5f);
      Line3(draw, cam, corners[k], corners[(k + 1) % 4], col, 1.5f);
    }
    Line3(draw, cam, tip, {tip[0], floorY, tip[2]}, IM_COL32(60, 66, 76, 255));  // drop line: height at a glance
    ImVec2 p;
    if (cam.Project(tip, &p)) {
      const std::string& own = TheNames().Of(b.serial);  // 518
      const std::string label = !own.empty() ? own : b.channel.empty() ? Short(b.serial) : "ch " + b.channel;
      draw->AddText({p.x + 8, p.y - 16}, IM_COL32(220, 222, 226, 255), label.c_str());
      if (&b == focusBase) draw->AddCircle(p, 9.f, ring, 0, 2.f);  // 518
    }
  }
  // Devices: a dot and their own axes (red x, green y, blue z), 10 cm.
  for (const auto& d : s.devices) {
    if (!d.valid || !d.connected) continue;
    const ImVec4 col = d.state == "tracking" ? kGood : d.state == "coasting" ? kWarn : kBad;
    Line3(draw, cam, d.p, Add(d.p, Rotate(d.q, {0.1, 0, 0})), IM_COL32(230, 80, 80, 255), 2);
    Line3(draw, cam, d.p, Add(d.p, Rotate(d.q, {0, 0.1, 0})), IM_COL32(80, 220, 100, 255), 2);
    Line3(draw, cam, d.p, Add(d.p, Rotate(d.q, {0, 0, 0.1})), IM_COL32(90, 140, 255, 255), 2);
    Line3(draw, cam, d.p, {d.p[0], floorY, d.p[2]}, IM_COL32(60, 66, 76, 255));
    ImVec2 p;
    if (cam.Project(d.p, &p)) {
      draw->AddCircleFilled(p, d.role == "hmd" ? 6.f : 4.5f, U32(col));
      draw->AddText({p.x + 8, p.y - 6}, IM_COL32(200, 204, 210, 255), DeviceName(d).c_str());
      if (&d == focusDevice) draw->AddCircle(p, 9.f, ring, 0, 2.f);  // 518
    }
  }
  draw->PopClipRect();
  draw->AddText({cam.origin.x + 8, cam.origin.y + 6}, IM_COL32(140, 146, 154, 255),
                "Drag: orbit   Right-drag: pan   Scroll: zoom   Double-click: fit   (1 m grid)");
  // 518: what the links mean, and who they join, by name.
  const float line = ImGui::GetTextLineHeightWithSpacing();
  draw->AddText({cam.origin.x + 8, cam.origin.y + 6 + line}, IM_COL32(140, 146, 154, 255),
                "Point at a device or base station: what it tracks from. Click: keep it shown");
  if (focusDevice || focusBase) {
    float x = cam.origin.x + 8;
    const float y = end.y - line - 4;
    const auto key = [&](const ImVec4& color, const char* text) {
      draw->AddText({x, y}, U32(color), text);
      x += ImGui::CalcTextSize(text).x + ImGui::GetFontSize() * 1.5f;
    };
    key(kGood, "tracked from");
    key(kWarn, "little light");
    key(kOff, "no light now");
    key(kInfo, "lights it, not used");
    if (anyBehind) key(ImVec4(0.78f, 0.80f, 0.84f, 1), "- - -  something in the way");
  }
  if (!under.empty() && (focusDevice || focusBase)) {
    // An unnamed device beside others of its kind: its serial tells them apart.
    const auto deviceLabel = [](const Device& d) {
      return TheNames().Of(d.serial).empty() ? DeviceName(d) + " " + Short(d.serial) : DeviceName(d);
    };
    ImGui::BeginTooltip();
    if (focusDevice) {
      ImGui::TextUnformatted(DeviceName(*focusDevice).c_str());
      ImGui::TextDisabled("%s", focusDevice->serial.c_str());
      StateText(*focusDevice);
    } else {
      ImGui::TextUnformatted(BaseLabel(s, focusBase->serial).c_str());
      ImGui::TextDisabled("%s", focusBase->serial.c_str());
    }
    ImGui::Separator();
    if (links.empty()) ImGui::TextDisabled("%s", focusDevice ? "No base station yet" : "No device uses or sees it");
    for (const auto& l : links) {
      ImGui::TextColored(LinkColor(l), "%s", focusDevice ? BaseLabel(s, l.base->serial).c_str() : deviceLabel(*l.device).c_str());
      ImGui::SameLine();
      if (l.frames > 0) ImGui::TextDisabled("%s, %.1f sensors", LinkText(l), l.sensors);
      else ImGui::TextDisabled("%s", LinkText(l));
      if (!l.behind.empty()) {
        ImGui::SameLine();
        ImGui::TextColored(kWarn, "behind %s", l.behind.c_str());
      }
    }
    ImGui::EndTooltip();
  }
}

}  // namespace openhouse::viewer
