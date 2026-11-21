// 518: see track_log_ui.hpp.
#include "track_log_ui.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <functional>
#include <unordered_map>

#include "names.hpp"

#ifdef _WIN32
#include <windows.h>
#endif

namespace openhouse::viewer {
namespace {
namespace fs = std::filesystem;
const ImVec4 kGood{0.36f, 0.80f, 0.45f, 1}, kWarn{1.00f, 0.78f, 0.30f, 1}, kBad{1.00f, 0.42f, 0.40f, 1};
constexpr std::size_t kKeepSessions = 60;
constexpr int kMaxMarks = 400;

ImU32 U32(const ImVec4& c) { return ImGui::ColorConvertFloat4ToU32(c); }

std::string Utf8(const fs::path& path) {
  const auto text = path.u8string();
  return std::string(text.begin(), text.end());
}

fs::path FromUtf8(const std::string& text) { return fs::path(std::u8string(text.begin(), text.end())); }

// Beside overlay.json (ui.cpp, SettingsPath).
fs::path TrackingFolder() {
#ifdef _WIN32
  const char* base = std::getenv("APPDATA");
  return fs::path(base ? base : ".") / "lh" / "tracking";
#else
  if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg) return fs::path(xdg) / "lh" / "tracking";
  const char* home = std::getenv("HOME");
  return fs::path(home ? home : ".") / ".config" / "lh" / "tracking";
#endif
}

double UnixNow() { return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count(); }

std::string Stamp(double unix, const char* format) {
  const std::time_t seconds = std::time_t(unix);
  std::tm local{};
#ifdef _WIN32
  localtime_s(&local, &seconds);
#else
  localtime_r(&seconds, &local);
#endif
  char text[40] = "";
  std::strftime(text, sizeof text, format, &local);
  return text;
}

// One process records a session. Windows: whoever made the named mutex, for as long as it
// lives; named after the folder, so a test with its own settings folder is its own recorder.
bool TakeRecorderRole(const fs::path& folder) {
#ifdef _WIN32
  const std::wstring name = L"openhouse518.tracking." + std::to_wstring(std::hash<std::string>{}(Utf8(folder)));
  const HANDLE mutex = CreateMutexW(nullptr, FALSE, name.c_str());
  if (!mutex) return true;
  if (GetLastError() != ERROR_ALREADY_EXISTS) return true;  // kept open until the process ends
  CloseHandle(mutex);
  return false;
#else
  (void)folder;
  return true;
#endif
}

std::string Label(const std::string& serial) {
  const std::string& own = TheNames().Of(serial);
  return own.empty() ? serial : own;
}

// "…/2026-11-19_16-47-29.json" -> "2026-11-19 16:47".
std::string SessionLabel(const std::string& file) {
  std::string name = Utf8(FromUtf8(file).stem());
  if (name.size() >= 16) {
    name[10] = ' ';
    name[13] = ':';
    name.resize(16);
  }
  return name;
}

std::string Duration(double seconds) {
  char text[32];
  if (seconds < 60) std::snprintf(text, sizeof text, "%.1f s", seconds);
  else if (seconds < 3600) std::snprintf(text, sizeof text, "%d min %02d s", int(seconds) / 60, int(seconds) % 60);
  else std::snprintf(text, sizeof text, "%d h %02d min", int(seconds) / 3600, int(seconds) % 3600 / 60);
  return text;
}

// 0 good (green), a half middling (yellow), 1 bad (red).
ImU32 Ramp(float t, float alpha) {
  const float r = t < 0.5f ? 92 + (255 - 92) * t * 2 : 255;
  const float g = t < 0.5f ? 204 : 204 - (204 - 107) * (t - 0.5f) * 2;
  const float b = t < 0.5f ? 115 - (115 - 80) * t * 2 : 80 + (102 - 80) * (t - 0.5f) * 2;
  return IM_COL32(int(r), int(g), int(b), int(alpha));
}

Vec3 Turn(const std::array<double, 4>& q, const Vec3& v) {  // q: w x y z
  const double w = q[0];
  const Vec3 u{q[1], q[2], q[3]};
  const Vec3 t{2 * (u[1] * v[2] - u[2] * v[1]), 2 * (u[2] * v[0] - u[0] * v[2]), 2 * (u[0] * v[1] - u[1] * v[0])};
  return {v[0] + w * t[0] + (u[1] * t[2] - u[2] * t[1]), v[1] + w * t[1] + (u[2] * t[0] - u[0] * t[2]), v[2] + w * t[2] + (u[0] * t[1] - u[1] * t[0])};
}
}  // namespace

