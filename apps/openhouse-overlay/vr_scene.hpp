// 518: the room plan inside VR, the part that needs no SteamVR (vr_view.hpp is the part that
// does; vr_scene_test.cpp runs this one without it).
//
// SteamVR lets a program like this put only flat panels into the world, not objects. So a block
// is its faces as see-through panels, and a line (an outline, a trace under way) is a row of
// thin strips turned toward the eye.
//
// Three things live here:
// - Quad and its builders: the panels, in the driver's room frame.
// - RoomToPlay: where the driver's room is in SteamVR's play space (a turn about the vertical
//   and a shift), fitted to devices both report while they are still. The headset is not the
//   driver's (a Quest), and Space Calibrator moves the lighthouse devices into its space, so
//   this cannot be read anywhere: it is measured.
// - BlockGrab: a hand with its trigger held on a block. Near one of its sides: that side
//   follows the hand. Deeper inside: the whole block is carried.
#pragma once
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "outline.hpp"
#include "room_plan.hpp"

namespace openhouse::viewer {

// A colour as a texture's four bytes in memory order: red, green, blue, alpha.
constexpr uint32_t Rgba(unsigned r, unsigned g, unsigned b, unsigned a) { return r | (g << 8) | (b << 16) | (a << 24); }

// One flat panel. It faces x cross y.
struct Quad {
  Vec3 centre{}, x{1, 0, 0}, y{0, 1, 0};  // unit axes along its width and its height
  double w = 0, h = 0;                    // m
  uint32_t fill = 0, edge = 0;            // edge 0: no frame around it
};

// A block's faces, facing outward. One standing on the floor has no underside.
void BlockQuads(const RoomPlan& plan, const Block& block, const PlanFrame& frame, uint32_t fill, uint32_t edge, std::vector<Quad>* out);
// A line in the room frame as strips of that thickness, each turned toward the eye.
void StrokeQuads(const Stroke& line, const Vec3& eye, double thickness, uint32_t color, std::vector<Quad>* out);
// A stroke for showing: at most `segments` pieces, as close to it as that allows.
Stroke Coarse(const Stroke& stroke, std::size_t segments);

// The room frame in SteamVR's play space: turned about the vertical, then shifted.
struct RoomMap {
  double c = 1, s = 0;
  Vec3 shift{};
  Vec3 ToPlay(const Vec3& room) const { return {room[0] * c + room[2] * s + shift[0], room[1] + shift[1], -room[0] * s + room[2] * c + shift[2]}; }
  Vec3 Turn(const Vec3& direction) const { return {direction[0] * c + direction[2] * s, direction[1], -direction[0] * s + direction[2] * c}; }
  Vec3 ToRoom(const Vec3& play) const {
    const double x = play[0] - shift[0], z = play[2] - shift[2];
    return {x * c - z * s, play[1] - shift[1], x * s + z * c};
  }
};

class RoomToPlay {
 public:
  static constexpr std::size_t kKeep = 240;  // pairs: the newest
  static constexpr double kSpread = 0.12;    // m apart along the floor, at least: or the turn can't be told
  static constexpr double kApart = 0.05;     // m: a pair nearer than this to one kept replaces it

  // One still device, where both say it is. The pairs kept are places apart: a device that
  // stays where it is counts once, and walking about the room gathers the room.
  void Add(const Vec3& room, const Vec3& play);
  bool Solve();                                  // least squares over the pairs; false: too few or too close together
  void Clear();
  bool Valid() const { return valid_; }
  const RoomMap& Map() const { return map_; }
  double Residual() const { return residual_; }  // m, root mean square over the pairs
  std::size_t Pairs() const { return pairs_.size(); }
  double Off(const Vec3& room, const Vec3& play) const;  // m: how far a pair lies from the fit

 private:
  std::vector<std::pair<Vec3, Vec3>> pairs_;
  std::size_t next_ = 0;
  RoomMap map_;
  bool valid_ = false;
  double residual_ = 0;
};

class BlockGrab {
 public:
  static constexpr double kReach = 0.12;     // m outside a block from where it can still be grabbed
  static constexpr double kFaceZone = 0.12;  // m from a side, inside: that side is grabbed; deeper in: the block
  static constexpr double kSmallest = 0.05;  // m: no side is pulled through its opposite

  enum class Event { None, Grabbed, Released };
  // hand: 0 left, 1 right. at: where it is, in the room frame. held: its trigger.
  Event Update(int hand, bool held, const Vec3& at, RoomPlan* plan, const PlanFrame& frame);
  int Block(int hand) const { return hold_[hand].block; }  // -1: holds none
  bool Any() const { return hold_[0].block >= 0 || hold_[1].block >= 0; }
  void Drop();  // lets go of everything (the plan was replaced, grabbing switched off)

 private:
  struct Hold {
    int block = -1;
    int axis = -1;  // 0 width, 1 height, 2 depth: that side; -1: the whole block
    double sign = 0;
    Vec3 hand{};    // where the hand was, in the block's own axes as it was grabbed
    viewer::Block was;
  };
  Hold hold_[2];
  bool held_[2] = {false, false};
};

}  // namespace openhouse::viewer
