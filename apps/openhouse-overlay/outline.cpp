// 518: see outline.hpp.
#include "outline.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <utility>

namespace openhouse::viewer {
namespace {
using json = nlohmann::json;
constexpr double kPi = 3.14159265358979323846;

double Distance(const Vec3& a, const Vec3& b) {
  const double x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
  return std::sqrt(x * x + y * y + z * z);
}

// How far p lies from the segment a-b.
double FromSegment(const Vec3& p, const Vec3& a, const Vec3& b) {
  const Vec3 ab{b[0] - a[0], b[1] - a[1], b[2] - a[2]}, ap{p[0] - a[0], p[1] - a[1], p[2] - a[2]};
  const double along = ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2];
  const double t = along > 1e-12 ? std::clamp((ap[0] * ab[0] + ap[1] * ab[1] + ap[2] * ab[2]) / along, 0.0, 1.0) : 0.0;
  return Distance(p, {a[0] + ab[0] * t, a[1] + ab[1] * t, a[2] + ab[2] * t});
}

}  // namespace

double Length(const Stroke& stroke) {
  double total = 0;
  for (std::size_t i = 1; i < stroke.size(); ++i) total += Distance(stroke[i - 1], stroke[i]);
  return total;
}

void Simplify(Stroke* stroke, double tolerance) {
  const std::size_t n = stroke->size();
  if (n < 3) return;
  std::vector<char> keep(n, 0);
  keep[0] = keep[n - 1] = 1;
  std::vector<std::pair<std::size_t, std::size_t>> spans{{0, n - 1}};  // a stack: no recursion however long the stroke
  while (!spans.empty()) {
    const auto [first, last] = spans.back();
    spans.pop_back();
    double worst = tolerance;
    std::size_t at = 0;
    for (std::size_t i = first + 1; i < last; ++i) {
      const double d = FromSegment((*stroke)[i], (*stroke)[first], (*stroke)[last]);
      if (d > worst) { worst = d; at = i; }
    }
    if (!at) continue;
    keep[at] = 1;
    spans.emplace_back(first, at);
    spans.emplace_back(at, last);
  }
  std::size_t out = 0;
  for (std::size_t i = 0; i < n; ++i)
    if (keep[i]) (*stroke)[out++] = (*stroke)[i];
  stroke->resize(out);
}