Tracking& TheTracking() {
  static Tracking tracking;
  return tracking;
}

Tracking::~Tracking() {
  if (recorder_ && record_.Dirty()) record_.session.Save(file_);
}

void Tracking::ListFiles() {
  files_.clear();
  std::error_code ec;
  for (const auto& entry : fs::directory_iterator(FromUtf8(folder_), ec))
    if (entry.path().extension() == ".json") files_.push_back(Utf8(entry.path()));
  std::sort(files_.rbegin(), files_.rend());  // named by their start: the newest first
}

void Tracking::Decide(double now) {
  decided_ = true;
  // OPENHOUSE_OVERLAY_TRACKING=hidden|stations|station[,point][,device=<serial>] (testing, with a
  // snapshot): the record shown on the map from the start, its section open, the floor coloured
  // that way; "point": the newest loss told about as if the mouse were on it; "device": only that one.
  if (const char* text = std::getenv("OPENHOUSE_OVERLAY_TRACKING")) {
    const std::string spec = text;
    show_ = opened_ = true;
    colour_ = spec.rfind("stations", 0) == 0 ? Colour::Stations : spec.rfind("station", 0) == 0 ? Colour::OneStation : Colour::Hidden;
    pointNewest_ = spec.find(",point") != std::string::npos;
    if (const auto at = spec.find(",device="); at != std::string::npos) device_ = spec.substr(at + 8, spec.find(',', at + 1) - at - 8);
  }
  const fs::path folder = TrackingFolder();
  folder_ = Utf8(folder);
  recorder_ = TakeRecorderRole(folder);
  if (!recorder_) return;
  file_ = Utf8(folder / (Stamp(UnixNow(), "%Y-%m-%d_%H-%M-%S") + ".json"));
  nextSave_ = now + 60;
  ListFiles();
  std::error_code ec;
  for (std::size_t i = kKeepSessions; i < files_.size(); ++i) fs::remove(FromUtf8(files_[i]), ec);
}

void Tracking::Poll(double now, bool connected, const State& s) {
  if (!decided_) Decide(now);
  if (recorder_ && connected && s.time != lastState_) {
    lastState_ = s.time;
    RoomPlan& plan = ThePlan();
    // The record's places hang on the plan's two base stations, whether its panel was ever opened or not.
    if (plan.ChooseAnchors(s)) record_.Feed(s, plan.Frame(s), plan.AnchorA(), plan.AnchorB(), UnixNow());
  }
  if (recorder_ && record_.Dirty() && now >= nextSave_) {
    nextSave_ = now + 60;
    if (record_.session.Save(file_)) record_.Saved();
  }
  // Not the recorder: "this session" is the recorder's file, read again now and then while it is shown.
  if (!recorder_ && show_ && viewing_.empty() && now >= nextFollow_) {
    nextFollow_ = now + 10;
    ListFiles();
    if (!files_.empty()) loaded_.Load(files_[0]);
  }
}

void Tracking::Notes(const std::deque<LogLine>& logs, uint64_t received, double stateTime) {
  if (!recorder_ || received == notesSeen_ || stateTime <= 0) return;
  const std::size_t fresh = std::size_t(std::min<uint64_t>(received - notesSeen_, logs.size()));
  notesSeen_ = received;
  const double offset = UnixNow() - stateTime;  // the driver's clock to the wall's
  for (std::size_t i = logs.size() - fresh; i < logs.size(); ++i)
    record_.Note(offset + logs[i].time, logs[i].level >= lh::LogLevel::Warn, logs[i].serial, logs[i].text);
}

