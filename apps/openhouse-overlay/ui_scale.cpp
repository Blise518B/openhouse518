// 518: see ui_scale.hpp.
#include "ui_scale.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include <imgui.h>
#include <nlohmann/json.hpp>

namespace openhouse::overlay {
namespace {
// To the nearest step the window can draw at.
float Stepped(float scale) {
  return std::clamp(std::round(scale / UiScale::kStep) * UiScale::kStep, UiScale::kLowest, UiScale::kHighest);
}
}  // namespace

UiScale& TheUiScale() {
  static UiScale scale;
  return scale;
}

float UiScale::Wanted(float screen) const {
  if (choice_ > 0) return Stepped(choice_);
  // Automatic: whole steps only, where the pixel font is sharp (150 % becomes 200 %).
  return std::clamp(std::round(screen), kLowest, kHighest);
}

void UiScale::FromJson(const nlohmann::json& settings) {
  const float saved = settings.is_object() ? settings.value("windowScale", 0.f) : 0.f;
  choice_ = saved > 0 ? Stepped(saved) : 0;
  window_ = Place();
  if (!settings.is_object()) return;
  if (const auto place = settings.find("window"); place != settings.end() && place->is_object()) {
    window_.x = place->value("x", 0);
    window_.y = place->value("y", 0);
    window_.w = place->value("w", 0.f);
    window_.h = place->value("h", 0.f);
    window_.known = window_.w >= 320 && window_.h >= 200;  // smaller than that is no window to come back to
  }
}

void UiScale::ToJson(nlohmann::json* settings) const {
  (*settings)["windowScale"] = choice_;
  if (window_.known) (*settings)["window"] = {{"x", window_.x}, {"y", window_.y}, {"w", window_.w}, {"h", window_.h}};
}

bool UiScale::Panel() {
  bool changed = false;
  char shown[32] = "Automatic";
  if (choice_ > 0) std::snprintf(shown, sizeof shown, "%.0f %%", choice_ * 100);
  ImGui::SetNextItemWidth(ImGui::GetFontSize() * 12);
  if (ImGui::BeginCombo("Size", shown)) {
    if (ImGui::Selectable("Automatic", choice_ <= 0)) { changed = choice_ > 0; choice_ = 0; }
    for (float s = kLowest; s <= kHighest + 0.01f; s += kStep) {
      char label[32];
      std::snprintf(label, sizeof label, "%.0f %%", s * 100);
      if (ImGui::Selectable(label, choice_ == s)) { changed = changed || choice_ != s; choice_ = s; }
    }
    ImGui::EndCombo();
  }
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
    ImGui::SetTooltip("How large the desktop window draws. Automatic: as Windows scales the screen.\n"
                      "In the window: Ctrl + larger, Ctrl - smaller, Ctrl 0 automatic. 100, 200 and 300 %% are the sharpest");
  return changed;
}

bool UiScale::Keys(float drawn) {
  const ImGuiIO& io = ImGui::GetIO();
  if (!io.KeyCtrl || io.KeyAlt) return false;
  float to = choice_;
  if (ImGui::IsKeyPressed(ImGuiKey_Equal, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadAdd, false)) to = Stepped(drawn + kStep);
  else if (ImGui::IsKeyPressed(ImGuiKey_Minus, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadSubtract, false)) to = Stepped(drawn - kStep);
  else if (ImGui::IsKeyPressed(ImGuiKey_0, false) || ImGui::IsKeyPressed(ImGuiKey_Keypad0, false)) to = 0;
  if (to == choice_) return false;
  choice_ = to;
  return true;
}

}  // namespace openhouse::overlay
