#include <filesystem>
#include "ui.hpp"

#include "map_list.hpp"   // 518
#include "names.hpp"      // 518
#include "room_plan.hpp"  // 518
#include "trace_ui.hpp"   // 518
#include "track_log_ui.hpp"  // 518
#include "ui_scale.hpp"   // 518
#include "vr_view.hpp"    // 518
#include "openvr_runtime.hpp"

#include <imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>

#include "lh/bug_report.hpp"
#include "lh/version.hpp"

namespace openhouse::overlay {
namespace {
using json = nlohmann::json;
using viewer::Base;
using viewer::Device;
using viewer::State;

// The pixel font at 2x (default), 3x (titles) and 4x (big numbers): sharp only at whole multiples.
ImFont* g_title = nullptr;
ImFont* g_huge = nullptr;

const ImVec4 kGood{0.36f, 0.80f, 0.45f, 1}, kWarn{1.00f, 0.78f, 0.30f, 1}, kBad{1.00f, 0.42f, 0.40f, 1},
    kInfo{0.45f, 0.70f, 1.00f, 1}, kOff{0.55f, 0.58f, 0.62f, 1}, kAccent{1.00f, 0.86f, 0.55f, 1};

std::filesystem::path SettingsPath() {
#ifdef _WIN32
  const char* base = std::getenv("APPDATA");
  return std::filesystem::path(base ? base : ".") / "lh" / "overlay.json";
#else
  if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg) return std::filesystem::path(xdg) / "lh" / "overlay.json";
  const char* home = std::getenv("HOME");
  return std::filesystem::path(home ? home : ".") / ".config" / "lh" / "overlay.json";
#endif
}

std::string Short(const std::string& serial) {
  const auto dash = serial.find('-');
  return dash == std::string::npos ? serial : serial.substr(dash + 1);
}

std::string DeviceName(const Device& d) {
  if (const std::string& own = viewer::TheNames().Of(d.serial); !own.empty()) return own;  // 518
  std::string kind = d.role == "hmd" ? "Headset" : d.role == "controller" ? "Controller" : "Tracker";
  if (d.hand == "left_hand") kind += " (left)";
  else if (d.hand == "right_hand") kind += " (right)";
  return kind;
}

std::string BaseName(const State& s, const std::string& serial) {
  if (const std::string& own = viewer::TheNames().Of(serial); !own.empty()) return own;  // 518
  for (const auto& b : s.bases)
    if (b.serial == serial && !b.channel.empty()) return "Channel " + b.channel + " (" + Short(serial) + ")";
  return Short(serial);
}

// 518: a base station's title in a list: the user's name for it, else its channel.
std::string BaseTitle(const Base& b) {
  if (const std::string& own = viewer::TheNames().Of(b.serial); !own.empty()) return own;
  return b.channel.empty() ? "Channel ?" : "Channel " + b.channel;
}

// 1.0 stations have letter channels (b, c, A) or none; 2.0 ones numbers.
bool IsLh2(const Base& b) { return b.lh2; }

ImVec4 DeviceColor(const Device& d) {
  if (!d.connected || !d.enabled) return kOff;
  if (d.state == "tracking") return kGood;
  if (d.state == "coasting" || d.state == "acquiring") return kWarn;
  return kBad;
}

const char* DeviceStateText(const Device& d) {
  if (!d.connected) return "Off";
  if (!d.enabled) return "Disabled";
  if (d.state == "tracking") return "Tracking";
  if (d.state == "coasting") return "Coasting";
  if (d.state == "lost") return "Lost";
  if (d.state == "acquiring") return "Acquiring";
  return "No light";
}

ImVec4 BaseColor(const Base& b) {
  if (!b.seen) return kOff;
  return b.origin || b.learned ? kGood : kWarn;
}

std::string BaseStatus(const Base& b, double settleSigma) {
  char text[96];
  if (!b.seen && !b.placed) return "Not seen";
  if (b.origin) return "Origin";
  if (b.locked) return "Locked";
  if (!b.placed) return "Not placed";
  if (b.learned) { std::snprintf(text, sizeof text, "Placed (%.1f mm)", b.sigma * 1000); return text; }
  std::snprintf(text, sizeof text, "Learning (%.0f mm, needs %.0f)", b.sigma * 1000, settleSigma * 1000);
  return text;
}

void Dot(const ImVec4& color, float radius = 5) {
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float h = ImGui::GetTextLineHeight();
  ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(p.x + radius, p.y + h / 2), radius, ImGui::ColorConvertFloat4ToU32(color));
  ImGui::Dummy(ImVec2(radius * 2 + 4, h));
  ImGui::SameLine();
}

// A labelled value row in a two-column table.
void Row(const char* label, const char* fmt, ...) IM_FMTARGS(2);
void Row(const char* label, const char* fmt, ...) {
  ImGui::TableNextRow();
  ImGui::TableNextColumn();
  ImGui::TextDisabled("%s", label);
  ImGui::TableNextColumn();
  va_list args;
  va_start(args, fmt);
  ImGui::TextV(fmt, args);
  va_end(args);
}

// A page's title: large, with room under it.
void Title(const char* text) {
  ImGui::PushFont(g_title);
  ImGui::TextUnformatted(text);
  ImGui::PopFont();
  ImGui::Dummy(ImVec2(0, ImGui::GetStyle().ItemSpacing.y));
}

// A short tooltip on the last item, also when it's disabled.
void Tip(const char* text) {
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", text);
}

bool BeginFacts(const char* id) {
  return ImGui::BeginTable(id, 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg);
}

// A summary tile on the overview: a big number and what it counts.

bool Confirm(const char* id, const char* text) {
  bool yes = false;
  if (ImGui::BeginPopupModal(id, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::TextWrapped("%s", text);
    ImGui::Spacing();
    const float w = ImGui::GetFontSize() * 7, h = ImGui::GetFrameHeight() * 1.5f;
    if (ImGui::Button("Yes", ImVec2(w, h))) { yes = true; ImGui::CloseCurrentPopup(); }
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(w, h))) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }
  return yes;
}

json Settings(const State& s) {
  json j = json::parse(s.settingsJson, nullptr, false);
  return j.is_object() ? j : json::object();
}
}  // namespace

// 518: the settings file's write time, to notice what the other window saved.
static long long SettingsStamp() {
  std::error_code ec;
  const auto time = std::filesystem::last_write_time(SettingsPath(), ec);
  return ec ? 0 : static_cast<long long>(time.time_since_epoch().count());
}

