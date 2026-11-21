// openhouse-overlay's window: one UI for both the SteamVR dashboard overlay and the desktop
// window. It talks to the running driver over its telemetry (lh/telemetry.hpp): the state
// and log it streams, and commands for settings and actions.
#pragma once
#include <cstdint>
#include <map>
#include <string>

#include "log_view.hpp"
#include "telemetry_client.hpp"
#include "views.hpp"
#include "update_check.hpp"

namespace openhouse::overlay {

class Ui {
 public:
  explicit Ui(int port);
  // k: the pixel font at 13 * k px (sharp only at whole multiples), sizes to match.
  // 518: any k, and again whenever the desktop window's size changes (ui_scale.hpp).
  static void SetUpImGui(float k);
  void SetLogo(uint64_t texture) { logo_ = texture; }  // an ImTextureID (GL texture)
  void SetInVR(bool inVR) { inVR_ = inVR; }

  void Poll(double now);                // telemetry, replies
  void Draw(float width, float height);  // one frame, inside ImGui::NewFrame/Render
  bool QuitRequested() const { return quit_; }
  void SaveSettings();
  // 518: the desktop window beside the dashboard overlay (tray.hpp): whether SteamVR's start
  // opens it, a click on "Open desktop window" since the last call, and the tray icon's tip.
  bool OpenWindowWithSteamVR() const { return openWindowWithSteamVR_; }
  bool TakeOpenWindowRequest() { const bool asked = openWindow_; openWindow_ = false; return asked; }
  std::string Summary() const;
  // 518: the driver's state, for the dashboard overlay's loop (vr_view.hpp).
  bool Connected() const { return client_.Connected() && client_.HaveState(); }
  const viewer::State& Current() const { return client_.Current(); }

 private:
  enum class Page { Overview, Devices, Bases, Dongles, Map, Settings, Debug, About };
  void Sidebar(float height);
  void Overview();
  void Devices();
  void Bases();
  void Dongles();
  void Map();
  void SettingsPage();
  void Debug();
  void About();
  void StatusBar();
  void FloorCalibration();  // the Room map page's "put your controllers down" countdown
  void RoomActions();      // Record / Reset room, in the sidebar

  // A command to the driver; `what` is what the status bar says about it.
  void Send(const std::string& json, const std::string& what);
  void Toast(const std::string& text, bool error = false);

  viewer::TelemetryClient client_;
  viewer::LogView logs_;
  viewer::Detail detail_ = viewer::Detail::Basic;
  UpdateCheck update_;
  Page page_ = Page::Overview;
  std::string selectedDevice_, selectedBase_;
  uint64_t reportCount_ = UINT64_MAX;  // the driver's report count last seen (MAX: none yet)
  std::string reportPath_, reportError_;
  bool showReport_ = false;
  void ReportPopup();
  void CopyServerLog();  // vrserver.txt to the clipboard
  std::string logCopyResult_;
  bool showLogCopy_ = false;
  double floorAt_ = 0;  // when the floor calibration happens (0: none under way)
  std::map<uint64_t, std::string> pending_;  // command id -> what it does
  std::string toast_;
  bool toastError_ = false;
  double toastUntil_ = 0, now_ = 0;
  uint64_t logo_ = 0;
  bool inVR_ = false, quit_ = false;

  // 518: names (names.hpp), the settings file shared with the other window, old drivers.
  void LoadSettings(bool first);
  void FollowSettingsFile();  // the names the other window saved
  void NameField(const std::string& serial, const char* hint);
  bool CommandsSupported() const;  // false for a driver that only streams (1.0.3 and older)
  void NoCommandsNote() const;
  bool openWindowWithSteamVR_ = true, openWindow_ = false;
  std::string nameFor_;  // the serial the name field edits
  char nameBuffer_[64] = "";
  double nextSettingsCheck_ = 0;
  long long settingsStamp_ = 0;  // the settings file's write time when last read or written

  // 518: the room plan (room_plan.hpp): its panel beside the map, the body part a device is on.
  void PlanPanel();
  void BodyPartField(const viewer::Device& d);
  bool planOpen_ = false;
  std::string moveTo_;        // the device "Put it under" names
  int blockNameFor_ = -2;     // the block the name field edits
  char blockName_[48] = "";
};

}  // namespace openhouse::overlay