void Outline::SetPivot() {
  Vec3 lo{1e9, 1e9, 1e9}, hi{-1e9, -1e9, -1e9};
  bool any = false;
  for (const auto& stroke : strokes)
    for (const auto& p : stroke) {
      for (std::size_t k = 0; k < 3; ++k) { lo[k] = std::min(lo[k], p[k]); hi[k] = std::max(hi[k], p[k]); }
      any = true;
    }
  pivot = any ? Vec3{(lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, (lo[2] + hi[2]) / 2} : Vec3{};
}

Outline::Placement Outline::Placed() const {
  return {std::cos(yawDeg * kPi / 180), std::sin(yawDeg * kPi / 180), pivot, {x, up, z}};
}

std::size_t Outline::Points() const {
  std::size_t n = 0;
  for (const auto& stroke : strokes) n += stroke.size();
  return n;
}

double Outline::Length() const {
  double total = 0;
  for (const auto& stroke : strokes) total += viewer::Length(stroke);
  return total;
}

Footprint Fit(const Outline& outline) {
  Footprint fit;
  const Outline::Placement placed = outline.Placed();
  // Which way the box is turned: the way most of the outline runs along the floor, a contour's
  // sides at right angles counted together (so four times the angle). The smallest box instead
  // would be a coin toss for two sides of a bed: the one along them and the one along their
  // diagonal are equally small.
  double sum4c = 0, sum4s = 0, total = 0;
  std::size_t points = 0;
  for (const auto& stroke : outline.strokes) {
    Vec3 before{};
    for (std::size_t i = 0; i < stroke.size(); ++i, ++points) {
      const Vec3 p = placed.Of(stroke[i]);
      if (i) {
        const double dx = p[0] - before[0], dz = p[2] - before[2], length = std::hypot(dx, dz);
        if (length > 1e-6) {
          const double angle = 4 * std::atan2(dz, dx);
          sum4c += length * std::cos(angle);
          sum4s += length * std::sin(angle);
          total += length;
        }
      }
      before = p;
    }
  }
  if (points < 2) return fit;
  // No clear way (a round table, a scribble): square to the plan.
  const double turn = std::hypot(sum4c, sum4s) >= 0.1 * total && total > 0 ? std::atan2(sum4s, sum4c) / 4 : 0;
  // e: the box's own x; n: its own z (as RoomPlan::Corners turns a block).
  const double ex = std::cos(turn), ez = std::sin(turn), nx = -ez, nz = ex;
  double u0 = 1e18, u1 = -1e18, v0 = 1e18, v1 = -1e18;
  fit.low = 1e18;
  fit.high = -1e18;
  for (const auto& stroke : outline.strokes)
    for (const auto& traced : stroke) {
      const Vec3 p = placed.Of(traced);
      const double u = p[0] * ex + p[2] * ez, v = p[0] * nx + p[2] * nz;
      u0 = std::min(u0, u); u1 = std::max(u1, u);
      v0 = std::min(v0, v); v1 = std::max(v1, v);
      fit.low = std::min(fit.low, p[1]);
      fit.high = std::max(fit.high, p[1]);
    }
  const double u = (u0 + u1) / 2, v = (v0 + v1) / 2;
  fit.x = ex * u + nx * v;
  fit.z = ez * u + nz * v;
  fit.w = u1 - u0;
  fit.d = v1 - v0;
  fit.yawDeg = -turn * 180 / kPi;
  fit.valid = true;
  return fit;
}

json OutlinesToJson(const std::vector<Outline>& outlines) {
  json list = json::array();
  std::string text;
  char number[72];
  for (const auto& o : outlines) {
    json strokes = json::array();
    for (const auto& stroke : o.strokes) {
      text.clear();
      for (const auto& p : stroke) {
        std::snprintf(number, sizeof number, "%s%ld %ld %ld", text.empty() ? "" : " ", std::lround(p[0] * 1000), std::lround(p[1] * 1000),
                      std::lround(p[2] * 1000));
        text += number;
      }
      strokes.push_back(text);
    }
    list.push_back({{"name", o.name}, {"x", o.x}, {"z", o.z}, {"up", o.up}, {"yaw", o.yawDeg}, {"strokes", std::move(strokes)}});
  }
  return list;
}

std::vector<Outline> OutlinesFromJson(const json& j) {
  std::vector<Outline> outlines;
  if (!j.is_array()) return outlines;
  for (const auto& item : j) {
    if (!item.is_object()) continue;
    Outline o;
    o.name = item.value("name", o.name);
    o.x = item.value("x", 0.0);
    o.z = item.value("z", 0.0);
    o.up = item.value("up", 0.0);
    o.yawDeg = item.value("yaw", 0.0);
    if (const auto strokes = item.find("strokes"); strokes != item.end() && strokes->is_array())
      for (const auto& s : *strokes) {
        if (!s.is_string()) continue;
        const std::string& text = s.get_ref<const std::string&>();
        Stroke stroke;
        const char* at = text.c_str();
        for (;;) {
          Vec3 p{};
          char* end = nullptr;
          std::size_t k = 0;
          for (; k < 3; ++k) {
            p[k] = double(std::strtol(at, &end, 10)) / 1000;
            if (end == at) break;  // no number left
            at = end;
          }
          if (k < 3) break;
          stroke.push_back(p);
        }
        if (stroke.size() >= 2) o.strokes.push_back(std::move(stroke));
      }
    if (o.strokes.empty()) continue;
    o.SetPivot();
    outlines.push_back(std::move(o));
  }
  return outlines;
}

// ---- the recorder ----

void Tracer::Start(std::string serial, Pen pen) {
  *this = Tracer();
  on_ = true;
  serial_ = std::move(serial);
  pen_ = pen;
}

void Tracer::Stop() { *this = Tracer(); }

std::vector<Stroke> Tracer::Take() {
  std::vector<Stroke> out = std::move(strokes_);
  Stop();
  return out;
}

void Tracer::RemoveLastStroke() {
  if (strokes_.empty()) return;
  finishedLength_ = std::max(0.0, finishedLength_ - Length(strokes_.back()));
  strokes_.pop_back();
}

void Tracer::Append(const Vec3& p) {
  if (current_.size() >= kMaxPoints) return;
  const double step = current_.empty() ? 0 : Distance(current_.back(), p);
  if (!current_.empty() && step < kStep) return;
  current_.push_back(p);
  currentLength_ += step;
}

Tracer::Event Tracer::Lift() {
  down_ = moved_ = false;
  Event event = Event::UpNothing;
  if (current_.size() >= 2 && Length(current_) >= kMinStroke && strokes_.size() < kMaxStrokes) {
    Simplify(&current_, kTolerance);
    finishedLength_ += Length(current_);
    strokes_.push_back(std::move(current_));
    event = Event::Up;
  }
  current_.clear();
  currentLength_ = 0;
  // The next stroke starts somewhere else: the hand leaves this place first.
  haveLeave_ = haveAt_;
  leave_ = at_;
  haveRest_ = false;
  return event;
}

Tracer::Event Tracer::Feed(double now, const Vec3& p, bool tracked, bool held) {
  if (!on_) return Event::None;
  if (now < last_) haveRest_ = false;  // the driver's clock started over
  last_ = now;
  if (!tracked) {
    haveRest_ = false;  // a pose frozen while hidden is not a hand held still
    if (down_ && now - lastTracked_ > kLostAfter) return Lift();
    return Event::None;
  }
  if (!haveAt_ && pen_ == Pen::HoldStill) {
    // Where the hand was when trace mode came on (pointing at the Trace button) starts nothing.
    haveLeave_ = true;
    leave_ = p;
  }
  at_ = p;
  haveAt_ = true;
  lastTracked_ = now;

  if (pen_ == Pen::Trigger) {
    if (held && !down_) {
      down_ = moved_ = true;
      current_.assign(1, p);
      currentLength_ = 0;
      return Event::Down;
    }
    if (held) { Append(p); return Event::None; }
    return down_ ? Lift() : Event::None;
  }

  // Pen::HoldStill. The hand rests while it stays within kRestRadius of where it came to rest.
  if (!down_) {
    if (haveLeave_) {
      if (Distance(p, leave_) < kLeave) return Event::None;
      haveLeave_ = false;
    }
    if (!haveRest_ || Distance(p, restAt_) > kRestRadius) {
      haveRest_ = true;
      restAt_ = p;
      restSince_ = now;
      return Event::None;
    }
    if (now - restSince_ < kDownAfter) return Event::None;
    down_ = true;
    moved_ = false;
    current_.assign(1, restAt_);
    currentLength_ = 0;
    restIndex_ = 1;
    return Event::Down;
  }
  const bool left = !haveRest_ || Distance(p, restAt_) > kRestRadius;
  if (left) {
    haveRest_ = true;
    restAt_ = p;
    restSince_ = now;
    moved_ = true;
  }
  // Down and never moved: a hand hanging idle, not one about to trace.
  if (!moved_ && now - restSince_ >= kDownAfter + kIdleAfter) return Lift();
  if (moved_) Append(p);  // not the wobble before the first move
  if (left) restIndex_ = current_.size();
  if (moved_ && now - restSince_ >= kUpAfter) {
    // What was recorded while it rested is the hand settling, not contour.
    if (restIndex_ >= 1 && restIndex_ < current_.size()) {
      current_.resize(restIndex_);
      currentLength_ = Length(current_);
    }
    return Lift();
  }
  return Event::None;
}

}  // namespace openhouse::viewer