// 518: `first`: everything; later only what both windows share (the names, the window switch).
void Ui::LoadSettings(bool first) {
  json j;
  {
    std::ifstream in(SettingsPath());
    j = json::parse(in, nullptr, false);
  }
  settingsStamp_ = SettingsStamp();
  if (!j.is_object()) {
    if (first && viewer::ImportLocalNames(&viewer::TheNames()) + viewer::ImportLocalParts(&viewer::ThePlan()) > 0) SaveSettings();
    return;
  }
  if (first) {
    detail_ = j.value("advanced", false) ? viewer::Detail::Advanced : viewer::Detail::Basic;
    logs_.Filter().debug = j.value("debugLog", false);
  }
  openWindowWithSteamVR_ = j.value("openWindowWithSteamVR", true);
  TheUiScale().FromJson(j);  // 518: the desktop window's size (ui_scale.hpp)
  std::map<std::string, std::string> names;
  if (const auto it = j.find("names"); it != j.end() && it->is_object())
    for (const auto& [serial, name] : it->items())
      if (name.is_string()) names[serial] = name.get<std::string>();
  viewer::TheNames().Replace(std::move(names));
  if (const auto room = j.find("room"); room != j.end()) viewer::ThePlan().FromJson(*room);
  // The first start with this file: what this PC's other tools already know.
  int imported = 0;
  if (first && !j.contains("names")) imported += viewer::ImportLocalNames(&viewer::TheNames());
  if (first && !j.contains("room")) imported += viewer::ImportLocalParts(&viewer::ThePlan());
  if (imported > 0) SaveSettings();
}

void Ui::FollowSettingsFile() {
  if (now_ < nextSettingsCheck_) return;
  nextSettingsCheck_ = now_ + 1.0;
  if (ImGui::GetCurrentContext() && ImGui::IsAnyItemActive()) return;  // not under a field being typed in
  if (SettingsStamp() != settingsStamp_) LoadSettings(false);
}

Ui::Ui(int port) : client_(port) {
  LoadSettings(true);
  update_.Start();
  // OPENHOUSE_OVERLAY_PAGE (testing, with OPENHOUSE_OVERLAY_SNAPSHOT): the page shown first.
  if (const char* page = std::getenv("OPENHOUSE_OVERLAY_PAGE")) {
    const std::string p = page;
    page_ = p == "devices" ? Page::Devices : p == "bases" ? Page::Bases : p == "dongles" ? Page::Dongles : p == "map" ? Page::Map
          : p == "settings" ? Page::Settings : p == "debug" ? Page::Debug : p == "about" ? Page::About : Page::Overview;
    if (p == "plan") {  // 518: the room map with the room plan's panel open, its first block chosen
      page_ = Page::Map;
      planOpen_ = true;
      if (!viewer::ThePlan().blocks.empty()) viewer::ThePlan().selected = 0;
    }
  }
}

void Ui::SaveSettings() {
  // 518: on top of what is there (the other window's keys stay), written beside and renamed
  // so the other window never reads half a file.
  json j;
  {
    std::ifstream in(SettingsPath());
    j = json::parse(in, nullptr, false);
  }
  if (!j.is_object()) j = json::object();
  j["advanced"] = detail_ == viewer::Detail::Advanced;
  j["debugLog"] = logs_.Filter().debug;
  j["openWindowWithSteamVR"] = openWindowWithSteamVR_;
  TheUiScale().ToJson(&j);  // 518
  json names = json::object();
  for (const auto& [serial, name] : viewer::TheNames().All()) names[serial] = name;
  j["names"] = std::move(names);
  j["room"] = viewer::ThePlan().ToJson();
  std::error_code ec;
  std::filesystem::create_directories(SettingsPath().parent_path(), ec);
  std::filesystem::path beside = SettingsPath();
  beside += ".new";
  {
    std::ofstream out(beside);
    out << j.dump(2) << "\n";
  }
  std::filesystem::rename(beside, SettingsPath(), ec);
  if (ec) {  // can't replace it (the other window is reading): write it in place
    std::ofstream(SettingsPath()) << j.dump(2) << "\n";
    std::filesystem::remove(beside, ec);
  }
  settingsStamp_ = SettingsStamp();
}

// 518: the user's own name for a device or base station, typed in place.
void Ui::NameField(const std::string& serial, const char* hint) {
  auto& names = viewer::TheNames();
  const auto fill = [&] { std::snprintf(nameBuffer_, sizeof nameBuffer_, "%s", names.Of(serial).c_str()); };
  if (nameFor_ != serial) { nameFor_ = serial; fill(); }
  ImGui::SetNextItemWidth(ImGui::GetFontSize() * 18);
  ImGui::InputTextWithHint("Name", hint, nameBuffer_, sizeof nameBuffer_);
  const bool active = ImGui::IsItemActive();
  if (ImGui::IsItemDeactivatedAfterEdit()) {
    if (names.Set(serial, nameBuffer_)) SaveSettings();
    fill();
  } else if (!active && names.Of(serial) != nameBuffer_) {
    fill();  // the other window changed it
  }
  Tip("Your own name for it, shown everywhere. Empty: the usual one");
}

// 518: a driver that only streams its state (1.0.3 and older) answers no command.
bool Ui::CommandsSupported() const {
  return client_.Connected() && client_.HaveState() && client_.Current().settingsJson != "{}";
}

void Ui::NoCommandsNote() const {
  if (client_.Connected() && client_.HaveState() && !CommandsSupported())
    ImGui::TextColored(kWarn, "The driver running (v%s) only shows its state: buttons that change it need a newer one.",
                       client_.Version().empty() ? "?" : client_.Version().c_str());
}

std::string Ui::Summary() const {
  if (!client_.Connected()) return "openhouse: not connected to the driver";
  int connected = 0, tracking = 0;
  for (const auto& d : client_.Current().devices) {
    connected += d.connected;
    tracking += d.connected && d.state == "tracking";
  }
  char text[96];
  std::snprintf(text, sizeof text, "openhouse: %d of %d devices tracking", tracking, connected);
  return text;
}

void Ui::SetUpImGui(float k) {  // 518: float, and callable again
  ImGuiIO& io = ImGui::GetIO();
  ImGui::GetStyle() = ImGuiStyle();  // 518: a second call starts from plain sizes, not from the scaled ones
  io.IniFilename = nullptr;
  io.Fonts->Clear();
  // ImGui's own pixel font: sharp only at whole multiples of its 13 px.
  ImFontConfig font;
  font.OversampleH = font.OversampleV = 1;
  font.PixelSnapH = true;
  font.SizePixels = 13.f * k;
  io.Fonts->AddFontDefault(&font);
  font.SizePixels = 13.f * (k + 1);
  g_title = io.Fonts->AddFontDefault(&font);
  font.SizePixels = 13.f * (k + 2);
  g_huge = io.Fonts->AddFontDefault(&font);
  // Plain ImGui, with roomy frames: easy to hit with a laser pointer.
  ImGui::StyleColorsDark();
  ImGuiStyle& style = ImGui::GetStyle();
  style.WindowRounding = 0;
  style.FramePadding = ImVec2(8, 6);
  style.ItemSpacing = ImVec2(10, 8);
  style.WindowPadding = ImVec2(10, 10);
  style.ScaleAllSizes(k);
}

// A wide, tall button: the main actions, easy to hit with a laser pointer.
static bool BigButton(const char* label, float width = 0) {
  return ImGui::Button(label, ImVec2(width, ImGui::GetFrameHeight() * 1.25f));
}

// The same, for what can't be undone (they ask first).
static bool DangerButton(const char* label, float width = 0) { return BigButton(label, width); }

void Ui::Toast(const std::string& text, bool error) {
  toast_ = text;
  toastError_ = error;
  toastUntil_ = now_ + 6;
}