void Tracking::Panel(const State& s) {
  (void)s;
  if (opened_) ImGui::SetNextItemOpen(true, ImGuiCond_Once);
  if (!ImGui::CollapsingHeader("Tracking record")) return;
  const float field = ImGui::GetFontSize() * 11;
  ImGui::TextWrapped("Where each device lost tracking, and how tracking went across the floor: what a base station covers and where one is missing.");
  ImGui::Checkbox("Show on the map", &show_);

  ImGui::SetNextItemWidth(field);
  if (ImGui::BeginCombo("Session", viewing_.empty() ? "This one" : SessionLabel(viewing_).c_str())) {
    if (ImGui::IsWindowAppearing()) ListFiles();
    if (ImGui::Selectable("This one", viewing_.empty())) {
      viewing_.clear();
      nextFollow_ = 0;
      tilesAt_ = -1;
    }
    for (const auto& file : files_) {
      if (file == file_) continue;  // this session's own file
      if (ImGui::Selectable(SessionLabel(file).c_str(), file == viewing_)) {
        viewing_ = file;
        loaded_.Load(file);
        tilesAt_ = -1;
      }
    }
    ImGui::EndCombo();
  }
  const TrackSession& session = Shown();

  ImGui::SetNextItemWidth(field);
  if (ImGui::BeginCombo("Device", device_.empty() ? "All" : Label(device_).c_str())) {
    if (ImGui::Selectable("All", device_.empty())) { device_.clear(); tilesAt_ = -1; }
    for (const auto& [serial, d] : session.devices)
      if (d.tracked + d.hidden > 0 && ImGui::Selectable((Label(serial) + "##" + serial).c_str(), serial == device_)) { device_ = serial; tilesAt_ = -1; }
    ImGui::EndCombo();
  }
  static const char* const kColours[] = {"Time without tracking", "Base stations seeing it", "One base station's light"};
  ImGui::SetNextItemWidth(field);
  if (ImGui::BeginCombo("Floor", kColours[int(colour_)])) {
    for (int i = 0; i < 3; ++i)
      if (ImGui::Selectable(kColours[i], int(colour_) == i)) { colour_ = Colour(i); tilesAt_ = -1; }
    ImGui::EndCombo();
  }
  if (colour_ == Colour::Hidden) ImGui::TextDisabled("Green: tracked all the time there. Red: a tenth\nof the time or more without tracking.");
  else if (colour_ == Colour::Stations) ImGui::TextDisabled("Green: three base stations or more see it\nthere. Red: one or none.");
  if (colour_ == Colour::OneStation) {
    if (base_.empty() && !session.bases.empty()) base_ = session.bases[0];
    ImGui::SetNextItemWidth(field);
    if (ImGui::BeginCombo("Base station", base_.empty() ? "-" : Label(base_).c_str())) {
      for (const auto& serial : session.bases)
        if (ImGui::Selectable((Label(serial) + "##" + serial).c_str(), serial == base_)) { base_ = serial; tilesAt_ = -1; }
      ImGui::EndCombo();
    }
    ImGui::TextDisabled("Blue: where that base station lights it.");
  }
  ImGui::Checkbox("Losses", &losses_);
  ImGui::SameLine();
  ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6);
  ImGui::DragFloat("or longer", &longerThan_, 0.01f, 0.f, 10.f, "%.2f s", ImGuiSliderFlags_AlwaysClamp);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
    ImGui::SetTooltip("A dot where a device lost tracking, with how it was turned. Amber: briefly hidden. Red: given up. Point at one: the base stations it had");

  const RoomPlan& plan = ThePlan();
  if (session.devices.empty()) {
    ImGui::TextDisabled("%s", recorder_ || !viewing_.empty() ? "Nothing recorded yet." : "The other window records: nothing saved yet.");
    return;
  }
  if (session.anchorA != plan.AnchorA() || session.anchorB != plan.AnchorB())
    ImGui::TextColored(kWarn, "Recorded with the plan hung on other base\nstations: it can't be placed on this map.");
  if (ImGui::BeginTable("tracking", 3, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg)) {
    ImGui::TableSetupColumn("Device");
    ImGui::TableSetupColumn("Losses");
    ImGui::TableSetupColumn("Without tracking");
    ImGui::TableHeadersRow();
    for (const auto& [serial, d] : session.devices) {
      const double time = d.tracked + d.hidden;
      if (time <= 0) continue;
      int count = 0;
      for (const auto& loss : d.losses) count += loss.seconds >= longerThan_;
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(Label(serial).c_str());
      ImGui::TableNextColumn();
      ImGui::Text("%d", count);
      ImGui::TableNextColumn();
      ImGui::Text("%s of %s", Duration(d.hidden).c_str(), Duration(time).c_str());
    }
    ImGui::EndTable();
  }

  // How the driver moved each device from one base station to another.
  const auto base = [&](int index) { return index >= 0 && std::size_t(index) < session.bases.size() ? Label(session.bases[std::size_t(index)]) : std::string("a free place"); };
  if (ImGui::BeginTable("handovers", 4, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg)) {
    ImGui::TableSetupColumn("Device");
    ImGui::TableSetupColumn("Hand-overs");
    ImGui::TableSetupColumn("Usual wait");
    ImGui::TableSetupColumn("Longest");
    ImGui::TableHeadersRow();
    std::vector<float> waits;
    for (const auto& [serial, d] : session.devices) {
      if (d.tracked + d.hidden <= 0) continue;
      waits.clear();
      for (const auto& h : d.handovers)
        if (!h.afterLoss && !h.mainOnly) waits.push_back(h.waited);
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(Label(serial).c_str());
      ImGui::TableNextColumn();
      ImGui::Text("%d", int(waits.size()));
      ImGui::TableNextColumn();
      if (waits.empty()) {
        ImGui::TextDisabled("-");
        ImGui::TableNextColumn();
        ImGui::TextDisabled("-");
        continue;
      }
      std::nth_element(waits.begin(), waits.begin() + std::ptrdiff_t(waits.size() / 2), waits.end());
      ImGui::Text("%.1f s", waits[waits.size() / 2]);
      ImGui::TableNextColumn();
      ImGui::Text("%.1f s", *std::max_element(waits.begin(), waits.end()));
    }
    ImGui::EndTable();
  }
  ImGui::TextDisabled("Hand-over: a base station taking one of a device's\nfour places while it tracks. Wait: how long it had\nlit the device before it got the place.");
  if (!device_.empty()) {
    if (const auto found = session.devices.find(device_); found != session.devices.end()) {
      const TrackDevice& d = found->second;
      if (d.waiting > 0) ImGui::Text("%s with a lit base station waiting", Duration(d.waiting).c_str());
      const std::size_t from = d.handovers.size() > 8 ? d.handovers.size() - 8 : 0;
      for (std::size_t i = d.handovers.size(); i-- > from;) {
        const Handover& h = d.handovers[i];
        const std::string when = Stamp(h.t, "%H:%M:%S");
        if (h.mainOnly) ImGui::TextDisabled("%s  main: %s (was %s)", when.c_str(), base(h.base).c_str(), base(h.replaced).c_str());
        else ImGui::TextDisabled("%s  %s for %s, %.1f s%s%s", when.c_str(), base(h.base).c_str(), base(h.replaced).c_str(), h.waited, h.main ? ", main" : "",
                                 h.afterLoss ? ", after a loss" : "");
      }
    }
  }
  if (!session.notes.empty() && ImGui::TreeNode("notes", "What the driver noted (%d)", int(session.notes.size()))) {
    const std::size_t from = session.notes.size() > 15 ? session.notes.size() - 15 : 0;
    for (std::size_t i = session.notes.size(); i-- > from;) {
      const DriverNote& n = session.notes[i];
      ImGui::TextDisabled("%s  %s", Stamp(n.t, "%H:%M:%S").c_str(), n.serial.empty() ? "" : Label(n.serial).c_str());
      ImGui::TextWrapped("%s", n.text.c_str());
    }
    ImGui::TreePop();
  }
}

