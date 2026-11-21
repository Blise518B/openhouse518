// 518: the test of the room plan in VR's own part (vr_scene.hpp): a block's panels, a line's
// strips, where the room is in the play space, a hand grabbing a block. No SteamVR, no ImGui:
// `build-518.bat test`.
#include "vr_scene.hpp"

#include <cmath>
#include <cstdio>

using namespace openhouse::viewer;

namespace {
int g_failed = 0;
constexpr double kPi = 3.14159265358979323846;

void Check(bool ok, const char* what) {
  if (!ok) { std::printf("FAILED: %s\n", what); ++g_failed; }
}

bool Near(double a, double b, double within) { return std::abs(a - b) <= within; }
double Distance(const Vec3& a, const Vec3& b) { return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2])); }
Vec3 Cross(const Vec3& a, const Vec3& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
double Dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// A room with two placed base stations for the plan to hang on, its floor 2 m under the first.
struct Room {
  State state;
  RoomPlan plan;
  PlanFrame frame;
  Room() {
    Base a, b;
    a.serial = "A"; a.placed = true; a.p = {0.5, 0.3, -0.2};
    b.serial = "B"; b.placed = true; b.p = {-2.0, 0.4, -4.0};
    state.bases = {a, b};
    plan.ChooseAnchors(state);
    plan.SetFloor(state, a.p[1] - 2.0);
    frame = plan.Frame(state);
  }
  // A place given in a block's own axes (along its width, up from its underside, along its depth), in the room frame.
  Vec3 At(const Block& b, double ox, double oy, double oz) const {
    const double c = std::cos(b.yawDeg * kPi / 180), s = std::sin(b.yawDeg * kPi / 180);
    return frame.ToWorld(b.x + ox * c + oz * s, b.z - ox * s + oz * c, b.bottom + oy);
  }
};

Block Cupboard() {
  Block b;
  b.x = 1.0; b.z = 2.0; b.w = 1.0; b.d = 0.6; b.h = 0.8; b.yawDeg = 30;
  return b;
}

void Panels() {
  Room room;
  Check(room.frame.valid && room.frame.floorKnown, "the test room has a plan frame and a floor");
  Block cupboard = Cupboard();
  std::vector<Quad> quads;
  BlockQuads(room.plan, cupboard, room.frame, 1, 2, &quads);
  Check(quads.size() == 5, "a block on the floor is five panels");
  const auto corners = room.plan.Corners(cupboard, room.frame);
  Vec3 middle{};
  for (const auto& p : corners) for (size_t k = 0; k < 3; ++k) middle[k] += p[k] / 8;
  bool onCorners = true, outward = true, square = true;
  for (const auto& q : quads) {
    for (int sx = -1; sx <= 1; sx += 2)
      for (int sy = -1; sy <= 1; sy += 2) {
        Vec3 p;
        for (size_t k = 0; k < 3; ++k) p[k] = q.centre[k] + sx * q.x[k] * q.w / 2 + sy * q.y[k] * q.h / 2;
        bool found = false;
        for (const auto& c : corners) found |= Distance(p, c) < 1e-9;
        onCorners &= found;
      }
    const Vec3 facing = Cross(q.x, q.y);
    outward &= Dot(facing, {q.centre[0] - middle[0], q.centre[1] - middle[1], q.centre[2] - middle[2]}) > 0;
    square &= Near(Dot(q.x, q.y), 0, 1e-9) && Near(Dot(facing, facing), 1, 1e-9);
  }
  Check(onCorners, "each panel's corners are the block's");
  Check(outward && square, "each panel is a rectangle facing out of the block");
  cupboard.bottom = 1.5;
  quads.clear();
  BlockQuads(room.plan, cupboard, room.frame, 1, 2, &quads);
  Check(quads.size() == 6, "a hanging block has its underside too");

  const Stroke line{{0, 1, 0}, {1, 1, 0}, {1, 1, 2}};
  const Vec3 eye{3, 1.6, -1};
  quads.clear();
  StrokeQuads(line, eye, 0.012, 7, &quads);
  Check(quads.size() == 2, "a line of three points is two strips");
  bool ends = true, facesEye = true;
  for (size_t i = 0; i < quads.size(); ++i) {
    const Quad& q = quads[i];
    Vec3 a, b;
    for (size_t k = 0; k < 3; ++k) { a[k] = q.centre[k] - q.x[k] * q.w / 2; b[k] = q.centre[k] + q.x[k] * q.w / 2; }
    ends &= Distance(a, line[i]) < 1e-9 && Distance(b, line[i + 1]) < 1e-9 && Near(q.h, 0.012, 1e-12);
    const Vec3 facing = Cross(q.x, q.y);
    facesEye &= Dot(facing, {eye[0] - q.centre[0], eye[1] - q.centre[1], eye[2] - q.centre[2]}) > 0 && Near(Dot(q.x, q.y), 0, 1e-9) &&
                Near(Dot(facing, facing), 1, 1e-9);
  }
  Check(ends, "each strip runs from one point to the next");
  Check(facesEye, "and is turned toward the eye");
  quads.clear();
  StrokeQuads({{0, 0, 0}, {0, 0, 1}}, {0, 0, 5}, 0.012, 7, &quads);  // seen exactly end-on
  Check(quads.size() == 1 && Near(Dot(Cross(quads[0].x, quads[0].y), Cross(quads[0].x, quads[0].y)), 1, 1e-9), "a strip seen end-on still has a side");

  Stroke circle;
  for (int i = 0; i <= 200; ++i) circle.push_back({std::cos(i * kPi / 100), 1, std::sin(i * kPi / 100)});
  const Stroke coarse = Coarse(circle, 12);
  Check(coarse.size() <= 13 && coarse.size() >= 6 && Distance(coarse.front(), circle.front()) < 1e-9, "a long curve is shown in a dozen pieces at most");
}

void Fit() {
  RoomMap truth;
  truth.c = std::cos(37 * kPi / 180);
  truth.s = std::sin(37 * kPi / 180);
  truth.shift = {1.5, -0.3, 2.25};
  RoomToPlay fit;
  fit.Add({0, 1, 0}, truth.ToPlay({0, 1, 0}));
  Check(!fit.Solve() && !fit.Valid(), "one device is not enough");
  fit.Add({0.05, 0.2, 0.05}, truth.ToPlay({0.05, 0.2, 0.05}));
  Check(!fit.Solve(), "nor two in the same spot");
  // A body's worth of trackers, each a few millimetres off.
  for (int i = 0; i < 40; ++i) {
    const Vec3 room{0.4 * std::sin(i * 1.7) + 0.02 * i, 0.2 + 0.035 * i, 0.3 * std::cos(i * 2.3)};
    Vec3 play = truth.ToPlay(room);
    play[0] += 0.003 * std::sin(i * 5.1);
    play[2] += 0.003 * std::cos(i * 3.7);
    fit.Add(room, play);
  }
  Check(fit.Solve() && fit.Valid(), "trackers spread over a body are");
  const Vec3 far{3, 1, -2};  // a wardrobe three metres away
  Check(Distance(fit.Map().ToPlay(far), truth.ToPlay(far)) < 0.03, "and place a spot three metres away to within 3 cm");
  Check(fit.Residual() < 0.01, "the fit says how well it holds");
  Check(Distance(fit.Map().ToRoom(fit.Map().ToPlay(far)), far) < 1e-9, "there and back is the same place");
  Check(fit.Off(far, truth.ToPlay(far)) < 0.03 && Near(fit.Off(far, truth.ToPlay({3.5, 1, -2})), 0.5, 0.03), "a pair half a metre off is seen as that");
  const Vec3 turned = fit.Map().Turn({1, 0, 0});
  Check(Near(turned[0], truth.c, 0.01) && Near(turned[2], -truth.s, 0.01), "directions turn with it");
  const std::size_t before = fit.Pairs();
  fit.Add({0.01, 1.0, 0.01}, truth.ToPlay({0.01, 1.0, 0.01}));
  Check(fit.Pairs() == before, "a device that stays where it is counts once");
  for (int i = 0; i < 600; ++i) {  // a walk about the room, a place every 10 cm
    const Vec3 room{0.1 * (i % 30) + 5, 1, 0.1 * (i / 30)};
    fit.Add(room, truth.ToPlay(room));
  }
  Check(fit.Pairs() == RoomToPlay::kKeep && fit.Solve() && fit.Residual() < 1e-9, "only the newest places are kept");
  fit.Clear();
  Check(!fit.Valid() && fit.Pairs() == 0, "cleared, it starts over");
}

void Grab() {
  Room room;
  room.plan.blocks.push_back(Cupboard());
  Block& b = room.plan.blocks[0];
  const Block was = b;
  BlockGrab grab;
  using Event = BlockGrab::Event;

  // Out of reach: nothing.
  Check(grab.Update(1, true, room.At(was, 1.2, 0.4, 0), &room.plan, room.frame) == Event::None && grab.Block(1) < 0, "a trigger away from every block grabs nothing");
  grab.Update(1, false, room.At(was, 1.2, 0.4, 0), &room.plan, room.frame);

  // Deep inside: carried, as it is.
  Check(grab.Update(1, true, room.At(was, 0, 0.4, 0), &room.plan, room.frame) == Event::Grabbed && grab.Block(1) == 0, "a hand inside a block grabs it");
  grab.Update(1, true, room.At(was, 0.5, 0.7, -0.2), &room.plan, room.frame);
  Check(Distance(room.At(b, 0, 0, 0), room.At(was, 0.5, 0, -0.2)) < 1e-9, "it is carried with the hand along the floor");
  Check(Near(b.w, was.w, 1e-12) && Near(b.d, was.d, 1e-12) && Near(b.h, was.h, 1e-12) && b.bottom == 0, "its size as it was, still on the floor");
  Check(grab.Update(1, false, room.At(was, 0.5, 0.7, -0.2), &room.plan, room.frame) == Event::Released && !grab.Any(), "and let go");
  b = was;

  // A hand 5 cm outside its +width side: that side follows, the opposite one stays.
  const auto before = room.plan.Corners(was, room.frame);
  Check(grab.Update(0, true, room.At(was, 0.55, 0.4, 0), &room.plan, room.frame) == Event::Grabbed, "a hand at a block's side grabs the side");
  grab.Update(0, true, room.At(was, 0.85, 0.5, 0.1), &room.plan, room.frame);
  const auto after = room.plan.Corners(b, room.frame);
  Check(Near(b.w, 1.3, 1e-9) && Near(b.d, was.d, 1e-12) && Near(b.h, was.h, 1e-12), "the side follows the hand: wider by as much");
  Check(Distance(after[0], before[0]) < 1e-9 && Distance(after[3], before[3]) < 1e-9, "the opposite side stays where it was");
  Check(Distance(after[1], room.At(was, 0.8, 0, -0.3)) < 1e-9, "the pulled side is 30 cm further out");
  grab.Update(0, true, room.At(was, -3, 0.5, 0), &room.plan, room.frame);
  Check(Near(b.w, BlockGrab::kSmallest, 1e-9), "a side is not pulled through its opposite");
  grab.Update(0, false, room.At(was, -3, 0.5, 0), &room.plan, room.frame);
  b = was;

  // Its top, and a block that hangs.
  grab.Update(1, true, room.At(was, 0, 0.78, 0), &room.plan, room.frame);
  grab.Update(1, true, room.At(was, 0.1, 0.98, 0), &room.plan, room.frame);
  Check(Near(b.h, 1.0, 1e-9) && b.bottom == 0 && Near(b.x, was.x, 1e-12), "a hand at the top pulls the block taller");
  grab.Update(1, false, room.At(was, 0, 0, 0), &room.plan, room.frame);
  b = was;
  b.bottom = 1.5;
  b.h = 0.4;
  const Block shelf = b;
  grab.Update(1, true, room.At(shelf, 0, 0.03, 0), &room.plan, room.frame);
  grab.Update(1, true, room.At(shelf, 0, 0.13, 0), &room.plan, room.frame);
  Check(Near(b.bottom, 1.6, 1e-9) && Near(b.h, 0.3, 1e-9), "a hanging block's underside is pulled up, its top stays");
  grab.Update(1, false, room.At(shelf, 0, 0, 0), &room.plan, room.frame);
  b = shelf;
  b.h = 1.0;  // tall enough to have a middle
  const Block tall = b;
  grab.Update(1, true, room.At(tall, 0, 0.5, 0), &room.plan, room.frame);
  grab.Update(1, true, room.At(tall, 0, 0.2, 0), &room.plan, room.frame);
  Check(Near(b.bottom, 1.2, 1e-9) && Near(b.h, 1.0, 1e-12), "a hanging block is carried up and down too");
  grab.Update(1, false, room.At(tall, 0, 0, 0), &room.plan, room.frame);

  // Two blocks, the hand inside both: the smaller one. A plan replaced under a hold: let go of.
  b = was;
  Block big = was;
  big.w = 3; big.d = 3; big.h = 2;
  room.plan.blocks.push_back(big);
  grab.Update(0, true, room.At(was, 0, 0.4, 0), &room.plan, room.frame);
  Check(grab.Block(0) == 0, "inside two blocks, the smaller is grabbed");
  grab.Update(0, false, room.At(was, 0, 0.4, 0), &room.plan, room.frame);
  grab.Update(0, true, room.At(big, 1.0, 1.0, 1.0), &room.plan, room.frame);
  Check(grab.Block(0) == 1, "outside the small one, the big one");
  room.plan.blocks.pop_back();
  Check(grab.Update(0, true, room.At(big, 1.0, 1.0, 1.0), &room.plan, room.frame) == Event::None && grab.Block(0) < 0, "a block that is gone is let go of");
}
}  // namespace

int main() {
  Panels();
  Fit();
  Grab();
  std::printf(g_failed ? "%d checks failed\n" : "vr scene: all checks passed\n", g_failed);
  return g_failed ? 1 : 0;
}
