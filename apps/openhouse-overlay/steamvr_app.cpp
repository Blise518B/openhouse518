// 518: see steamvr_app.hpp.
#include "steamvr_app.hpp"

#include <nlohmann/json.hpp>

#include <cstdlib>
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
using nlohmann::ordered_json;

fs::path ProgramPath() {
#ifdef _WIN32
  wchar_t path[MAX_PATH] = L"";
  const DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
  return n ? fs::path(path) : fs::path();
#else
  std::error_code ec;
  return fs::read_symlink("/proc/self/exe", ec);
#endif
}

std::string Utf8(const fs::path& path) {
  const auto text = path.u8string();
  return std::string(text.begin(), text.end());
}

fs::path FromUtf8(const std::string& text) { return fs::path(std::u8string(text.begin(), text.end())); }

// Steam's config folder (appconfig.json, vrappconfig/), from openvrpaths.vrpath.
fs::path SteamConfigDirectory() {
#ifdef _WIN32
  const char* local = std::getenv("LOCALAPPDATA");
  const fs::path file = local ? fs::path(local) / "openvr" / "openvrpaths.vrpath" : fs::path();
#else
  const char* xdg = std::getenv("XDG_CONFIG_HOME");
  const char* home = std::getenv("HOME");
  const fs::path file = xdg && *xdg ? fs::path(xdg) / "openvr" / "openvrpaths.vrpath"
                                    : home ? fs::path(home) / ".config" / "openvr" / "openvrpaths.vrpath" : fs::path();
#endif
  std::ifstream in(file);
  const auto j = nlohmann::json::parse(in, nullptr, false);
  if (!j.is_object() || !j.contains("config") || !j.at("config").is_array()) return {};
  for (const auto& c : j.at("config"))
    if (c.is_string()) return FromUtf8(c.get<std::string>());
  return {};
}

bool WriteManifest(const fs::path& manifest, const fs::path& program) {
  ordered_json app;
  app["app_key"] = kAppKey;
  app["launch_type"] = "binary";
  app["binary_path_windows"] = Utf8(program.filename());  // beside the manifest
  app["binary_path_linux"] = Utf8(program.filename());
  app["arguments"] = "--overlay";
  app["is_dashboard_overlay"] = true;
  app["strings"]["en_us"]["name"] = "openhouse 518";
  app["strings"]["en_us"]["description"] = "openhouse's overlay: devices, base stations and the room, with your own names for them";
  ordered_json file;
  file["source"] = "openhouse518";
  file["applications"] = ordered_json::array({app});
  std::ofstream out(manifest);
  out << file.dump(2) << "\n";
  return bool(out);
}

// SteamVR up: through SteamVR itself.
bool ThroughSteamVR(bool registerIt, const fs::path& manifest, const fs::path& program, std::string* message) {
  vr::EVRInitError error = vr::VRInitError_None;
  vr::VR_Init(&error, vr::VRApplication_Utility);
  if (error != vr::VRInitError_None) {
    *message = std::string("can't reach SteamVR: ") + vr::VR_GetVRInitErrorAsEnglishDescription(error);
    return false;
  }
  vr::IVRApplications* apps = vr::VRApplications();
  if (!apps) { vr::VR_Shutdown(); *message = "SteamVR has no application interface"; return false; }
  const auto name = [&](vr::EVRApplicationError e) { return std::string(apps->GetApplicationsErrorNameFromEnum(e)); };
  bool ok = true;
  if (registerIt) {
    vr::EVRApplicationError e = apps->AddApplicationManifest(Utf8(manifest).c_str(), false);
    if (e != vr::VRApplicationError_None) { ok = false; *message = "SteamVR refused the manifest: " + name(e); }
    if (ok) {
      e = apps->SetApplicationAutoLaunch(kAppKey, true);
      if (e != vr::VRApplicationError_None) { ok = false; *message = "SteamVR refused auto-launch: " + name(e); }
    }
    if (ok) *message = "SteamVR (running) starts " + Utf8(program) + " with every session from now on";
  } else {
    apps->SetApplicationAutoLaunch(kAppKey, false);  // unknown to SteamVR: nothing to switch off
    const vr::EVRApplicationError e = apps->RemoveApplicationManifest(Utf8(manifest).c_str());
    if (e != vr::VRApplicationError_None) { ok = false; *message = "SteamVR couldn't drop the manifest: " + name(e); }
    else *message = "SteamVR (running) no longer starts it";
  }
  vr::VR_Shutdown();
  return ok;
}

// SteamVR closed: Steam's own files, as upstream's installer writes them: the manifest's path in
// <config>/appconfig.json "manifest_paths", and auto-launch in <config>/vrappconfig/<key>.vrappconfig.
// (While SteamVR runs it holds both and writes its own copy back.)
bool ThroughFiles(bool registerIt, const fs::path& manifest, const fs::path& program, std::string* message) {
  const fs::path config = SteamConfigDirectory();
  if (config.empty()) { *message = "Steam's config folder isn't in openvrpaths.vrpath: is SteamVR installed?"; return false; }
  const fs::path appconfig = config / "appconfig.json";
  ordered_json data = ordered_json::object();
  std::error_code ec;
  if (fs::exists(appconfig, ec)) {
    std::ifstream in(appconfig, std::ios::binary);
    data = ordered_json::parse(in, nullptr, false);
    if (!data.is_object()) { *message = Utf8(appconfig) + " isn't what Steam writes: left as it is"; return false; }
    fs::copy_file(appconfig, config / "appconfig.json.bak-openhouse518", fs::copy_options::overwrite_existing, ec);
  }
  ordered_json kept = ordered_json::array();
  const fs::path mine = manifest.lexically_normal();
  if (data.contains("manifest_paths") && data["manifest_paths"].is_array())
    for (const auto& m : data["manifest_paths"])
      if (m.is_string() && FromUtf8(m.get<std::string>()).lexically_normal() != mine) kept.push_back(m);
  if (registerIt) kept.push_back(Utf8(manifest));
  data["manifest_paths"] = kept;
  {
    std::ofstream out(appconfig, std::ios::binary);
    out << data.dump(3) << "\n";
    if (!out) { *message = "can't write " + Utf8(appconfig); return false; }
  }
  const fs::path app = config / "vrappconfig" / (std::string(kAppKey) + ".vrappconfig");
  if (registerIt) {
    fs::create_directories(app.parent_path(), ec);
    // A choice already made in SteamVR's Startup/Shutdown list stays.
    if (!fs::exists(app, ec)) std::ofstream(app) << "{\n   \"autolaunch\" : true,\n   \"last_launch_time\" : \"0\"\n}\n";
    *message = "SteamVR starts " + Utf8(program) + " with every session from its next start (" + Utf8(appconfig) + ")";
  } else {
    *message = "SteamVR no longer starts it (" + Utf8(manifest) + " dropped from " + Utf8(appconfig) + ")";
  }
  return true;
}
}  // namespace

bool RegisterWithSteamVR(bool registerIt, std::string* message) {
  const fs::path program = ProgramPath();
  if (program.empty()) { *message = "can't tell where this program is"; return false; }
  const fs::path manifest = program.parent_path() / "openhouse518.vrmanifest";
  if (registerIt && !WriteManifest(manifest, program)) { *message = "can't write " + Utf8(manifest); return false; }
  return SteamVRRunning() ? ThroughSteamVR(registerIt, manifest, program, message)
                          : ThroughFiles(registerIt, manifest, program, message);
}

}  // namespace openhouse::overlay