void Ui::Send(const std::string& text, const std::string& what) {
  const uint64_t id = client_.SendCommand(text);
  if (!id) { Toast("Not connected", true); return; }
  pending_[id] = what;
}

void Ui::Poll(double now) {
  now_ = now;
  FollowSettingsFile();  // 518
  client_.Poll(now);
  viewer::TheTrace().Poll(client_.Connected() && client_.HaveState(), client_.Current());  // 518: trace mode's pen
  if (TheVrView().TakeChanged()) SaveSettings();  // 518: a block moved by hand in VR
  viewer::TheTracking().Poll(now, client_.Connected() && client_.HaveState(), client_.Current());  // 518: the tracking record
  viewer::TheTracking().Notes(client_.Logs(), client_.LogsReceived(), client_.HaveState() ? client_.Current().time : 0);  // 518
  for (const auto& r : client_.TakeReplies()) {
    const auto it = pending_.find(r.id);
    const std::string what = it == pending_.end() ? "command" : it->second;
    if (it != pending_.end()) pending_.erase(it);
    if (r.ok) Toast(what + ": done");
    else Toast(what + " failed" + (r.error.empty() ? "" : ": " + r.error), true);
  }
}

void Ui::Draw(float width, float height) {
  ImGui::SetNextWindowPos(ImVec2(0, 0));
  ImGui::SetNextWindowSize(ImVec2(width, height));
  ImGui::Begin("openhouse", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus |
                                         ImGuiWindowFlags_NoScrollbar);
  const float statusHeight = ImGui::GetFrameHeightWithSpacing() + 4;
  const float body = ImGui::GetContentRegionAvail().y - statusHeight;
  Sidebar(body);
  ImGui::SameLine();
  ImGui::BeginChild("page", ImVec2(0, body), ImGuiChildFlags_None);
  switch (page_) {
    case Page::Overview: Overview(); break;
    case Page::Devices: Devices(); break;
    case Page::Bases: Bases(); break;
    case Page::Dongles: Dongles(); break;
    case Page::Map: Map(); break;
    case Page::Settings: SettingsPage(); break;
    case Page::Debug: Debug(); break;
    case Page::About: About(); break;
  }
  ImGui::EndChild();
  StatusBar();
  ReportPopup();
  ImGui::End();
}

void Ui::Sidebar(float height) {
  // Wide enough for the logo and the name beside it.
  ImGui::PushFont(g_title);
  const float name = ImGui::CalcTextSize("openhouse").x;
  ImGui::PopFont();
  const float logoSide = ImGui::GetFontSize() * 2.6f;
  const float w = std::max(ImGui::GetFontSize() * 10, logoSide + name + ImGui::GetStyle().ItemSpacing.x + ImGui::GetStyle().WindowPadding.x * 2 + 4);
  ImGui::BeginChild("sidebar", ImVec2(w, height), ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar);
  if (logo_) {
    ImGui::Image(static_cast<ImTextureID>(logo_), ImVec2(logoSide, logoSide));
    ImGui::SameLine();
  }
  ImGui::BeginGroup();
  ImGui::PushFont(g_title);
  ImGui::TextUnformatted("openhouse");
  ImGui::PopFont();
  ImGui::TextDisabled("v%s", lh::kVersion);
  ImGui::EndGroup();
  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();
  struct Item { Page page; const char* label; };
  static const Item items[] = {{Page::Overview, "Overview"}, {Page::Devices, "Devices"}, {Page::Bases, "Base stations"},
                               {Page::Dongles, "Dongles"}, {Page::Map, "Room map"}, {Page::Settings, "Settings"},
                               {Page::Debug, "Debug"}, {Page::About, "About"}};
  const float rowHeight = ImGui::GetFrameHeight() * 1.15f;
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, 6));
  for (const auto& item : items) {
    const bool selected = page_ == item.page;
    // The page shown: solid blue; the others: plain until pointed at.
    ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(selected ? ImGuiCol_ButtonActive : ImGuiCol_Button));
    ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.5f, 0.5f));
    if (ImGui::Button(item.label, ImVec2(-1, rowHeight))) page_ = item.page;
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
  }
  ImGui::PopStyleVar();
  // Recording and the room reset, then the connection, at the bottom.
  const float line = ImGui::GetTextLineHeightWithSpacing();
  const float actions = ImGui::GetFrameHeight() * 1.25f * 2 + ImGui::GetStyle().ItemSpacing.y * 3;
  ImGui::SetCursorPosY(std::max(ImGui::GetCursorPosY(), ImGui::GetWindowHeight() - line * 2.2f - actions));
  RoomActions();
  ImGui::Separator();
  Dot(client_.Connected() ? kGood : kBad);
  ImGui::TextUnformatted(client_.Connected() ? "Connected" : "Not connected");
  ImGui::EndChild();
}

void Ui::RoomActions() {
  const bool connected = CommandsSupported();  // 518: not a driver that only streams
  const bool recording = connected && Settings(client_.Current()).value("recording", false);
  ImGui::BeginDisabled(!connected);
  if (recording) {
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.75f, 0.16f, 0.14f, 1));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.90f, 0.24f, 0.20f, 1));
  }
  if (BigButton(recording ? "Stop recording" : "Record session", -1))
    Send(json{{"cmd", "record"}, {"on", !recording}}.dump(), recording ? "Stop recording" : "Record session");
  if (recording) ImGui::PopStyleColor(2);
  Tip(recording ? "Stops and saves a bug report with the recording" : "Records the raw tracking data for a bug report");
  if (BigButton("Reset room", -1)) ImGui::OpenPopup("Reset the room?");
  Tip("Forgets where the base stations are and learns them again");
  ImGui::EndDisabled();
  if (Confirm("Reset the room?", "All base stations will be learned again.")) Send(R"({"cmd":"resetRoom"})", "Reset room");
}

void Ui::CopyServerLog() {
  const std::string dir = SteamVRLogDirectory();
  std::string text;
  if (!dir.empty()) {
    std::ifstream in(std::filesystem::u8path(dir + "/vrserver.txt"), std::ios::binary);
    if (in) text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  }
  if (text.empty()) {
    logCopyResult_ = "vrserver.txt not found";
  } else {
    ImGui::SetClipboardText(text.c_str());
    logCopyResult_ = "vrserver.txt contents copied to clipboard!";
  }
  showLogCopy_ = true;
}

