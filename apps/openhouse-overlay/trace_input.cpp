// 518: see trace_input.hpp.
#include "trace_input.hpp"

#include <filesystem>
#include <fstream>
#include <sstream>

#include "openvr_runtime.hpp"

#ifdef _WIN32
#include <windows.h>
#endif

namespace openhouse::overlay {
namespace {
namespace fs = std::filesystem;

constexpr const char* kActions = R"json({
  "default_bindings": [
    { "controller_type": "knuckles", "binding_url": "trace_bindings_knuckles.json" },
    { "controller_type": "vive_controller", "binding_url": "trace_bindings_vive_controller.json" },
    { "controller_type": "oculus_touch", "binding_url": "trace_bindings_oculus_touch.json" },
    { "controller_type": "generic", "binding_url": "trace_bindings_generic.json" }
  ],
  "actions": [
    { "name": "/actions/trace/in/pen_left", "type": "boolean", "requirement": "optional" },
    { "name": "/actions/trace/in/pen_right", "type": "boolean", "requirement": "optional" },
    { "name": "/actions/trace/out/buzz_left", "type": "vibration", "requirement": "optional" },
    { "name": "/actions/trace/out/buzz_right", "type": "vibration", "requirement": "optional" }
  ],
  "action_sets": [
    { "name": "/actions/trace", "usage": "leftright" }
  ],
  "localization": [
    {
      "language_tag": "en_US",
      "/actions/trace": "openhouse: trace an outline",
      "/actions/trace/in/pen_left": "Pen down (left hand)",
      "/actions/trace/in/pen_right": "Pen down (right hand)",
      "/actions/trace/out/buzz_left": "Pen feedback (left hand)",
      "/actions/trace/out/buzz_right": "Pen feedback (right hand)"
    }
  ]
}
)json";

// One binding file per controller type: the trigger of each hand is that hand's pen.
std::string Bindings(const std::string& controller) {
  return R"json({
  "action_manifest_version": 0,
  "alias_info": {},
  "bindings": {
    "/actions/trace": {
      "haptics": [
        { "output": "/actions/trace/out/buzz_left", "path": "/user/hand/left/output/haptic" },
        { "output": "/actions/trace/out/buzz_right", "path": "/user/hand/right/output/haptic" }
      ],
      "sources": [
        { "inputs": { "click": { "output": "/actions/trace/in/pen_left" } }, "mode": "button", "path": "/user/hand/left/input/trigger" },
        { "inputs": { "click": { "output": "/actions/trace/in/pen_right" } }, "mode": "button", "path": "/user/hand/right/input/trigger" }
      ]
    }
  },
  "controller_type": ")json" + controller + R"json(",
  "description": "openhouse: hold the trigger to trace an outline for the room plan",
  "name": "openhouse trace mode, )json" + controller + R"json("
}
)json";
}

fs::path ProgramFolder() {
#ifdef _WIN32
  wchar_t path[MAX_PATH] = L"";
  const DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
  return n ? fs::path(path).parent_path() : fs::path();
#else
  std::error_code ec;
  const fs::path program = fs::read_symlink("/proc/self/exe", ec);
  return ec ? fs::path() : program.parent_path();
#endif
}

// Written only when it isn't there as it should be: SteamVR re-reads a manifest that changed.
bool Put(const fs::path& file, const std::string& text) {
  {
    std::ifstream in(file, std::ios::binary);
    std::ostringstream have;
    have << in.rdbuf();
    if (in && have.str() == text) return true;
  }
  std::ofstream out(file, std::ios::binary | std::ios::trunc);
  out << text;
  return bool(out);
}
}  // namespace

