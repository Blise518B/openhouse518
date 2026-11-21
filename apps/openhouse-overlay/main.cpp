// openhouse-overlay: the openhouse management app. It shows the running driver (devices,
// base stations, dongles, the room in 3D, its log) and changes its settings, over the
// driver's local telemetry (lh/telemetry.hpp), so it works under any runtime the driver
// runs in (SteamVR, Monado, WiVRn).
//
//   openhouse-overlay              SteamVR running: a SteamVR dashboard overlay; else a window
//   openhouse-overlay --desktop    always a desktop window
//   openhouse-overlay --overlay    the dashboard overlay, or exit if SteamVR isn't running
//                                  (what SteamVR starts with each session)
//   openhouse-overlay --register   518: has the running SteamVR start it with every session
//   openhouse-overlay --unregister 518: takes that back (steamvr_app.hpp)
//
// The dashboard overlay renders the same ImGui UI into an OpenGL texture of a hidden
// window and hands SteamVR the texture; the laser pointer comes back as mouse events.
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <backends/imgui_impl_glfw.h>
#include <backends/imgui_impl_opengl2.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <vector>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

#include "lh/telemetry.hpp"
#include "logo_rgba.h"
#include "openvr_runtime.hpp"
#include "steamvr_app.hpp"  // 518
#include "trace_input.hpp"  // 518
#include "trace_ui.hpp"     // 518
#include "tray.hpp"         // 518
#include "ui.hpp"
#include "ui_scale.hpp"  // 518
#include "vr_view.hpp"  // 518

#ifdef _WIN32
#include <windows.h>
#endif

namespace {
using namespace openhouse::overlay;

// The overlay's texture, and its size in SteamVR's dashboard.
// SteamVR fits the dashboard overlay to its panel: a smaller texture shows the UI larger.
constexpr int kTextureWidth = 1600, kTextureHeight = 1000;
constexpr float kOverlayWidthMeters = 2.5f;
constexpr const char* kOverlayKey = kAppKey;  // 518: this build's own (steamvr_app.hpp)

int TelemetryPort() {
  const int port = lh::telemetry::PortFromEnvironment();
  return port > 0 ? port : lh::telemetry::kDefaultPort;
}

// OPENHOUSE_OVERLAY_SNAPSHOT=FILE.ppm (testing without a headset or a screen): the frame
// drawn after ~2 s is written to FILE, and the app exits.
bool SnapshotDue(int frame, int w, int h) {
  const char* path = std::getenv("OPENHOUSE_OVERLAY_SNAPSHOT");
  if (!path || frame < 120) return false;
  // 518: OPENHOUSE_OVERLAY_SNAPSHOT_SECONDS: not before then (a trace takes longer than 2 s).
  static const double after = [] { const char* n = std::getenv("OPENHOUSE_OVERLAY_SNAPSHOT_SECONDS"); return n ? std::atof(n) : 0.0; }();
  if (glfwGetTime() < after) return false;
  std::vector<unsigned char> rgb(size_t(w) * h * 3);
  glPixelStorei(GL_PACK_ALIGNMENT, 1);
  glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, rgb.data());
  if (FILE* f = std::fopen(path, "wb")) {
    std::fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int y = h - 1; y >= 0; --y) std::fwrite(rgb.data() + size_t(y) * w * 3, 1, size_t(w) * 3, f);  // GL rows are bottom-up
    std::fclose(f);
  }
  return true;
}

GLuint UploadRgba(const uint8_t* rgba, int w, int h) {
  GLuint texture = 0;
  glGenTextures(1, &texture);
  glBindTexture(GL_TEXTURE_2D, texture);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
  return texture;
}