void Ui::ReportPopup() {
  if (showLogCopy_) { ImGui::OpenPopup("vrserver logs"); showLogCopy_ = false; }
  if (ImGui::BeginPopupModal("vrserver logs", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::TextUnformatted(logCopyResult_.c_str());
    ImGui::Spacing();
    if (BigButton("Close", ImGui::GetFontSize() * 10)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }
  // A new report from the driver (Stop recording, Save bug report): say where it is.
  if (client_.Connected() && client_.HaveState()) {
    const json r = Settings(client_.Current()).value("report", json::object());
    const uint64_t count = r.value("count", uint64_t(0));
    if (reportCount_ != UINT64_MAX && count > reportCount_) {
      reportPath_ = r.value("path", std::string());
      reportError_ = r.value("error", std::string());
      showReport_ = true;
    }
    reportCount_ = count;
  }
  if (showReport_) { ImGui::OpenPopup("Bug report"); showReport_ = false; }
  if (ImGui::BeginPopupModal("Bug report", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    if (reportPath_.empty()) {
      ImGui::TextColored(kBad, "Couldn't save the bug report");
      if (!reportError_.empty()) ImGui::TextUnformatted(reportError_.c_str());
    } else {
      ImGui::TextUnformatted("Saved to:");
      ImGui::TextColored(kInfo, "%s", reportPath_.c_str());
    }
    ImGui::Spacing();
    const float w = ImGui::GetFontSize() * 10;
    if (!reportPath_.empty()) {
      if (BigButton("Open folder", w)) UpdateCheck::Open(reportPath_.substr(0, reportPath_.find_last_of("/\\")));
      ImGui::SameLine();
    }
    if (BigButton("Close", w)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }
}

void Ui::StatusBar() {
  ImGui::Separator();
  bool any = false;
  if (update_.Done() && update_.Newer()) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(kAccent, "An update for openhouse (%s) is available! You can update from this button", update_.Latest().c_str());
    ImGui::SameLine();
    if (ImGui::Button("Update")) update_.OpenLatestRelease();
    Tip("Opens the release page. Close SteamVR before installing it");
    any = true;
  }
  if (!toast_.empty() && now_ < toastUntil_) {
    if (any) ImGui::SameLine(0, ImGui::GetFontSize() * 2);
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(toastError_ ? kBad : kGood, "%s", toast_.c_str());
    any = true;
  } else if (!pending_.empty()) {
    if (any) ImGui::SameLine(0, ImGui::GetFontSize() * 2);
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("...");
    any = true;
  }
  if (!any) ImGui::TextUnformatted("");
}

// ---- pages ----

void Ui::Overview() {
  Title("Overview");
  if (!client_.Connected()) {
    ImGui::TextColored(kBad, "Not connected to the driver");
    return;
  }
  const State& s = client_.Current();
  const json st = Settings(s);
  int seen = 0, placed = 0;
  for (const auto& b : s.bases) { seen += b.seen; placed += b.seen && (b.origin || b.learned); }

  // One line: room, runtime, driver, recording.
  if (seen == 0) ImGui::TextColored(kWarn, "Room: no base stations");
  else ImGui::TextColored(s.room.settled ? kGood : kWarn, "Room: %s (%d / %d placed)", s.room.settled ? "Ready" : "Learning", placed, seen);
  ImGui::SameLine(0, ImGui::GetFontSize() * 2);
  ImGui::Text("Runtime: %s", st.value("steamvr", false) ? "SteamVR" : st.value("host", std::string("?")).c_str());
  ImGui::SameLine(0, ImGui::GetFontSize() * 2);
  ImGui::Text("Driver: v%s", client_.Version().empty() ? "?" : client_.Version().c_str());
  if (st.value("recording", false)) {
    ImGui::SameLine(0, ImGui::GetFontSize() * 2);
    ImGui::TextColored(kBad, "Recording");
  }

  // Devices: what each one is doing.
  ImGui::SeparatorText("Devices");
  const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp;
  if (s.devices.empty()) ImGui::TextDisabled("No devices");
  else if (ImGui::BeginTable("devices", 6, flags)) {
    std::vector<const Device*> ordered;
    for (const auto& d : s.devices) ordered.push_back(&d);
    std::stable_sort(ordered.begin(), ordered.end(), [](const Device* a, const Device* b) { return (a->role == "hmd") > (b->role == "hmd"); });
    ImGui::TableSetupColumn("Device", 0, 2.2f);
    ImGui::TableSetupColumn("Serial", 0, 1.6f);
    ImGui::TableSetupColumn("State", 0, 1.2f);
    ImGui::TableSetupColumn("Battery", 0, 1.6f);
    ImGui::TableSetupColumn("Bases", 0, 0.8f);
    ImGui::TableSetupColumn("Primary base", 0, 1.8f);
    ImGui::TableHeadersRow();
    for (const Device* dp : ordered) {
      const Device& d = *dp;
      ImGui::PushID(d.serial.c_str());
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      if (ImGui::Selectable(DeviceName(d).c_str(), false, ImGuiSelectableFlags_SpanAllColumns)) {
        selectedDevice_ = d.serial;
        page_ = Page::Devices;
      }
      ImGui::TableNextColumn(); ImGui::TextUnformatted(d.serial.c_str());
      ImGui::TableNextColumn(); ImGui::TextColored(DeviceColor(d), "%s", DeviceStateText(d));
      ImGui::TableNextColumn();
      if (d.battery) {
        char text[24];
        std::snprintf(text, sizeof text, "%d%%%s", *d.battery, d.charging ? " +" : "");
        const ImVec4 c = *d.battery <= 15 ? kBad : *d.battery <= 35 ? kWarn : kGood;
        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, c);
        ImGui::ProgressBar(*d.battery / 100.f, ImVec2(-1, 0), text);
        ImGui::PopStyleColor();
      } else {
        ImGui::TextDisabled("-");
      }
      ImGui::TableNextColumn();
      int lit = 0;
      for (const auto& c : d.coverage) lit += c.frames > 0;
      if (d.connected) ImGui::Text("%d", lit); else ImGui::TextDisabled("-");
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(d.primary.empty() ? "-" : BaseName(s, d.primary).c_str());
      ImGui::PopID();
    }
    ImGui::EndTable();
  }

  // Base stations: placement and who sees them.
  ImGui::SeparatorText("Base stations");
  if (s.bases.empty()) ImGui::TextDisabled("No base stations");
  else if (ImGui::BeginTable("bases", 5, flags)) {
    ImGui::TableSetupColumn("Base station", 0, 1.6f);
    ImGui::TableSetupColumn("Serial", 0, 1.6f);
    ImGui::TableSetupColumn("Status", 0, 2.6f);
    ImGui::TableSetupColumn("Seen by", 0, 0.9f);
    ImGui::TableSetupColumn("Faults", 0, 0.8f);
    ImGui::TableHeadersRow();
    for (const auto& b : s.bases) {
      ImGui::PushID(b.serial.c_str());
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      const std::string name = BaseTitle(b);  // 518
      if (ImGui::Selectable(name.c_str(), false, ImGuiSelectableFlags_SpanAllColumns)) {
        selectedBase_ = b.serial;
        page_ = Page::Bases;
      }
      ImGui::TableNextColumn(); ImGui::TextUnformatted(b.serial.c_str());
      ImGui::TableNextColumn(); ImGui::TextColored(BaseColor(b), "%s", BaseStatus(b, s.room.settleSigma).c_str());
      ImGui::TableNextColumn();
      int by = 0;
      for (const auto& d : s.devices)
        for (const auto& c : d.coverage) by += c.base == b.serial && c.frames > 0;
      ImGui::Text("%d", by);
      ImGui::TableNextColumn();
      if (b.faults) ImGui::TextColored(kBad, "0x%02x", b.faults); else ImGui::TextDisabled("-");
      ImGui::PopID();
    }
    ImGui::EndTable();
  }

  ImGui::Spacing();
  if (BigButton("Copy vrserver logs")) CopyServerLog();
  Tip("Copies SteamVR's vrserver.txt, to paste into a bug report or a message");
}

void Ui::Devices() {
  Title("Devices");
  const State& s = client_.Current();
  if (s.devices.empty()) { ImGui::TextDisabled("No devices"); return; }
  const float listWidth = ImGui::GetFontSize() * 20;
  ImGui::BeginChild("device-list", ImVec2(listWidth, 0), ImGuiChildFlags_Borders);
  for (const auto& d : s.devices) {
    if (selectedDevice_.empty()) selectedDevice_ = d.serial;
    ImGui::PushID(d.serial.c_str());
    Dot(DeviceColor(d));
    char label[96];
    std::snprintf(label, sizeof label, "%s\n%s", DeviceName(d).c_str(), d.serial.c_str());
    if (ImGui::Selectable(label, selectedDevice_ == d.serial, ImGuiSelectableFlags_None, ImVec2(0, ImGui::GetTextLineHeight() * 2.2f)))
      selectedDevice_ = d.serial;
    ImGui::PopID();
  }
  ImGui::EndChild();
  ImGui::SameLine();
  ImGui::BeginChild("device", ImVec2(0, 0), ImGuiChildFlags_Borders);
  const Device* d = nullptr;
  for (const auto& x : s.devices) if (x.serial == selectedDevice_) d = &x;
  if (!d) { ImGui::TextDisabled("No device selected"); ImGui::EndChild(); return; }
  ImGui::PushFont(g_title);
  ImGui::TextUnformatted(DeviceName(*d).c_str());
  ImGui::PopFont();
  ImGui::TextDisabled("%s  %s", d->model.c_str(), d->serial.c_str());
  ImGui::Spacing();
  NameField(d->serial, d->role == "controller" ? "e.g. Left hand" : "e.g. Left foot");  // 518
  BodyPartField(*d);
  ImGui::Spacing();
  if (BeginFacts("facts")) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextDisabled("State");
    ImGui::TableNextColumn();
    ImGui::TextColored(DeviceColor(*d), "%s", DeviceStateText(*d));
    if (d->battery) Row("Battery", "%d%%%s", *d->battery, d->charging ? " (charging)" : "");
    else Row("Battery", "-");
    Row("Primary base", "%s", d->primary.empty() ? "-" : BaseName(s, d->primary).c_str());
    if (d->valid) {
      Row("Position", "%.3f  %.3f  %.3f m", d->p[0], d->p[1], d->p[2]);
      Row("Speed", "%.2f m/s", std::sqrt(d->v[0] * d->v[0] + d->v[1] * d->v[1] + d->v[2] * d->v[2]));
    }
    ImGui::EndTable();
  }
  ImGui::SeparatorText("Light");
  if (d->coverage.empty()) ImGui::TextDisabled("None");
  for (const auto& c : d->coverage) {
    const bool used = std::find(d->bases.begin(), d->bases.end(), c.base) != d->bases.end();
    char text[64];
    std::snprintf(text, sizeof text, "%.1f sensors, %d sweeps", c.sensors, c.frames);
    ImGui::ProgressBar(float(std::min(c.sensors / 12.0, 1.0)), ImVec2(ImGui::GetFontSize() * 18, 0), text);
    ImGui::SameLine();
    ImGui::Text("%s%s", BaseName(s, c.base).c_str(), used ? "" : " (unused)");
  }
  ImGui::SeparatorText("Actions");
  NoCommandsNote();  // 518
  ImGui::BeginDisabled(!CommandsSupported());
  const bool canBuzz = d->role != "hmd" && d->connected;
  ImGui::BeginDisabled(!canBuzz);
  if (BigButton("Vibrate")) Send(json{{"cmd", "identify"}, {"serial", d->serial}}.dump(), "Identify " + d->serial);
  Tip("Buzzes the device so you can tell which one it is");
  ImGui::SameLine();
  if (DangerButton("Power off")) ImGui::OpenPopup("Power off?");
  Tip("Turns the device off");
  ImGui::EndDisabled();
  if (Confirm("Power off?", ("Turn " + d->serial + " off?").c_str()))
    Send(json{{"cmd", "powerOff"}, {"serial", d->serial}}.dump(), "Power off " + d->serial);
  ImGui::SameLine();
  bool enabled = d->enabled;
  const bool changed = ImGui::Checkbox("Enabled", &enabled);
  Tip("Off: the device stays connected but isn't tracked");
  if (changed)
    Send(json{{"cmd", "enable"}, {"serial", d->serial}, {"enabled", enabled}}.dump(), (enabled ? "Enable " : "Disable ") + d->serial);
  ImGui::EndDisabled();  // 518: CommandsSupported
  ImGui::EndChild();
}

void Ui::Bases() {
  Title("Base stations");
  const State& s = client_.Current();
  if (s.bases.empty()) { ImGui::TextDisabled("No base stations"); return; }
  const float listWidth = ImGui::GetFontSize() * 20;
  ImGui::BeginChild("base-list", ImVec2(listWidth, 0), ImGuiChildFlags_Borders);
  for (const auto& b : s.bases) {
    if (selectedBase_.empty()) selectedBase_ = b.serial;
    ImGui::PushID(b.serial.c_str());
    Dot(BaseColor(b));
    char label[96];
    std::snprintf(label, sizeof label, "%s\n%s  %s", BaseTitle(b).c_str(),  // 518
                  b.serial.c_str(), IsLh2(b) ? "2.0" : "1.0");
    if (ImGui::Selectable(label, selectedBase_ == b.serial, ImGuiSelectableFlags_None, ImVec2(0, ImGui::GetTextLineHeight() * 2.2f)))
      selectedBase_ = b.serial;
    ImGui::PopID();
  }
  ImGui::EndChild();
  ImGui::SameLine();
  ImGui::BeginChild("base", ImVec2(0, 0), ImGuiChildFlags_Borders);
  const Base* b = nullptr;
  for (const auto& x : s.bases) if (x.serial == selectedBase_) b = &x;
  if (!b) { ImGui::TextDisabled("No base station selected"); ImGui::EndChild(); return; }
  ImGui::PushFont(g_title);
  ImGui::TextUnformatted(BaseName(s, b->serial).c_str());
  ImGui::PopFont();
  ImGui::TextDisabled("%s, Lighthouse %s", b->serial.c_str(), IsLh2(*b) ? "2.0" : "1.0");
  ImGui::Spacing();
  NameField(b->serial, "e.g. Window high");  // 518
  ImGui::Spacing();
  if (BeginFacts("facts")) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextDisabled("Placement");
    ImGui::TableNextColumn();
    ImGui::TextColored(BaseColor(*b), "%s", BaseStatus(*b, s.room.settleSigma).c_str());
    Row("Channel", "%s", b->channel.empty() ? "?" : b->channel.c_str());  // 518: a named one's title has none
    Row("Seen", "%s", b->seen ? "Yes" : "No");
    Row("Uncertainty", "%.1f mm", b->sigma * 1000);
    Row("Keyframes", "%d", b->observations);
    if (b->placed) Row("Position", "%.3f  %.3f  %.3f m", b->p[0], b->p[1], b->p[2]);
    Row("Mode", "%d", b->mode);
    if (b->faults) Row("Faults", "0x%02x", b->faults);
    else Row("Faults", "None");
    ImGui::EndTable();
  }
  ImGui::SeparatorText("Seen by");
  bool any = false;
  for (const auto& d : s.devices)
    for (const auto& c : d.coverage)
      if (c.base == b->serial && c.frames > 0) {
        any = true;
        Dot(DeviceColor(d), 4);
        ImGui::Text("%s %s: %.1f sensors, %d sweeps", DeviceName(d).c_str(), Short(d.serial).c_str(), c.sensors, c.frames);
      }
  if (!any) ImGui::TextDisabled("None");
  ImGui::EndChild();
}

