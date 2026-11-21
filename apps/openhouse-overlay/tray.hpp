// 518: what shows that the overlay runs while SteamVR has it without a window: an icon in the
// notification area (tray), and the desktop window it opens. Windows only; elsewhere every call
// does nothing.
#pragma once
#include <cstdint>
#include <string>

namespace openhouse::overlay {

class Tray {
 public:
  enum class Action { None, OpenWindow, Quit };

  Tray() = default;
  Tray(const Tray&) = delete;
  Tray& operator=(const Tray&) = delete;
  ~Tray() { Destroy(); }

  // The icon from size x size RGBA pixels. False where there is no tray.
  bool Create(const uint8_t* rgba, int size, const std::string& tip);
  bool Shown() const;  // the taskbar took the icon
  void SetTip(const std::string& tip);
  // Handles this thread's window messages. What the user chose since the last call: a click on
  // the icon opens the window, its menu has "Open window" and "Quit".
  Action Poll();
  void Destroy();

 private:
  struct Impl;
  Impl* impl_ = nullptr;
};

// The desktop window (this program with --desktop): brings one that is open to the front,
// else starts it. Returns the new process's id, 0 when none was started.
unsigned long OpenDesktopWindow();
// Asks the desktop window of a process OpenDesktopWindow started to close, as its X does.
void CloseDesktopWindow(unsigned long processId);

}  // namespace openhouse::overlay