// ---- the desktop window ----
// 518: the window drawn at another size (ui_scale.hpp): fonts and spacing, and the window itself
// grown or shrunk by as much, kept on the screen.
void Rescale(GLFWwindow* window, float to, float from) {
  Ui::SetUpImGui(to);
  int w = 0, h = 0, x = 0, y = 0;
  glfwGetWindowSize(window, &w, &h);
  glfwGetWindowPos(window, &x, &y);
  w = int(float(w) * to / from);
  h = int(float(h) * to / from);
  if (GLFWmonitor* monitor = glfwGetPrimaryMonitor()) {
    int mx = 0, my = 0, mw = 0, mh = 0;
    glfwGetMonitorWorkarea(monitor, &mx, &my, &mw, &mh);
    if (mw > 200 && mh > 200) {
      w = std::min(w, mw);
      h = std::min(h, mh - 48);  // its title bar stays on the screen
      x = std::clamp(x, mx, std::max(mx, mx + mw - w));
      y = std::clamp(y, my + 32, std::max(my + 32, my + mh - h));
      glfwSetWindowPos(window, x, y);
    }
  }
  glfwSetWindowSize(window, w, h);
}

// 518: the window back where it was and as large as it was (ui_scale.hpp), on the screen.
void RestorePlace(GLFWwindow* window, float scale) {
  const UiScale::Place& place = TheUiScale().Window();
  if (!place.known) return;
  int w = int(place.w * scale), h = int(place.h * scale), x = place.x, y = place.y;
  if (GLFWmonitor* monitor = glfwGetPrimaryMonitor()) {
    int mx = 0, my = 0, mw = 0, mh = 0;
    glfwGetMonitorWorkarea(monitor, &mx, &my, &mw, &mh);
    if (mw > 200 && mh > 200) {
      w = std::min(w, mw);
      h = std::min(h, mh - 48);
      x = std::clamp(x, mx, std::max(mx, mx + mw - w));
      y = std::clamp(y, my + 32, std::max(my + 32, my + mh - h));
    }
  }
  glfwSetWindowPos(window, x, y);
  glfwSetWindowSize(window, w, h);
}

void RememberPlace(GLFWwindow* window, float scale) {
  if (glfwGetWindowAttrib(window, GLFW_ICONIFIED) || glfwGetWindowAttrib(window, GLFW_MAXIMIZED)) return;
  UiScale::Place place;
  int w = 0, h = 0;
  glfwGetWindowPos(window, &place.x, &place.y);
  glfwGetWindowSize(window, &w, &h);
  place.w = float(w) / scale;
  place.h = float(h) / scale;
  place.known = true;
  TheUiScale().SetWindow(place);
}