// The floor's colours for what the panel chose, from the cells of the device, or of all.
void Tracking::Retile(const TrackSession& session) {
  tiles_.clear();
  int base = -1;
  if (colour_ == Colour::OneStation)
    for (std::size_t i = 0; i < session.bases.size(); ++i)
      if (session.bases[i] == base_) base = int(i);
  std::unordered_map<int64_t, std::array<float, 3>> sums;  // tracked, hidden, lit
  for (const auto& [serial, d] : session.devices) {
    if (!device_.empty() && serial != device_) continue;
    for (const auto& [key, c] : d.cells) {
      auto& sum = sums[key];
      sum[0] += c.tracked;
      sum[1] += c.hidden;
      if (colour_ != Colour::OneStation) for (const float lit : c.lit) sum[2] += lit;
      else if (base >= 0 && std::size_t(base) < c.lit.size()) sum[2] += c.lit[std::size_t(base)];
    }
  }
  for (const auto& [key, sum] : sums) {
    const float time = sum[0] + sum[1];
    if (time < 0.2f) continue;
    const float sure = std::min(1.f, time / 2.f);  // a cell only passed through is drawn faintly
    ImU32 colour = 0;
    if (colour_ == Colour::Hidden) {
      colour = Ramp(std::min(1.f, sum[1] / time / 0.10f), 40 + 100 * sure);
    } else if (sum[0] < 0.2f) {
      continue;
    } else if (colour_ == Colour::Stations) {
      colour = Ramp(std::clamp((3 - sum[2] / sum[0]) / 2, 0.f, 1.f), 40 + 100 * sure);
    } else {
      colour = IM_COL32(90, 150, 255, int(15 + 170 * std::min(1.f, sum[2] / sum[0]) * sure));
    }
    tiles_.push_back({TrackSession::CellX(key), TrackSession::CellZ(key), colour});
  }
}

