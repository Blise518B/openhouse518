// 518: see map_list.hpp.
#include "map_list.hpp"

#include <cstdio>

#include "names.hpp"
#include "room_plan.hpp"

namespace openhouse::viewer {
namespace {
const ImVec4 kGood{0.36f, 0.80f, 0.45f, 1}, kWarn{1.00f, 0.78f, 0.30f, 1}, kBad{1.00f, 0.42f, 0.40f, 1}, kOff{0.55f, 0.58f, 0.62f, 1};

std::string Short(const std::string& serial) {
  const auto dash = serial.find('-');
  return dash == std::string::npos ? serial : serial.substr(dash + 1);
}

std::string NameOf(const Device& d) {
  if (const std::string& own = TheNames().Of(d.serial); !own.empty()) return own;
  std::string kind = d.role == "hmd" ? "Headset" : d.role == "controller" ? "Controller" : "Tracker";
  if (d.hand == "left_hand") kind += " (left)";
  else if (d.hand == "right_hand") kind += " (right)";
  return kind + " " + Short(d.serial);
}

std::string NameOf(const Base& b) {
  if (const std::string& own = TheNames().Of(b.serial); !own.empty()) return own;
  return b.channel.empty() ? Short(b.serial) : "Channel " + b.channel;
}

ImVec4 ColorOf(const Device& d) {
  if (!d.connected || !d.enabled) return kOff;
  if (d.state == "tracking") return kGood;
  if (d.state == "coasting" || d.state == "acquiring") return kWarn;
  return kBad;
}

const char* StateOf(const Device& d) {
  if (!d.connected) return "Off";
  if (!d.enabled) return "Disabled";
  if (d.state == "tracking") return "Tracking";
  if (d.state == "coasting") return "Hidden for a moment";
  if (d.state == "lost") return "Lost";
  if (d.state == "acquiring") return "Finding its place";
  return "No light";
}

void Dot(const ImVec4& color) {
  const float radius = ImGui::GetFontSize() * 0.3f;
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float h = ImGui::GetTextLineHeight();
  ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(p.x + radius, p.y + h / 2), radius, ImGui::ColorConvertFloat4ToU32(color));
  ImGui::Dummy(ImVec2(radius * 2 + 4, h));
  ImGui::SameLine();
}
}  // namespace

MapFocus& TheMapFocus() {
  static MapFocus focus;
  return focus;
}

std::vector<MapFocusRow>& MapFocus::Rows(const std::string& serial, std::size_t count) {
  if (shown_ != serial) shown_ = serial;
  rows_.resize(count);  // the rows' strings keep their memory from frame to frame
  return rows_;
}

bool MapFocus::Panel(const State& s, float height) {
  hovered.clear();
  if (!open) return false;
  bool changed = false;
  ImGui::BeginChild("map-list", ImVec2(ImGui::GetFontSize() * 14, height), ImGuiChildFlags_Borders);
  const auto entry = [&](const std::string& serial, const char* label, const ImVec4& color, float lines) {
    ImGui::PushID(serial.c_str());
    Dot(color);
    if (ImGui::Selectable(label, pinned == serial, ImGuiSelectableFlags_None, ImVec2(0, ImGui::GetTextLineHeight() * lines)))
      pinned = pinned == serial ? std::string() : serial;
    if (ImGui::IsItemHovered()) hovered = serial;
    ImGui::PopID();
  };
  ImGui::SeparatorText("Devices");
  if (s.devices.empty()) ImGui::TextDisabled("None");
  char label[160];
  for (const auto& d : s.devices) {
    std::snprintf(label, sizeof label, "%s\n%s", NameOf(d).c_str(), StateOf(d));
    entry(d.serial, label, ColorOf(d), 2.2f);
  }
  ImGui::SeparatorText("Base stations");
  bool any = false;
  for (const auto& b : s.bases) {
    if (!b.placed) continue;
    any = true;
    entry(b.serial, NameOf(b).c_str(), !b.seen ? kOff : (b.origin || b.learned) ? kGood : kWarn, 1.f);
  }
  if (!any) ImGui::TextDisabled("None placed");

  // The one in focus, as the map drew it a frame ago.
  const std::string& focus = !hovered.empty() ? hovered : pinned;
  if (!focus.empty()) {
    bool device = false;
    for (const auto& d : s.devices) device = device || d.serial == focus;
    ImGui::SeparatorText(device ? "Tracks from" : "Lights");
    if (shown_ != focus || rows_.empty()) ImGui::TextDisabled("%s", device ? "No base station now" : "No device now");
    else
      for (const auto& row : rows_) {
        ImGui::TextColored(row.color, "%s", row.name.c_str());
        ImGui::Indent();
        if (row.sensors >= 0) ImGui::TextDisabled("%s, %.1f sensors", row.text, row.sensors);
        else ImGui::TextDisabled("%s", row.text);
        if (!row.behind.empty()) ImGui::TextColored(kWarn, "behind %s", row.behind.c_str());
        ImGui::Unindent();
      }
  } else {
    ImGui::Spacing();
    ImGui::PushTextWrapPos(0);
    ImGui::TextDisabled("Click one: its base stations stay drawn on the map.");
    ImGui::PopTextWrapPos();
  }

  ImGui::SeparatorText("Shown");
  changed |= ImGui::Checkbox("Body", &ThePlan().showPlayer);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
    ImGui::SetTooltip("The player as a mannequin, built from the trackers worn.\nWhich tracker is on which body part: Devices page, Worn on");
  ImGui::EndChild();
  ImGui::SameLine();
  return changed;
}

}  // namespace openhouse::viewer