int RunDesktop() {
  // OPENHOUSE_OVERLAY_SCALE=2 (testing): the window drawn as the VR overlay is, at its size.
  const char* scaleEnv = std::getenv("OPENHOUSE_OVERLAY_SCALE");
  const int scale = scaleEnv && std::atoi(scaleEnv) > 1 ? std::atoi(scaleEnv) : 1;
  GLFWwindow* window = scale > 1 ? glfwCreateWindow(kTextureWidth, kTextureHeight, "openhouse", nullptr, nullptr)
                                 : glfwCreateWindow(1280, 800, "openhouse", nullptr, nullptr);
  if (!window) { std::fprintf(stderr, "openhouse-overlay: can't open a window\n"); return 1; }
  glfwMakeContextCurrent(window);
  glfwSwapInterval(1);
  GLFWimage icon{kLogoSize, kLogoSize, const_cast<unsigned char*>(kLogoRgba)};
  glfwSetWindowIcon(window, 1, &icon);
  ImGui::CreateContext();
  Ui::SetUpImGui(float(scale));
  float drawnScale = float(scale);  // 518: what the window draws at now (ui_scale.hpp)
  ImGui_ImplGlfw_InitForOpenGL(window, true);
  ImGui_ImplOpenGL2_Init();
  Ui ui(TelemetryPort());
  ui.SetLogo(UploadRgba(kLogoRgba, kLogoSize, kLogoSize));
  // 518: OPENHOUSE_OVERLAY_TRAY=1 (testing without SteamVR): the tray icon the overlay has.
  Tray tray;
  if (std::getenv("OPENHOUSE_OVERLAY_TRAY")) {
    tray.Create(kLogoRgba, kLogoSize, "openhouse");
    std::fprintf(stderr, "openhouse-overlay: tray icon %s\n", tray.Shown() ? "shown" : "not shown");
  }
  // 518: the trigger as trace mode's pen here too, and its buzz (trace_input.hpp): around ui.Poll.
  DesktopPen pen;
  auto& trace = openhouse::viewer::TheTrace();
  const auto poll = [&] {
    const double now = glfwGetTime();
    pen.Tick(trace.WantsTrigger(), now);
    trace.SetTriggers(pen.Possible(now), pen.Held("left_hand"), pen.Held("right_hand"));
    ui.Poll(now);
    if (const int buzzes = trace.TakeBuzz()) pen.Buzz(trace.Hand(), buzzes, now);
  };
  double next = glfwGetTime();
  int frame = 0;
  bool placed = false;  // 518: the window is back where it was (ui_scale.hpp)
  while (!glfwWindowShouldClose(window) && !ui.QuitRequested()) {
    if (tray.Poll() == Tray::Action::Quit) break;  // 518
    tray.SetTip(ui.Summary());
    // 60 frames a second at most, 20 unfocused, none minimized (as the viewer).
    if (glfwGetWindowAttrib(window, GLFW_ICONIFIED)) {
      glfwWaitEventsTimeout(trace.On() ? 0.02 : 0.25);  // 518: a trace needs every sample
      poll();
      continue;
    }
    if (!scaleEnv) {  // 518: the size chosen, or the one Windows has for this screen (ui_scale.hpp)
      float sx = 1, sy = 1;
      glfwGetWindowContentScale(window, &sx, &sy);
      if (const float wanted = TheUiScale().Wanted(sx); wanted != drawnScale) {
        Rescale(window, wanted, drawnScale);
        drawnScale = wanted;
      }
      if (!placed) {  // once, at the size it draws at
        placed = true;
        RestorePlace(window, drawnScale);
      }
    }
    const double interval = glfwGetWindowAttrib(window, GLFW_FOCUSED) ? 1.0 / 60 : 1.0 / 20;
    const double wait = next + interval - glfwGetTime();
    if (wait > 0) std::this_thread::sleep_for(std::chrono::duration<double>(wait));
    next = glfwGetTime();
    glfwPollEvents();
    poll();
    ImGui_ImplOpenGL2_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();
    if (!scaleEnv && TheUiScale().Keys(drawnScale)) ui.SaveSettings();  // 518: Ctrl + / Ctrl - / Ctrl 0
    ui.Draw(ImGui::GetIO().DisplaySize.x, ImGui::GetIO().DisplaySize.y);
    ImGui::Render();
    int w, h;
    glfwGetFramebufferSize(window, &w, &h);
    glViewport(0, 0, w, h);
    glClearColor(0.08f, 0.09f, 0.11f, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    ImGui_ImplOpenGL2_RenderDrawData(ImGui::GetDrawData());
    if (SnapshotDue(++frame, w, h)) break;
    glfwSwapBuffers(window);
  }
  if (!scaleEnv && placed) RememberPlace(window, drawnScale);  // 518
  ui.SaveSettings();
  ImGui_ImplOpenGL2_Shutdown();
  ImGui_ImplGlfw_Shutdown();
  ImGui::DestroyContext();
  glfwDestroyWindow(window);
  return 0;
}

// ---- the SteamVR dashboard overlay ----
// Framebuffer objects: OpenGL 3.0 / ARB_framebuffer_object, loaded at run time (the GL 1.1
// headers Windows has don't declare them).
#ifndef GL_FRAMEBUFFER
#define GL_FRAMEBUFFER 0x8D40
#define GL_COLOR_ATTACHMENT0 0x8CE0
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#endif
#ifndef APIENTRY
#define APIENTRY
#endif
struct Fbo {
  void(APIENTRY* genFramebuffers)(GLsizei, GLuint*) = nullptr;
  void(APIENTRY* bindFramebuffer)(GLenum, GLuint) = nullptr;
  void(APIENTRY* framebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint) = nullptr;
  GLenum(APIENTRY* checkFramebufferStatus)(GLenum) = nullptr;
  GLuint framebuffer = 0, texture = 0;

  bool Create(int w, int h) {
    genFramebuffers = reinterpret_cast<decltype(genFramebuffers)>(glfwGetProcAddress("glGenFramebuffers"));
    bindFramebuffer = reinterpret_cast<decltype(bindFramebuffer)>(glfwGetProcAddress("glBindFramebuffer"));
    framebufferTexture2D = reinterpret_cast<decltype(framebufferTexture2D)>(glfwGetProcAddress("glFramebufferTexture2D"));
    checkFramebufferStatus = reinterpret_cast<decltype(checkFramebufferStatus)>(glfwGetProcAddress("glCheckFramebufferStatus"));
    if (!genFramebuffers || !bindFramebuffer || !framebufferTexture2D || !checkFramebufferStatus) return false;
    texture = UploadRgba(nullptr, w, h);
    genFramebuffers(1, &framebuffer);
    bindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    framebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
    const bool ok = checkFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    bindFramebuffer(GL_FRAMEBUFFER, 0);
    return ok;
  }
};

// SteamVR on Linux gives the laser's mouse position from the bottom edge; on Windows from the top.
float MouseY(float y) {
#ifdef _WIN32
  return y;
#else
  return float(kTextureHeight) - y;
#endif
}

int RunOverlay() {
  vr::EVRInitError error = vr::VRInitError_None;
  vr::VR_Init(&error, vr::VRApplication_Overlay);
  if (error != vr::VRInitError_None) {
    std::fprintf(stderr, "openhouse-overlay: SteamVR: %s\n", vr::VR_GetVRInitErrorAsEnglishDescription(error));
    return 1;
  }
  vr::IVROverlay* overlay = vr::VROverlay();
  vr::VROverlayHandle_t main = vr::k_ulOverlayHandleInvalid, thumb = vr::k_ulOverlayHandleInvalid;
  if (!overlay || overlay->CreateDashboardOverlay(kOverlayKey, "openhouse", &main, &thumb) != vr::VROverlayError_None) {
    std::fprintf(stderr, "openhouse-overlay: can't create the dashboard overlay (another one running?)\n");
    vr::VR_Shutdown();
    return 1;
  }
  overlay->SetOverlayWidthInMeters(main, kOverlayWidthMeters);
  overlay->SetOverlayInputMethod(main, vr::VROverlayInputMethod_Mouse);
  overlay->SetOverlayFlag(main, vr::VROverlayFlags_SendVRSmoothScrollEvents, true);
  const vr::HmdVector2_t scale{float(kTextureWidth), float(kTextureHeight)};
  overlay->SetOverlayMouseScale(main, &scale);
  overlay->SetOverlayRaw(thumb, const_cast<uint8_t*>(kLogoRgba), kLogoSize, kLogoSize, 4);

  // A hidden window only for its OpenGL context.
  glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
  GLFWwindow* window = glfwCreateWindow(64, 64, "openhouse overlay", nullptr, nullptr);
  if (!window) { vr::VR_Shutdown(); return 1; }
  glfwMakeContextCurrent(window);
  Fbo fbo;
  if (!fbo.Create(kTextureWidth, kTextureHeight)) {
    std::fprintf(stderr, "openhouse-overlay: no OpenGL framebuffer objects\n");
    vr::VR_Shutdown();
    return 1;
  }
  ImGui::CreateContext();
  Ui::SetUpImGui(2.f);
  ImGuiIO& io = ImGui::GetIO();
  io.DisplaySize = ImVec2(float(kTextureWidth), float(kTextureHeight));
  io.BackendPlatformName = "openhouse-openvr";
  ImGui_ImplOpenGL2_Init();
  Ui ui(TelemetryPort());
  ui.SetInVR(true);
  ui.SetLogo(UploadRgba(kLogoRgba, kLogoSize, kLogoSize));

  // 518: SteamVR runs this without a window: an icon beside the clock says it is there and
  // opens the desktop window, which also opens with the session when that is switched on.
  Tray tray;
  tray.Create(kLogoRgba, kLogoSize, "openhouse");
  unsigned long desktopWindow = ui.OpenWindowWithSteamVR() ? OpenDesktopWindow() : 0;
  // 518: the trigger as trace mode's pen (trace_input.hpp); without it trace mode holds still.
  TraceInput traceInput;
  if (!traceInput.Start()) std::fprintf(stderr, "openhouse-overlay: no trigger for trace mode: %s\n", traceInput.Error().c_str());
  auto& trace = openhouse::viewer::TheTrace();
  VrView& vrView = TheVrView();  // 518: the room plan inside VR (vr_view.hpp)
  vrView.Start();
  // 518: SteamVR's keyboard, up while a text field (a name) has the focus.
  bool keyboard = false;
  const auto tap = [&io](ImGuiKey key) { io.AddKeyEvent(key, true); io.AddKeyEvent(key, false); };

  auto last = std::chrono::steady_clock::now();
  bool running = true;
  while (running) {
    switch (tray.Poll()) {  // 518
      case Tray::Action::OpenWindow: if (const unsigned long started = OpenDesktopWindow()) desktopWindow = started; break;
      case Tray::Action::Quit: running = false; break;
      default: break;
    }
    if (ui.TakeOpenWindowRequest())
      if (const unsigned long started = OpenDesktopWindow()) desktopWindow = started;
    vr::VREvent_t event;
    while (vr::VRSystem() && vr::VRSystem()->PollNextEvent(&event, sizeof event)) {
      if (event.eventType == vr::VREvent_Quit) {
        vr::VRSystem()->AcknowledgeQuit_Exiting();
        running = false;
      } else if (event.eventType == vr::VREvent_KeyboardClosed_Global && keyboard) {  // 518
        keyboard = false;
        tap(ImGuiKey_Enter);  // the field is done: or the keyboard would come straight back
      }
    }
    while (overlay->PollNextOverlayEvent(main, &event, sizeof event)) {
      switch (event.eventType) {
        case vr::VREvent_MouseMove: io.AddMousePosEvent(event.data.mouse.x, MouseY(event.data.mouse.y)); break;
        case vr::VREvent_MouseButtonDown:
        case vr::VREvent_MouseButtonUp: {
          const int button = event.data.mouse.button == vr::VRMouseButton_Right ? 1 : event.data.mouse.button == vr::VRMouseButton_Middle ? 2 : 0;
          io.AddMousePosEvent(event.data.mouse.x, MouseY(event.data.mouse.y));
          io.AddMouseButtonEvent(button, event.eventType == vr::VREvent_MouseButtonDown);
          break;
        }
        case vr::VREvent_ScrollSmooth: io.AddMouseWheelEvent(event.data.scroll.xdelta, event.data.scroll.ydelta); break;
        case vr::VREvent_FocusLeave: io.AddMousePosEvent(-FLT_MAX, -FLT_MAX); break;
        case vr::VREvent_KeyboardCharInput: {  // 518: what SteamVR's keyboard typed
          char typed[9] = {};
          std::memcpy(typed, event.data.keyboard.cNewInput, 8);
          std::string text;
          for (const char* c = typed; *c; ++c) {
            if (*c == '\b') tap(ImGuiKey_Backspace);
            else if (*c == '\n' || *c == '\r') tap(ImGuiKey_Enter);
            else if (*c == '\x1b') tap(ImGuiKey_Escape);
            else text += *c;
          }
          if (!text.empty()) io.AddInputCharactersUTF8(text.c_str());
          break;
        }
        case vr::VREvent_KeyboardDone:  // 518
          if (keyboard) { keyboard = false; tap(ImGuiKey_Enter); }
          break;
        default: break;
      }
    }
    // 518: the keyboard follows the text field's focus (as of the frame drawn last).
    if (io.WantTextInput && !keyboard) {
      keyboard = overlay->ShowKeyboardForOverlay(main, vr::k_EGamepadTextInputModeNormal, vr::k_EGamepadTextInputLineModeSingleLine,
                                                 vr::KeyboardFlag_Minimal, "openhouse", 64, "", 0) == vr::VROverlayError_None;
    } else if (!io.WantTextInput && keyboard) {
      overlay->HideKeyboard();
      keyboard = false;
    }
    const auto now = std::chrono::steady_clock::now();
    const double seconds = std::chrono::duration<double>(now.time_since_epoch()).count();
    if (trace.On() || vrView.WantsTriggers()) traceInput.Update(seconds);  // 518
    trace.SetTriggers(traceInput.Ready(), traceInput.Held("left_hand"), traceInput.Held("right_hand"));
    ui.Poll(seconds);
    if (const int buzzes = trace.TakeBuzz()) traceInput.Buzz(trace.Hand(), buzzes, seconds);  // 518
    vrView.Tick(seconds, ui.Connected(), ui.Current(), traceInput.Ready(), traceInput.Held("left_hand"), traceInput.Held("right_hand"));  // 518
    if (const std::string hand = vrView.TakeBuzz(); !hand.empty()) traceInput.Buzz(hand, 1, seconds);
    tray.SetTip(ui.Summary());  // 518
    // Drawn only while the dashboard shows it; otherwise it keeps reading the driver, slowly.
    if (!overlay->IsOverlayVisible(main)) {
      std::this_thread::sleep_for(std::chrono::milliseconds(trace.On() || vrView.Fast() ? 20 : 100));  // 518: a trace or a grab needs every sample
      last = std::chrono::steady_clock::now();
      continue;
    }
    io.DeltaTime = std::max(1e-4f, std::chrono::duration<float>(now - last).count());
    last = now;
    ImGui_ImplOpenGL2_NewFrame();
    ImGui::NewFrame();
    ui.Draw(float(kTextureWidth), float(kTextureHeight));
    ImGui::Render();
    fbo.bindFramebuffer(GL_FRAMEBUFFER, fbo.framebuffer);
    glViewport(0, 0, kTextureWidth, kTextureHeight);
    glClearColor(0.08f, 0.09f, 0.11f, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    ImGui_ImplOpenGL2_RenderDrawData(ImGui::GetDrawData());
    glFlush();
    fbo.bindFramebuffer(GL_FRAMEBUFFER, 0);
    vr::Texture_t texture{reinterpret_cast<void*>(uintptr_t(fbo.texture)), vr::TextureType_OpenGL, vr::ColorSpace_Auto};
    overlay->SetOverlayTexture(main, &texture);
    std::this_thread::sleep_for(std::chrono::milliseconds(16));  // ~60 frames a second
  }
  vrView.Stop();                      // 518: its panels leave the world
  CloseDesktopWindow(desktopWindow);  // 518: the window this session opened goes with it
  tray.Destroy();
  ui.SaveSettings();
  ImGui_ImplOpenGL2_Shutdown();
  ImGui::DestroyContext();
  glfwDestroyWindow(window);
  vr::VR_Shutdown();
  return 0;
}
}  // namespace

int main(int argc, char** argv) {
  bool desktop = false, overlayOnly = false;
  for (int i = 1; i < argc; ++i) {
    if (!std::strcmp(argv[i], "--desktop")) desktop = true;
    else if (!std::strcmp(argv[i], "--overlay")) overlayOnly = true;
    else if (!std::strcmp(argv[i], "--register") || !std::strcmp(argv[i], "--unregister")) {  // 518
      std::string message;
      const bool ok = RegisterWithSteamVR(!std::strcmp(argv[i], "--register"), &message);
      std::fprintf(ok ? stdout : stderr, "openhouse-overlay: %s\n", message.c_str());
      return ok ? 0 : 1;
    }
  }
  if (!glfwInit()) { std::fprintf(stderr, "openhouse-overlay: no display\n"); return 1; }
  int rc = 0;
  const bool steamvr = !desktop && SteamVRRunning();
  if (steamvr) rc = RunOverlay();
  else if (overlayOnly) rc = 0;  // SteamVR isn't up: nothing to do
  else rc = RunDesktop();
  glfwTerminate();
  return rc;
}
