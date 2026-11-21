// 518: this build as an app SteamVR starts with every session, without upstream's installer:
// `openhouse-overlay --register` (and --unregister), run once. It writes openhouse518.vrmanifest
// beside the program and adds it with auto-launch on: through SteamVR itself while that runs,
// else in Steam's own files (appconfig.json, vrappconfig), which SteamVR reads at its start.
// SteamVR's Settings > Startup/Shutdown lists it afterwards and switches it.
#pragma once
#include <string>

namespace openhouse::overlay {

// The app's key in SteamVR, and the dashboard overlay's: not upstream's ("openhouse.overlay"),
// so its installer's overlay and this build never claim the same one.
constexpr const char* kAppKey = "openhouse518.overlay";

// False with *message saying why (SteamVR not running, a refusal); true with what was done.
bool RegisterWithSteamVR(bool registerIt, std::string* message);

}  // namespace openhouse::overlay