void Ui::Dongles() {
  Title("Dongles");
  const State& s = client_.Current();
  if (s.receivers.empty()) { ImGui::TextDisabled("No dongles"); return; }
  if (!ImGui::BeginTable("dongles", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp)) return;
  ImGui::TableSetupColumn("Dongle");
  ImGui::TableSetupColumn("Device");
  ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 9);
  ImGui::TableHeadersRow();
  for (const auto& [serial, connected] : s.receivers) {
    ImGui::PushID(serial.c_str());
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(serial.c_str());
    ImGui::TableNextColumn();
    if (connected.empty()) ImGui::TextDisabled("-");
    else {
      std::string name = connected;
      for (const auto& d : s.devices) if (d.serial == connected) name = DeviceName(d) + "  " + connected;
      ImGui::TextUnformatted(name.c_str());
    }
    ImGui::TableNextColumn();
    ImGui::BeginDisabled(!CommandsSupported());  // 518
    if (ImGui::Button("Pair")) Send(json{{"cmd", "pair"}, {"receiver", serial}, {"seconds", 30}}.dump(), "Pairing on " + serial);
    ImGui::EndDisabled();
    Tip("Pairing mode for 30 s. Hold the device's power button until it blinks");
    ImGui::PopID();
  }
  ImGui::EndTable();
}