bool TraceInput::Start() {
  ready_ = false;
  vr::IVRInput* input = vr::VRInput();
  if (!input) { error_ = "SteamVR's input isn't there"; return false; }
  const fs::path folder = ProgramFolder() / "input";
  std::error_code ec;
  fs::create_directories(folder, ec);
  bool written = Put(folder / "trace_actions.json", kActions);
  for (const char* controller : {"knuckles", "vive_controller", "oculus_touch", "generic"})
    written = Put(folder / (std::string("trace_bindings_") + controller + ".json"), Bindings(controller)) && written;
  if (!written) { error_ = "can't write the action manifest beside the program"; return false; }
  const auto manifest = (folder / "trace_actions.json").u8string();
  if (const auto e = input->SetActionManifestPath(std::string(manifest.begin(), manifest.end()).c_str()); e != vr::VRInputError_None) {
    error_ = "SteamVR didn't take the action manifest (error " + std::to_string(int(e)) + ")";
    return false;
  }
  bool ok = input->GetActionSetHandle("/actions/trace", &set_) == vr::VRInputError_None;
  ok = ok && input->GetActionHandle("/actions/trace/in/pen_left", &penLeft_) == vr::VRInputError_None;
  ok = ok && input->GetActionHandle("/actions/trace/in/pen_right", &penRight_) == vr::VRInputError_None;
  input->GetActionHandle("/actions/trace/out/buzz_left", &buzzLeft_);
  input->GetActionHandle("/actions/trace/out/buzz_right", &buzzRight_);
  if (!ok) { error_ = "SteamVR gave no handles for the pen"; return false; }
  ready_ = true;
  return true;
}

void TraceInput::Update(double now) {
  left_ = right_ = false;
  vr::IVRInput* input = ready_ ? vr::VRInput() : nullptr;
  if (!input) return;
  vr::VRActiveActionSet_t active{};
  active.ulActionSet = set_;
  active.ulRestrictedToDevice = vr::k_ulInvalidInputValueHandle;
  active.nPriority = 0;  // beside the game's own bindings, not over them
  if (input->UpdateActionState(&active, sizeof active, 1) != vr::VRInputError_None) return;
  vr::InputDigitalActionData_t pen{};
  if (input->GetDigitalActionData(penLeft_, &pen, sizeof pen, vr::k_ulInvalidInputValueHandle) == vr::VRInputError_None) left_ = pen.bActive && pen.bState;
  if (input->GetDigitalActionData(penRight_, &pen, sizeof pen, vr::k_ulInvalidInputValueHandle) == vr::VRInputError_None) right_ = pen.bActive && pen.bState;
  if (owed_ > 0 && now >= nextBuzz_) {
    Pulse(owedHand_);
    --owed_;
    nextBuzz_ = now + 0.18;
  }
}

void TraceInput::Buzz(const std::string& hand, int times, double now) {
  if (!ready_ || times <= 0) return;
  Pulse(hand);
  owedHand_ = hand;
  owed_ = times - 1;
  nextBuzz_ = now + 0.18;
}

void DesktopPen::Tick(bool wanted, double now) {
  if (!wanted) { Leave(); return; }
  if (!joined_) {
    if (now < failedUntil_) return;
    vr::EVRInitError error = vr::VRInitError_None;
    vr::VR_Init(&error, vr::VRApplication_Background);
    if (error != vr::VRInitError_None) { failedUntil_ = now + 5; return; }
    joined_ = true;
    if (!input_.Start()) { Leave(); failedUntil_ = now + 5; return; }
  }
  vr::VREvent_t event;
  while (vr::VRSystem() && vr::VRSystem()->PollNextEvent(&event, sizeof event)) {
    if (event.eventType != vr::VREvent_Quit) continue;
    vr::VRSystem()->AcknowledgeQuit_Exiting();  // SteamVR is closing: it need not wait for this window
    Leave();
    failedUntil_ = now + 5;
    return;
  }
  input_.Update(now);
}

void DesktopPen::Leave() {
  if (joined_) vr::VR_Shutdown();
  joined_ = false;
}

void TraceInput::Pulse(const std::string& hand) {
  const uint64_t action = hand == "left_hand" ? buzzLeft_ : hand == "right_hand" ? buzzRight_ : 0;
  vr::IVRInput* input = ready_ ? vr::VRInput() : nullptr;
  if (input && action) input->TriggerHapticVibrationAction(action, 0, 0.07f, 150, 0.8f, vr::k_ulInvalidInputValueHandle);
}

}  // namespace openhouse::overlay
