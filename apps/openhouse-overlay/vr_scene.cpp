// 518: see vr_scene.hpp.
#include "vr_scene.hpp"

#include <algorithm>
#include <cmath>

namespace openhouse::viewer {
namespace {
constexpr double kPi = 3.14159265358979323846;

Vec3 Sub(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec3 Mul(const Vec3& a, double k) { return {a[0] * k, a[1] * k, a[2] * k}; }
double Dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec3 Cross(const Vec3& a, const Vec3& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
double Norm(const Vec3& a) { return std::sqrt(Dot(a, a)); }

// A point of the plan (x, above the floor, z) in a block's own axes: along its width, up from
// its underside, along its depth. Its middle is the origin of the first and the last.
Vec3 Own(const Block& b, const Vec3& p) {
  const double c = std::cos(b.yawDeg * kPi / 180), s = std::sin(b.yawDeg * kPi / 180);
  const double dx = p[0] - b.x, dz = p[2] - b.z;
  return {dx * c - dz * s, p[1] - b.bottom, dx * s + dz * c};
}
}  // namespace

void BlockQuads(const RoomPlan& plan, const Block& block, const PlanFrame& frame, uint32_t fill, uint32_t edge, std::vector<Quad>* out) {
  const auto corner = plan.Corners(block, frame);  // the bottom four, then the top four
  Vec3 middle{};
  for (const auto& p : corner)
    for (std::size_t k = 0; k < 3; ++k) middle[k] += p[k] / 8;
  static const int kFaces[6][4] = {{4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}, {0, 1, 2, 3}};
  const int faces = block.bottom > 0.02 ? 6 : 5;  // on the floor: nobody sees its underside
  for (int f = 0; f < faces; ++f) {
    const Vec3& p0 = corner[size_t(kFaces[f][0])];
    const Vec3& p1 = corner[size_t(kFaces[f][1])];
    const Vec3& p2 = corner[size_t(kFaces[f][2])];
    const Vec3& p3 = corner[size_t(kFaces[f][3])];
    Quad q;
    Vec3 x = Sub(p1, p0), y = Sub(p3, p0);
    q.w = Norm(x);
    q.h = Norm(y);
    if (q.w < 1e-6 || q.h < 1e-6) continue;
    q.x = Mul(x, 1 / q.w);
    q.y = Mul(y, 1 / q.h);
    for (std::size_t k = 0; k < 3; ++k) q.centre[k] = (p0[k] + p1[k] + p2[k] + p3[k]) / 4;
    if (Dot(Cross(q.x, q.y), Sub(q.centre, middle)) < 0) q.x = Mul(q.x, -1);  // facing out
    q.fill = fill;
    q.edge = edge;
    out->push_back(q);
  }
}

void StrokeQuads(const Stroke& line, const Vec3& eye, double thickness, uint32_t color, std::vector<Quad>* out) {
  for (std::size_t i = 1; i < line.size(); ++i) {
    const Vec3& a = line[i - 1];
    const Vec3& b = line[i];
    Vec3 along = Sub(b, a);
    const double length = Norm(along);
    if (length < 0.01) continue;
    along = Mul(along, 1 / length);
    Quad q;
    q.centre = {(a[0] + b[0]) / 2, (a[1] + b[1]) / 2, (a[2] + b[2]) / 2};
    // Facing the eye as far as a strip along this line can: the eye's direction, less its part along the line.
    const Vec3 toEye = Sub(eye, q.centre);
    Vec3 facing = Sub(toEye, Mul(along, Dot(toEye, along)));
    if (Norm(facing) < 1e-6) facing = std::abs(along[1]) < 0.9 ? Cross(along, {0, 1, 0}) : Cross(along, {1, 0, 0});  // seen end-on: any side
    facing = Mul(facing, 1 / Norm(facing));
    q.x = along;
    q.y = Cross(facing, along);  // x cross y is `facing`
    q.w = length;
    q.h = thickness;
    q.fill = color;
    out->push_back(q);
  }
}

Stroke Coarse(const Stroke& stroke, std::size_t segments) {
  Stroke out = stroke;
  for (double tolerance = 0.02; out.size() > segments + 1 && tolerance < 2; tolerance *= 1.6) {
    out = stroke;
    Simplify(&out, tolerance);
  }
  if (out.size() > segments + 1) out.resize(segments + 1);
  return out;
}

void RoomToPlay::Add(const Vec3& room, const Vec3& play) {
  for (auto& pair : pairs_)
    if (Norm(Sub(pair.first, room)) < kApart) {  // measured here before: the newer one counts
      pair = {room, play};
      return;
    }
  if (pairs_.size() < kKeep) {
    pairs_.emplace_back(room, play);
  } else {
    pairs_[next_] = {room, play};
    next_ = (next_ + 1) % kKeep;
  }
}

void RoomToPlay::Clear() {
  pairs_.clear();
  next_ = 0;
  valid_ = false;
  residual_ = 0;
}

bool RoomToPlay::Solve() {
  const std::size_t n = pairs_.size();
  if (n < 2) return false;
  Vec3 room{}, play{};
  for (const auto& [r, p] : pairs_)
    for (std::size_t k = 0; k < 3; ++k) { room[k] += r[k] / double(n); play[k] += p[k] / double(n); }
  // The turn that lays the room's points, about their middle, best on the play space's: of
  // sum((rx c + rz s) px + (-rx s + rz c) pz) the largest.
  double with = 0, across = 0, spread = 0;
  for (const auto& [r, p] : pairs_) {
    const double rx = r[0] - room[0], rz = r[2] - room[2], px = p[0] - play[0], pz = p[2] - play[2];
    with += rx * px + rz * pz;
    across += rz * px - rx * pz;
    spread += rx * rx + rz * rz;
  }
  if (std::sqrt(spread / double(n)) < kSpread) return false;  // all in one spot: the fit before stays
  const double turn = std::atan2(across, with);
  RoomMap map;
  map.c = std::cos(turn);
  map.s = std::sin(turn);
  const Vec3 turned = map.Turn(room);
  map.shift = {play[0] - turned[0], play[1] - room[1], play[2] - turned[2]};
  double squares = 0;
  for (const auto& [r, p] : pairs_) {
    const Vec3 d = Sub(map.ToPlay(r), p);
    squares += Dot(d, d);
  }
  map_ = map;
  residual_ = std::sqrt(squares / double(n));
  valid_ = true;
  return true;
}

double RoomToPlay::Off(const Vec3& room, const Vec3& play) const { return Norm(Sub(map_.ToPlay(room), play)); }

void BlockGrab::Drop() {
  hold_[0] = hold_[1] = Hold();
  held_[0] = held_[1] = false;
}

BlockGrab::Event BlockGrab::Update(int hand, bool held, const Vec3& at, RoomPlan* plan, const PlanFrame& frame) {
  Hold& hold = hold_[hand];
  const bool pressed = held && !held_[hand];
  held_[hand] = held;
  if (hold.block >= int(plan->blocks.size())) hold = Hold();  // the plan was replaced under it
  if (!held) {
    if (hold.block < 0) return Event::None;
    hold = Hold();
    return Event::Released;
  }
  const Vec3 p = frame.ToPlan(at);  // x, above the floor, z
  if (pressed && hold.block < 0) {
    // The block the hand is deepest in (or least outside of, within reach); of two it is inside of, the smaller.
    double best = kReach, bestVolume = 0;
    for (int i = 0; i < int(plan->blocks.size()); ++i) {
      const viewer::Block& b = plan->blocks[size_t(i)];
      const Vec3 l = Own(b, p);
      const double outside = std::max({std::abs(l[0]) - b.w / 2, std::abs(l[2]) - b.d / 2, -l[1], l[1] - b.h, 0.0});
      const double volume = b.w * b.d * b.h;
      if (outside > best || (outside == best && hold.block >= 0 && volume >= bestVolume)) continue;
      best = outside;
      bestVolume = volume;
      hold.block = i;
    }
    if (hold.block < 0) return Event::None;
    const viewer::Block& b = plan->blocks[size_t(hold.block)];
    hold.was = b;
    hold.hand = Own(b, p);
    // Which of it: the side the hand is nearest to, counted against how far that side's zone
    // reaches in (a thin block's zones are thinner, so its middle can still be grabbed).
    const double in[3] = {b.w / 2 - std::abs(hold.hand[0]), b.bottom > 0.02 ? std::min(hold.hand[1], b.h - hold.hand[1]) : b.h - hold.hand[1],
                          b.d / 2 - std::abs(hold.hand[2])};
    const double size[3] = {b.w, b.h, b.d};
    double nearest = 1;
    hold.axis = -1;
    for (int k = 0; k < 3; ++k) {
      const double zone = std::min(kFaceZone, 0.3 * size[k]);
      if (in[k] < zone && in[k] / zone < nearest) { nearest = in[k] / zone; hold.axis = k; }
    }
    if (hold.axis == 1) hold.sign = b.bottom > 0.02 && hold.hand[1] < b.h - hold.hand[1] ? -1 : 1;
    else if (hold.axis >= 0) hold.sign = hold.hand[size_t(hold.axis)] >= 0 ? 1 : -1;
    return Event::Grabbed;
  }
  if (hold.block < 0) return Event::None;

  // Dragging. All of it against the block as it was when grabbed, so nothing drifts.
  viewer::Block& b = plan->blocks[size_t(hold.block)];
  const viewer::Block& was = hold.was;
  const Vec3 now = Own(was, p);
  const double c = std::cos(was.yawDeg * kPi / 180), s = std::sin(was.yawDeg * kPi / 180);
  const Vec3 moved = Sub(now, hold.hand);
  if (hold.axis < 0) {  // carried: along the floor; a hanging one up and down too
    b.x = was.x + moved[0] * c + moved[2] * s;
    b.z = was.z - moved[0] * s + moved[2] * c;
    if (was.bottom > 0.02) b.bottom = std::max(0.0, was.bottom + moved[1]);
    return Event::None;
  }
  if (hold.axis == 1) {  // its top, or the underside of a hanging one
    if (hold.sign > 0) {
      b.h = std::max(kSmallest, was.h + moved[1]);
    } else {
      b.bottom = std::clamp(was.bottom + moved[1], 0.0, was.bottom + was.h - kSmallest);
      b.h = was.bottom + was.h - b.bottom;
    }
    return Event::None;
  }
  // A side: it follows the hand along the block's own width or depth; the opposite side stays.
  const double extent = hold.axis == 0 ? was.w : was.d;
  const double along = moved[size_t(hold.axis)];
  double lo = -extent / 2, hi = extent / 2;
  if (hold.sign > 0) hi = std::max(lo + kSmallest, hi + along);
  else lo = std::min(hi - kSmallest, lo + along);
  const double middle = (lo + hi) / 2;
  if (hold.axis == 0) {
    b.w = hi - lo;
    b.x = was.x + middle * c;
    b.z = was.z - middle * s;
  } else {
    b.d = hi - lo;
    b.x = was.x + middle * s;
    b.z = was.z + middle * c;
  }
  return Event::None;
}

}  // namespace openhouse::viewer