void Ui::Map() {
  Title("Room map");
  const State& s = client_.Current();
  const json st = Settings(s);
  const float bar = ImGui::GetFrameHeight() * 1.25f + ImGui::GetStyle().ItemSpacing.y;
  // 518: the room plan's panel takes the right of the map while it is open (and while tracing).
  if (viewer::TheTrace().On()) planOpen_ = true;
  const float planWidth = planOpen_ ? ImGui::GetFontSize() * 25 + ImGui::GetStyle().ItemSpacing.x : 0;
  if (viewer::TheMapFocus().Panel(s, -bar)) SaveSettings();  // 518: the devices listed left of the map (map_list.hpp)
  ImGui::BeginChild("map", ImVec2(-planWidth, -bar), ImGuiChildFlags_Borders);
  viewer::DrawMap(s);
  ImGui::EndChild();
  if (planOpen_) {
    ImGui::SameLine();
    ImGui::BeginChild("plan", ImVec2(0, -bar), ImGuiChildFlags_Borders);
    PlanPanel();
    ImGui::EndChild();
  }

  // Room learning: how many of the base stations seen are placed.
  int seen = 0, placed = 0;
  for (const auto& b : s.bases) { seen += b.seen; placed += b.seen && (b.origin || b.learned); }
  const float buttonWidth = ImGui::GetFontSize() * 12;
  const float listButton = ImGui::GetFontSize() * 7;  // 518: the list's switch, then two buttons
  const float progressWidth = ImGui::GetContentRegionAvail().x - 2 * (buttonWidth + ImGui::GetStyle().ItemSpacing.x) - listButton - ImGui::GetStyle().ItemSpacing.x;
  char text[96];
  if (!client_.Connected()) std::snprintf(text, sizeof text, "Not connected");
  else if (seen == 0) std::snprintf(text, sizeof text, "No base stations seen");
  else std::snprintf(text, sizeof text, "%s: %d / %d base stations placed", s.room.settled ? "Ready" : "Learning", placed, seen);
  const ImVec4 color = client_.Connected() && seen && s.room.settled ? kGood : kWarn;
  ImGui::PushStyleColor(ImGuiCol_PlotHistogram, color);
  ImGui::ProgressBar(seen ? float(placed) / float(seen) : 0.f, ImVec2(progressWidth, ImGui::GetFrameHeight() * 1.25f), text);
  ImGui::PopStyleColor();
  ImGui::SameLine();
  if (BigButton(viewer::TheMapFocus().open ? "Hide list" : "Devices", listButton)) viewer::TheMapFocus().open = !viewer::TheMapFocus().open;  // 518
  Tip("The devices and base stations listed beside the map: click one and its links stay drawn");
  ImGui::SameLine();
  if (BigButton(planOpen_ ? "Close room plan" : "Room plan", buttonWidth)) planOpen_ = !planOpen_;  // 518
  Tip("Your room in rough blocks and the player as a mannequin: what stands in a base station's way");
  ImGui::SameLine();

  const bool steamvr = st.value("steamvr", false);
  const bool available = client_.Connected() && st.value("calibration", json::object()).value("available", false);
  ImGui::BeginDisabled(!available || floorAt_ > 0);
  if (BigButton("Calibrate floor", buttonWidth)) {
    floorAt_ = now_ + 7;
    ImGui::OpenPopup("Calibrate floor");
  }
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && !available) {
    if (steamvr) ImGui::SetTooltip("Not available under SteamVR, please use Room Setup or OVR Advanced Settings to adjust the floor level!");
    else if (client_.Connected()) ImGui::SetTooltip("The room isn't ready yet");
  }
  FloorCalibration();
}

