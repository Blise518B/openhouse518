// 518: how large the desktop window draws. Upstream draws it at the pixel font's own 13 px, which
// on a 4K screen is a few millimetres high. The choice is the user's (About page, "Desktop
// window": Size; Ctrl + and Ctrl - in the window, Ctrl 0 for automatic) and kept in overlay.json
// ("windowScale"); automatic follows the scaling Windows has for the screen the window is on, in
// whole steps, where the pixel font stays sharp. The dashboard overlay in VR is not touched: its
// texture has one size.
//
// The window also comes back where it was and as large as it was ("window": its corner, and its
// width and height at 100 %, so it is the same size on a screen scaled differently).
#pragma once
#include <nlohmann/json_fwd.hpp>

namespace openhouse::overlay {

class UiScale {
 public:
  static constexpr float kLowest = 1.f, kHighest = 3.f, kStep = 0.5f;

  // 0: automatic; else what the user chose, kLowest .. kHighest.
  float Choice() const { return choice_; }
  // What to draw at on a screen Windows scales by `screen` (1 = 100 %).
  float Wanted(float screen) const;

  void FromJson(const nlohmann::json& settings);
  void ToJson(nlohmann::json* settings) const;

  // The About page's row. True: the choice changed (save).
  bool Panel();
  // The desktop window, once per frame: Ctrl + / Ctrl - / Ctrl 0. `drawn`: the scale it draws at
  // now. True: the choice changed (save).
  bool Keys(float drawn);

  // Where the desktop window was when it closed: its corner on the screen, its size at 100 %.
  struct Place {
    bool known = false;
    int x = 0, y = 0;
    float w = 0, h = 0;
  };
  const Place& Window() const { return window_; }
  void SetWindow(const Place& place) { window_ = place; }

 private:
  float choice_ = 0;
  Place window_;
};

UiScale& TheUiScale();

}  // namespace openhouse::overlay
