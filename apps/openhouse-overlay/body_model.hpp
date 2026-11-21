// 518: the player as a mannequin on the room map (room_plan.hpp draws and uses its pills): a body
// built from the devices that are worn, so it shows where the body itself stands between a
// tracker and a base station.
//
// A tracker sits ON the body, not in it. Its sensors face away from what it is strapped to: in the
// pose the driver's telemetry gives, that side is the tracker's own -z (measured 2026-11-21 on worn
// Tundra trackers: on top of both feet and on the headset their -z points up; a first version took
// +z, from the sensor normals in the device configs, and drew the body back to front). So the body
// part's middle lies behind its base, and a hip or chest tracker says which way the body faces:
// every tracker is taken to sit at the FRONT of its part (the front of the hip, the top of the
// foot, the front of the knee, the front of the upper arm), which is how they are usually worn.
// What no tracker gives is solved the plain way: a knee or an elbow from two bones of fixed length,
// bent forward (the knee) or down and back (the elbow). A tracker on the thigh or the upper arm
// gives that bone's direction, not the joint's place, so it may sit anywhere along the bone.
//
// The head is the exception: a tracker on a headset sits wherever its mount puts it. Space
// Calibrator 518 learns that place (%APPDATA%\space-calibrator\head_mount.json: the tracker's pose
// in the headset's frame); when that file names the device worn on the head, the eyes are where
// that mount puts them and the head's up is the headset's. Which way the head looks along the floor
// is NOT taken from it (it came out reversed against the live poses, and the reason isn't known):
// the head looks the way the body faces. Without the file the head tracker counts as sitting on the
// front of the head as well.
//
// Pure: no ImGui, no OpenVR (body_model_test.cpp). Sizes are an average adult's, constants at the
// top of body_model.cpp; nothing is measured from the wearer.
#pragma once
#include <array>
#include <optional>
#include <string>
#include <vector>

#include "outline.hpp"
#include "telemetry_client.hpp"

namespace openhouse::viewer {

struct Pill;
class RoomPlan;

// A tracker's pose in the headset's frame (Space Calibrator 518's X = H^-1 * C * T).
struct HeadMount {
  std::string serial;  // the head tracker
  Vec3 p{};
  std::array<double, 4> q{1, 0, 0, 0};  // w x y z
};

// What this PC's other 518 tools know about how the devices are worn: Space Calibrator 518's head
// mount, and the hip and feet its posture IK uses (guard.json, "ik"). Read when asked, at most
// once a minute, so never while the player is hidden.
struct WornHints {
  std::optional<HeadMount> head;
  std::string hip, footLeft, footRight;  // serials; "" unknown
};
const WornHints& LocalWornHints();
void SetWornHintsForTest(const WornHints& hints);  // and no file is read from then on

// The body part a device with no part chosen is most likely worn on: a headset the head, else from
// its own name ("Hip", "Foot L", "left knee"), else from Space Calibrator 518's files. "" when
// nothing says.
std::string GuessPart(const Device& d);
// The same from a name alone ("" when it names no part).
std::string PartFromName(const std::string& name);

// The mannequin's pills, in the driver's room frame. plan: which device is worn where.
std::vector<Pill> BuildBody(const State& s, const RoomPlan& plan);

}  // namespace openhouse::viewer
