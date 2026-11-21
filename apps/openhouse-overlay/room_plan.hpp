// 518: the room in rough blocks and the player in pills, on the room map: a visual reference
// for where the base stations stand, what is in their way and why a device gets no light.
//
// The driver's room frame is its own and changes with every room reset (its origin is the base
// station a device saw first), so the plan hangs on two base stations instead: its frame starts
// at anchor A, its z points along the floor to anchor B, up is the room's up. While those two
// stand where they stood, the blocks stay where the furniture is, whatever the driver's frame.
//
// Kept in the overlay's settings file (overlay.json, "room"); the driver knows nothing of it.
#pragma once
#include <array>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "outline.hpp"
#include "telemetry_client.hpp"

namespace openhouse::viewer {

// A piece of the room: a box standing on (or above) the floor.
struct Block {
  std::string name = "Block";
  double x = 0, z = 0;         // its middle, in the plan's frame (m)
  double bottom = 0;           // above the floor
  double w = 1, d = 1, h = 1;  // along its own x and z, and up
  double yawDeg = 0;           // turned about the vertical
};

// A pill of the player: a capsule between two points (the same point twice: a ball), and the
// body parts at its ends. The player is built in body_model.hpp.
struct Pill {
  Vec3 a{}, b{};
  double radius = 0.1;
  std::string partA, partB;
};

// Where the plan sits in the driver's room frame right now.
struct PlanFrame {
  bool valid = false;       // both anchors are placed
  Vec3 origin{};            // anchor A
  double yaw = 0;           // of the plan's z about the vertical
  double floorY = 0;        // the floor in the room frame
  bool floorKnown = false;  // set by the user; else a guess under the lowest device
  Vec3 ToWorld(double x, double z, double aboveFloor) const;
  Vec3 ToPlan(const Vec3& world) const;  // x, height above the floor, z
  // The same with heights from anchor A instead of the floor: what traced outlines are kept in
  // (outline.hpp), so a floor set later moves none of them.
  Vec3 FromAnchor(const Vec3& local) const;
  Vec3 ToAnchor(const Vec3& world) const;
};

struct BodyPart { const char* id; const char* label; };
const std::vector<BodyPart>& BodyParts();

class RoomPlan {
 public:
  std::vector<Block> blocks;
  std::map<std::string, std::string> parts;  // device serial -> body part id ("none": on no part)
  std::vector<Outline> outlines;  // traced by hand (outline.hpp)
  bool showBlocks = true, showPlayer = true, showOutlines = true;
  bool showInVr = false;  // blocks and outlines as panels inside VR too (vr_view.hpp)
  int selected = -1;         // the block being edited (not saved)
  int selectedOutline = -1;  // the outline being edited (not saved)

  PlanFrame Frame(const State& s) const;
  // No anchors yet: two placed base stations far apart. False when fewer than two are placed.
  bool ChooseAnchors(const State& s);
  const std::string& AnchorA() const { return anchorA_; }
  const std::string& AnchorB() const { return anchorB_; }
  void SetFloor(const State& s, double worldY);
  bool HasFloor() const { return floor_.has_value(); }

  // The body part a device is worn on: the user's choice, else a controller's hand, else what its
  // name or Space Calibrator 518 says (body_model.hpp); "" none.
  std::string PartOf(const Device& d) const;
  std::array<Vec3, 8> Corners(const Block& b, const PlanFrame& f) const;  // bottom four, then top four
  std::vector<Pill> Player(const State& s) const;
  // What stands between a base station and a device: a block's name, "the body", or "".
  std::string Blocking(const PlanFrame& f, const std::vector<Pill>& pills, const Vec3& base, const Device& device) const;

  nlohmann::json ToJson() const;
  void FromJson(const nlohmann::json& j);

 private:
  std::string anchorA_, anchorB_;
  std::optional<double> floor_;  // the floor's height relative to anchor A
};

// The one plan every page reads.
RoomPlan& ThePlan();

// Body parts this PC's SpiderPair already knows (%APPDATA%\SpiderPair\state.json, "role"), for
// devices that have none yet. Returns how many it added.
int ImportLocalParts(RoomPlan* plan);

}  // namespace openhouse::viewer