void Tracking::Draw(ImDrawList* draw, const MapView& view, const PlanFrame& frame, const State& s, bool hovered) {
  if (!show_ || !frame.valid) return;
  const TrackSession& session = Shown();
  const RoomPlan& plan = ThePlan();
  if (session.anchorA != plan.AnchorA() || session.anchorB != plan.AnchorB()) return;
  const double now = ImGui::GetTime();
  if (tilesAt_ < 0 || now - tilesAt_ > 0.5) {
    tilesAt_ = now;
    Retile(session);
  }
  const double size = TrackSession::kCell;
  static const double kx[4] = {0, 1, 1, 0}, kz[4] = {0, 0, 1, 1};
  for (const auto& tile : tiles_) {
    ImVec2 corner[4];
    bool all = true;
    for (int k = 0; k < 4 && all; ++k) {
      Vec3 world = frame.FromAnchor({(tile.ix + kx[k]) * size, 0, (tile.iz + kz[k]) * size});
      world[1] = frame.floorY;
      all = view.Project(world, &corner[k]);
    }
    if (all) draw->AddConvexPolyFilled(corner, 4, tile.colour);
  }
  if (!losses_) return;

  // The losses, the newest first; the one under the mouse is told about.
  const ImVec2 mouse = ImGui::GetIO().MousePos;
  const Loss* pointed = nullptr;
  const std::string* pointedSerial = nullptr;
  ImVec2 pointedAt;
  float best = 12.f * 12.f;
  int marks = 0;
  for (const auto& [serial, d] : session.devices) {
    if (!device_.empty() && serial != device_) continue;
    for (std::size_t i = d.losses.size(); i-- > 0 && marks < kMaxMarks;) {
      const Loss& loss = d.losses[i];
      if (loss.seconds < longerThan_) continue;
      const Vec3 world = frame.FromAnchor(loss.p);
      ImVec2 at;
      if (!view.Project(world, &at)) continue;
      ++marks;
      // How it was turned: its own axes (red x, green y, blue z), as the map draws a device's.
      const auto q = TurnedAboutUp(frame.yaw, loss.q);
      static const ImU32 kAxis[3] = {IM_COL32(230, 80, 80, 200), IM_COL32(80, 220, 100, 200), IM_COL32(90, 140, 255, 200)};
      for (std::size_t k = 0; k < 3; ++k) {
        Vec3 axis{};
        axis[k] = 0.08;
        const Vec3 tip = Turn(q, axis);
        ImVec2 to;
        if (view.Project({world[0] + tip[0], world[1] + tip[1], world[2] + tip[2]}, &to)) draw->AddLine(at, to, kAxis[k], 1.5f);
      }
      ImVec2 floor;
      if (view.Project({world[0], frame.floorY, world[2]}, &floor)) draw->AddLine(at, floor, IM_COL32(120, 90, 90, 120));
      draw->AddCircleFilled(at, 3.f + float(std::min(5.0, loss.seconds)), U32(loss.lost ? kBad : kWarn));
      const float dx = at.x - mouse.x, dy = at.y - mouse.y;
      if (pointNewest_ ? !pointed : hovered && dx * dx + dy * dy < best) {
        best = dx * dx + dy * dy;
        pointed = &loss;
        pointedSerial = &serial;
        pointedAt = at;
      }
    }
  }
  if (!pointed) return;
  draw->AddCircle(pointedAt, 11.f, IM_COL32(255, 255, 255, 230), 0, 2.f);
  Device there;  // the device as it was, for what of the room plan stood between it and a base station
  there.serial = *pointedSerial;
  there.p = frame.FromAnchor(pointed->p);
  const auto placed = [&](const std::string& serial) -> const Base* {
    for (const auto& b : s.bases)
      if (b.serial == serial && b.placed) return &b;
    return nullptr;
  };
  if (pointNewest_) ImGui::SetNextWindowPos({pointedAt.x + 18, pointedAt.y + 18});  // a test has no mouse on it
  ImGui::BeginTooltip();
  ImGui::TextUnformatted(Label(*pointedSerial).c_str());
  ImGui::TextColored(pointed->lost ? kBad : kWarn, "%s for %s", pointed->lost ? "Lost" : "Briefly hidden", Duration(pointed->seconds).c_str());
  ImGui::TextDisabled("%s, %.2f m above the floor", Stamp(pointed->start, "%H:%M:%S").c_str(), there.p[1] - frame.floorY);
  ImGui::Separator();
  ImGui::TextDisabled("A second before:");
  std::vector<std::string> had;
  for (const auto& [index, sensors] : pointed->light) {
    if (index < 0 || std::size_t(index) >= session.bases.size()) continue;
    const std::string& serial = session.bases[std::size_t(index)];
    had.push_back(serial);
    ImGui::TextColored(sensors >= 3 ? kGood : kWarn, "%s%s", Label(serial).c_str(), index == pointed->primary ? " (main)" : "");
    ImGui::SameLine();
    ImGui::TextDisabled("%.1f sensors", sensors);
    if (const Base* base = placed(serial)) {
      ImVec2 to;
      if (view.Project(base->p, &to)) draw->AddLine(pointedAt, to, U32(sensors >= 3 ? kGood : kWarn), 1.5f);
    }
  }
  if (pointed->light.empty()) ImGui::TextDisabled("no light from any base station");
  // The base stations that gave it nothing there, and what of the room plan stands in their way.
  for (const auto& base : s.bases) {
    if (!base.placed || std::find(had.begin(), had.end(), base.serial) != had.end()) continue;
    const std::string behind = plan.Blocking(frame, {}, base.p, there);
    if (behind.empty()) ImGui::TextDisabled("%s: nothing", Label(base.serial).c_str());
    else ImGui::TextDisabled("%s: nothing, behind %s", Label(base.serial).c_str(), behind.c_str());
  }
  ImGui::EndTooltip();
}

}  // namespace openhouse::viewer