void Ui::FloorCalibration() {
  if (floorAt_ <= 0) return;
  if (!ImGui::IsPopupOpen("Calibrate floor")) ImGui::OpenPopup("Calibrate floor");
  if (ImGui::BeginPopupModal("Calibrate floor", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove)) {
    const int left = std::max(0, int(std::ceil(floorAt_ - now_)));
    ImGui::TextUnformatted("Put your controllers down on the floor.");
    ImGui::PushFont(g_huge);
    ImGui::Text("%d", left);
    ImGui::PopFont();
    if (BigButton("Cancel", ImGui::GetFontSize() * 10)) {
      floorAt_ = 0;
      ImGui::CloseCurrentPopup();
    } else if (now_ >= floorAt_) {
      Send(R"({"cmd":"calibrate","action":"floorControllers"})", "Calibrate floor");
      floorAt_ = 0;
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
}

// 518: the body part a device is worn on, for the player in pills on the room map.
void Ui::BodyPartField(const Device& d) {
  auto& plan = viewer::ThePlan();
  const std::string current = plan.PartOf(d);
  const char* shown = "None";
  for (const auto& part : viewer::BodyParts())
    if (current == part.id) shown = part.label;
  ImGui::SetNextItemWidth(ImGui::GetFontSize() * 18);
  if (ImGui::BeginCombo("Worn on", shown)) {
    if (ImGui::Selectable("None", current.empty())) { plan.parts[d.serial] = "none"; SaveSettings(); }
    for (const auto& part : viewer::BodyParts())
      if (ImGui::Selectable(part.label, current == part.id)) { plan.parts[d.serial] = part.id; SaveSettings(); }
    ImGui::EndCombo();
  }
  Tip("The room map draws the player as a mannequin from the devices that have a body part.\n"
      "Until you choose, a tracker's part is read from its name (Hip, Foot L) or from Space Calibrator 518");
}

// 518: the room plan's panel beside the map (room_plan.hpp).
void Ui::PlanPanel() {
  auto& plan = viewer::ThePlan();
  const State& s = client_.Current();
  bool changed = false;
  ImGui::PushFont(g_title);
  ImGui::TextUnformatted("Room plan");
  ImGui::PopFont();
  ImGui::TextWrapped("Rough blocks for what stands in the room. A link drawn with gaps has a block, or the body, in its way.");
  changed |= ImGui::Checkbox("Blocks", &plan.showBlocks);
  ImGui::SameLine();
  changed |= ImGui::Checkbox("Player", &plan.showPlayer);
  Tip("A mannequin built from the devices that have a body part (Devices page, Worn on); trackers count as sitting on its front");

  const std::string hadAnchor = plan.AnchorA();
  if (!client_.Connected() || !plan.ChooseAnchors(s)) {
    ImGui::TextDisabled("Needs two placed base stations.");
    if (changed) SaveSettings();
    return;
  }
  changed |= hadAnchor != plan.AnchorA();
  const viewer::PlanFrame frame = plan.Frame(s);
  const std::string nameA = BaseName(s, plan.AnchorA()), nameB = BaseName(s, plan.AnchorB());
  if (!frame.valid) {
    ImGui::TextColored(kWarn, "The plan hangs on %s and %s:", nameA.c_str(), nameB.c_str());
    ImGui::TextColored(kWarn, "waiting for both to be placed.");
    if (changed) SaveSettings();
    return;
  }

  ImGui::SeparatorText("Floor");
  if (frame.floorKnown) ImGui::Text("%.2f m under %s", frame.origin[1] - frame.floorY, nameA.c_str());
  else ImGui::TextColored(kWarn, "Not set: guessed under the lowest device");
  const Device* lowest = nullptr;
  for (const auto& d : s.devices)
    if (d.valid && d.connected && (!lowest || d.p[1] < lowest->p[1])) lowest = &d;
  ImGui::BeginDisabled(!lowest);
  if (BigButton("Floor = the lowest device", -1)) { plan.SetFloor(s, lowest->p[1]); changed = true; }
  ImGui::EndDisabled();
  Tip("Lay a controller or tracker on the floor, then press");

  viewer::TheTracking().Panel(s);                        // 518: the tracking record (track_log_ui.hpp)
  changed |= viewer::TheTrace().Panel(s, frame, nameB);  // 518: outlines traced by hand (trace_ui.hpp)
  changed |= TheVrView().Panel();                        // 518: the plan inside VR (vr_view.hpp)

  ImGui::SeparatorText("Blocks");
  for (int i = 0; i < int(plan.blocks.size()); ++i) {
    ImGui::PushID(i);
    if (ImGui::Selectable(plan.blocks[size_t(i)].name.c_str(), plan.selected == i)) plan.selected = plan.selected == i ? -1 : i;
    ImGui::PopID();
  }
  const float half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) / 2;
  if (BigButton("Add block", half)) {
    viewer::Block b;
    b.name = "Block " + std::to_string(plan.blocks.size() + 1);
    // In the middle of the base stations: about the middle of the room.
    viewer::Vec3 middle{0, 0, 0};
    int placed = 0;
    for (const auto& base : s.bases)
      if (base.placed) { for (size_t k = 0; k < 3; ++k) middle[k] += base.p[k]; ++placed; }
    if (placed) {
      for (auto& c : middle) c /= placed;
      const viewer::Vec3 at = frame.ToPlan(middle);
      b.x = at[0];
      b.z = at[2];
    }
    plan.blocks.push_back(b);
    plan.selected = int(plan.blocks.size()) - 1;
    changed = true;
  }
  ImGui::SameLine();
  const bool chosen = plan.selected >= 0 && plan.selected < int(plan.blocks.size());
  ImGui::BeginDisabled(!chosen);
  if (BigButton("Remove", half)) {
    plan.blocks.erase(plan.blocks.begin() + plan.selected);
    plan.selected = -1;
    blockNameFor_ = -2;
    changed = true;
  }
  ImGui::EndDisabled();

  if (plan.selected >= 0 && plan.selected < int(plan.blocks.size())) {
    viewer::Block& b = plan.blocks[size_t(plan.selected)];
    ImGui::Spacing();
    if (blockNameFor_ != plan.selected) {
      blockNameFor_ = plan.selected;
      std::snprintf(blockName_, sizeof blockName_, "%s", b.name.c_str());
    }
    const float width = ImGui::GetFontSize() * 11;
    ImGui::SetNextItemWidth(width);
    ImGui::InputTextWithHint("Name", "e.g. Bed", blockName_, sizeof blockName_);
    if (ImGui::IsItemDeactivatedAfterEdit()) {
      b.name = blockName_[0] ? blockName_ : "Block";
      changed = true;
    }
    // Dragged left and right; the map follows while dragging, saved when let go.
    const auto drag = [&](const char* label, double* value, double low, double high, float speed, const char* format, const char* tip) {
      float v = float(*value);
      ImGui::SetNextItemWidth(width);
      if (ImGui::DragFloat(label, &v, speed, float(low), float(high), format, ImGuiSliderFlags_AlwaysClamp)) *value = v;
      if (ImGui::IsItemDeactivatedAfterEdit()) changed = true;
      Tip(tip);
    };
    drag(("Toward " + nameB + "##z").c_str(), &b.z, -20, 20, 0.01f, "%.2f m", "Its middle, along the line between the two base stations the plan hangs on");
    drag("Sideways##x", &b.x, -20, 20, 0.01f, "%.2f m", "Its middle, across that line");
    drag("Above the floor", &b.bottom, 0, 4, 0.01f, "%.2f m", "Its underside: 0 stands on the floor, more hangs (a shelf, a lamp)");
    drag("Width", &b.w, 0.05, 10, 0.01f, "%.2f m", "Drag to change");
    drag("Depth", &b.d, 0.05, 10, 0.01f, "%.2f m", "Drag to change");
    drag("Height", &b.h, 0.05, 4, 0.01f, "%.2f m", "Drag to change");
    drag("Turned", &b.yawDeg, -180, 180, 1.f, "%.0f deg", "About the vertical");

    // Carried there: under a device held where the block stands.
    const Device* target = nullptr;
    for (const auto& d : s.devices)
      if (d.valid && d.connected && (d.serial == moveTo_ || (!target && moveTo_.empty()))) target = &d;
    ImGui::SetNextItemWidth(width);
    if (ImGui::BeginCombo("##device", target ? DeviceName(*target).c_str() : "No device")) {
      for (const auto& d : s.devices)
        if (d.valid && d.connected && ImGui::Selectable((DeviceName(d) + "##" + d.serial).c_str(), target == &d)) moveTo_ = d.serial;
      ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!target);
    if (ImGui::Button("Put it under")) {
      const viewer::Vec3 at = frame.ToPlan(target->p);
      b.x = at[0];
      b.z = at[2];
      changed = true;
    }
    ImGui::EndDisabled();
    Tip("Hold that device over the middle of the furniture, then press");
  }
  if (changed) SaveSettings();
}

void Ui::SettingsPage() {
  Title("Settings");
  if (!client_.Connected() || !client_.HaveState()) { ImGui::TextDisabled("Not connected"); return; }
  if (!CommandsSupported()) {  // 518: its settings aren't sent either
    NoCommandsNote();
    ImGui::TextDisabled("Its settings are on SteamVR's own settings page (openhouse).");
    return;
  }
  const json st = Settings(client_.Current());
  const bool steamvr = st.value("steamvr", false);
  auto set = [&](const char* key, const json& value, const std::string& what) {
    Send(json{{"cmd", "set"}, {"key", key}, {"value", value}}.dump(), what);
  };
  auto toggle = [&](const char* key, const char* label, const char* help = nullptr) {
    bool v = st.value(key, false);
    if (ImGui::Checkbox(label, &v)) set(key, v, label);
    if (help) Tip(help);
  };
  auto slider = [&](const char* key, const char* label, const char* help) {
    static std::map<std::string, float> editing;
    float v = editing.count(key) ? editing[key] : st.value(key, 60.f);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 20);
    if (ImGui::SliderFloat(label, &v, 0, 150, "%.0f ms")) editing[key] = std::round(v / 5) * 5;
    Tip(help);
    if (ImGui::IsItemDeactivatedAfterEdit()) { set(key, editing[key], label); editing.erase(key); }
  };
  ImGui::SeparatorText("Output");
  slider("positionSmoothingMs", "Position smoothing", "Higher is steadier, lower reacts faster");
  slider("rotationSmoothingMs", "Rotation smoothing", "Higher is steadier, lower reacts faster");
  toggle("predictWithAcceleration", "Acceleration prediction", "Uses acceleration to predict motion. Less lag on fast moves");
  // 518: upstream dropped this setting and made hiding permanent (4d771af); openhouse518's driver keeps it
  // (driver-518/keep-lost-devices-in-place.patch), off by default. A driver without it answers "unknown setting".
  toggle("hideLostDevices", "Hide lost devices",
         "Off: a device no base station sees stays where it was last seen. On: it is hidden until one sees it again, as with SteamVR's own driver");
  ImGui::SeparatorText("Mixed basestations (experimental)");
  toggle("mixedLight", "Enabled", "Track with 1.0 and 2.0 base stations at the same time");
  ImGui::BeginDisabled(!st.value("mixedLight", false));
  ImGui::Indent();
  toggle("mixedLightControllers", "Controllers use both kinds", "Controllers use 1.0 and 2.0 light");
  toggle("mixedLightTrackers", "Trackers use both kinds", "Trackers use 1.0 and 2.0 light");
  toggle("mixedLightScout", "Headset times the 2.0 stations", "The headset keeps the 2.0 timing. Fewer blips");
  toggle("mixedLightRotorReference", "Rotor reference", "The headset measures the 2.0 rotor wobble for the other devices");
  toggle("mixedLightPreferLh2", "1.0 as fallback only", "Use 1.0 light only when 2.0 doesn't see a device well");
  ImGui::Unindent();
  ImGui::EndDisabled();
  ImGui::SeparatorText("Room");
  ImGui::BeginDisabled(!steamvr);
  toggle("useSteamVRRooms", "Use SteamVR's rooms", "Uses SteamVR's Room Setup and its rooms. Restart SteamVR after changing it");
  ImGui::EndDisabled();
}

void Ui::Debug() {
  Title("Debug");
  bool advanced = detail_ == viewer::Detail::Advanced;
  if (ImGui::Checkbox("Advanced", &advanced)) detail_ = advanced ? viewer::Detail::Advanced : viewer::Detail::Basic;
  ImGui::SameLine();
  ImGui::Checkbox("Debug logs", &logs_.Filter().debug);
  ImGui::SameLine();
  ImGui::Checkbox("Hide multi", &logs_.Filter().hideMulti);
  ImGui::SameLine();
  ImGui::Checkbox("Hide 2.0", &logs_.Filter().hideLh2);
  const State& s = client_.Current();
  const float top = ImGui::GetContentRegionAvail().y * 0.45f;
  ImGui::BeginChild("tables", ImVec2(0, top), ImGuiChildFlags_Borders);
  if (ImGui::CollapsingHeader("Devices", ImGuiTreeNodeFlags_DefaultOpen)) viewer::DrawDevices(s, detail_);
  if (ImGui::CollapsingHeader("Base stations", ImGuiTreeNodeFlags_DefaultOpen)) viewer::DrawBases(s, detail_);
  if (ImGui::CollapsingHeader("Room")) {
    ImGui::Text("%s, epoch %llu, %s, %llu resets this session", s.room.id.c_str(), s.room.epoch, s.room.settled ? "settled" : "settling",
                s.room.resets);
  }
  if (ImGui::CollapsingHeader("Settings (raw)")) ImGui::TextWrapped("%s", Settings(s).dump(2).c_str());
  ImGui::EndChild();
  ImGui::SeparatorText("Log");
  logs_.Draw(client_);
}

void Ui::About() {
  Title("About");
  ImGui::SeparatorText("openhouse");
  ImGui::Text("Version: v%s", lh::kVersion);
  ImGui::Text("Driver: %s", client_.Connected() ? (client_.Version().empty() ? "?" : ("v" + client_.Version()).c_str()) : "Not connected");
  ImGui::SeparatorText("Updates");
  if (update_.Disabled()) ImGui::TextDisabled("Disabled (OPENHOUSE_NO_UPDATE_CHECK)");
  else if (update_.Busy()) ImGui::TextDisabled("Checking...");
  else if (update_.Done() && update_.Latest().empty()) ImGui::TextColored(kWarn, "Couldn't check");
  else if (update_.Done() && update_.Newer()) ImGui::TextColored(kAccent, "Update available: %s", update_.Latest().c_str());
  else if (update_.Done()) ImGui::TextColored(kGood, "Up to date");
  if (!update_.Disabled()) {
    ImGui::BeginDisabled(update_.Busy());
    if (BigButton("Check")) update_.Start();
    ImGui::EndDisabled();
    ImGui::SameLine();
  }
  if (BigButton("Open GitHub Releases")) UpdateCheck::OpenReleasesPage();
  // 518: the desktop window beside the dashboard overlay.
  ImGui::SeparatorText("Desktop window");
  if (ImGui::Checkbox("Open it when SteamVR starts", &openWindowWithSteamVR_)) SaveSettings();
  Tip("The same pages in a window on the desktop, opened with each SteamVR session and closed with it");
  if (TheUiScale().Panel()) SaveSettings();  // 518: how large that window draws (ui_scale.hpp)
  if (inVR_) {
    if (BigButton("Open desktop window")) openWindow_ = true;
    Tip("Also: a click on the openhouse icon beside the clock");
  }
  if (!inVR_) {
    ImGui::Spacing();
    if (BigButton("Quit")) quit_ = true;
  }
}

}  // namespace openhouse::overlay
