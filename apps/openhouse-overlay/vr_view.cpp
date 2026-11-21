// 518: see vr_view.hpp.
#include "vr_view.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "openvr_runtime.hpp"
#include "room_plan.hpp"
#include "trace_ui.hpp"

namespace openhouse::overlay {
namespace {
using viewer::Quad;
using viewer::Rgba;
using viewer::Vec3;

const ImVec4 kWarn{1.00f, 0.78f, 0.30f, 1};
constexpr uint32_t kBlockFill = Rgba(150, 170, 200, 56), kBlockEdge = Rgba(170, 190, 220, 235);
constexpr uint32_t kHeldFill = Rgba(255, 220, 140, 72), kHeldEdge = Rgba(255, 220, 140, 255);
constexpr uint32_t kOutline = Rgba(240, 120, 200, 235), kOutlineChosen = Rgba(255, 185, 230, 255);
constexpr uint32_t kLive = Rgba(120, 235, 255, 255), kLiveKept = Rgba(120, 235, 255, 200);
constexpr double kLine = 0.012;      // m: a strip's thickness
constexpr double kStill = 0.15;      // m/s: slower than this, a device is where both say it is at once
constexpr double kMoved = 0.10;      // m off the fit: the room or the calibration moved
constexpr std::size_t kLivePieces = 16;

Vec3 Position(const vr::TrackedDevicePose_t& pose) {
  const auto& m = pose.mDeviceToAbsoluteTracking.m;
  return {m[0][3], m[1][3], m[2][3]};
}

double Distance(const Vec3& a, const Vec3& b) {
  return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

Vec3 Cross(const Vec3& a, const Vec3& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }

void Tip(const char* text) {
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", text);
}

// A panel's texture: as many pixels as its shape needs (a centimetre each, finer for a thin
// strip), since a world overlay is as tall as its texture's shape makes it. frame: the edge's
// width in pixels.
void PixelSize(const Quad& q, int* w, int* h, int* frame) {
  double scale = std::max(100.0, 4.0 / std::max(q.h, 1e-3));  // pixels a metre
  double pw = q.w * scale, ph = q.h * scale;
  if (pw > 512) { scale *= 512 / pw; ph *= 512 / pw; pw = 512; }
  if (ph > 512) { scale *= 512 / ph; pw *= 512 / ph; ph = 512; }
  *w = std::max(2, int(std::lround(pw)));
  *h = std::max(2, int(std::lround(ph)));
  *frame = q.edge ? std::max(1, int(std::lround(0.015 * scale))) : 0;
}

void Paint(std::vector<uint8_t>* pixels, int w, int h, uint32_t fill, uint32_t edge, int frame) {
  pixels->resize(size_t(w) * size_t(h) * 4);
  uint8_t* at = pixels->data();
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x, at += 4) {
      const bool onEdge = frame > 0 && (x < frame || y < frame || x >= w - frame || y >= h - frame);
      std::memcpy(at, onEdge ? &edge : &fill, 4);
    }
}
}  // namespace

VrView& TheVrView() {
  static VrView view;
  return view;
}

void VrView::Start() {
  started_ = vr::VRSystem() && vr::VROverlay();
  serials_.assign(vr::k_unMaxTrackedDeviceCount, std::string());
}

void VrView::Stop() {
  if (vr::IVROverlay* overlay = started_ ? vr::VROverlay() : nullptr)
    for (auto& slot : slots_)
      if (slot.made) overlay->DestroyOverlay(slot.handle);
  slots_.clear();
  started_ = false;
}

void VrView::HideAll() {
  vr::IVROverlay* overlay = vr::VROverlay();
  for (auto& slot : slots_)
    if (slot.shown) {
      if (overlay) overlay->HideOverlay(slot.handle);
      slot.shown = false;
    }
  shown_ = leftOut_ = 0;
}

bool VrView::Panel() {
  auto& plan = viewer::ThePlan();
  bool changed = false;
  ImGui::SeparatorText("In VR");
  changed |= ImGui::Checkbox("Show the plan in VR", &plan.showInVr);
  Tip("Blocks and outlines as see-through panels where they stand in the room, in any game. A trace under way shows without it");
  if (!started_) {
    ImGui::TextDisabled("Grabbing blocks is switched on in SteamVR's dashboard.");
    return changed;
  }
  ImGui::Checkbox("Grab blocks in VR", &grab_);
  Tip("Close the dashboard. Trigger with the hand at a block's side: that side follows the hand. Trigger with the hand inside a block: "
      "the block is carried. The trigger reaches the game too");
  if (grab_ && !triggers_) ImGui::TextColored(kWarn, "No trigger to read: SteamVR's input didn't start");
  if (!(plan.showInVr || grab_ || viewer::TheTrace().On())) return changed;
  if (!fit_.Valid()) {
    ImGui::TextColored(kWarn, "Finding the room in VR: stand still for a moment, hands a little apart");
  } else {
    ImGui::Text("Lined up to %.1f cm, %d panels", fit_.Residual() * 100, int(shown_));
    if (full_) ImGui::TextColored(kWarn, "SteamVR has no room for more panels");
    else if (leftOut_) ImGui::TextColored(kWarn, "%d more don't fit: the nearest are shown", int(leftOut_));
  }
  return changed;
}

// A device both the driver and SteamVR place, while it is still: one pair for the fit.
void VrView::Pairs(double now, const viewer::State& s, const void* posesIn) {
  const auto* poses = static_cast<const vr::TrackedDevicePose_t*>(posesIn);
  vr::IVRSystem* system = vr::VRSystem();
  if (now >= nextSerials_) {  // which of SteamVR's devices is which: they come and go rarely
    nextSerials_ = now + 5;
    char serial[64];
    for (uint32_t i = 0; i < vr::k_unMaxTrackedDeviceCount; ++i) {
      serials_[i].clear();
      if (!system->IsTrackedDeviceConnected(i)) continue;
      if (system->GetStringTrackedDeviceProperty(i, vr::Prop_SerialNumber_String, serial, sizeof serial) > 0) serials_[i] = serial;
    }
  }
  int seen = 0, off = 0;
  for (const auto& d : s.devices) {
    if (!d.valid || !d.connected || d.state != "tracking") continue;
    if (std::sqrt(d.v[0] * d.v[0] + d.v[1] * d.v[1] + d.v[2] * d.v[2]) > kStill) continue;  // the two are read at different moments
    for (uint32_t i = 0; i < vr::k_unMaxTrackedDeviceCount; ++i) {
      if (serials_[i] != d.serial) continue;
      const auto& pose = poses[i];
      const auto& v = pose.vVelocity.v;
      if (!pose.bPoseIsValid || pose.eTrackingResult != vr::TrackingResult_Running_OK || std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]) > kStill) break;
      const Vec3 play = Position(pose);
      ++seen;
      if (fit_.Valid() && fit_.Off(d.p, play) > kMoved) ++off;
      fit_.Add(d.p, play);
      break;
    }
  }
  // Most of them off the fit, four times running: the room was reset or the calibration moved. Start over.
  if (seen >= 2 && off * 2 > seen) {
    if (++offStreak_ >= 4) {
      fit_.Clear();
      haveDrawn_ = false;
      offStreak_ = 0;
    }
  } else {
    offStreak_ = 0;
  }
  fit_.Solve();
  // Pairs that don't agree with each other (places measured before the room drifted): start over.
  if (fit_.Valid() && fit_.Residual() > 0.05) {
    fit_.Clear();
    haveDrawn_ = false;
  }
}

void VrView::Tick(double now, bool connected, const viewer::State& s, bool triggers, bool left, bool right) {
  if (!started_) return;
  triggers_ = triggers;
  auto& plan = viewer::ThePlan();
  const viewer::Tracer& tracer = viewer::TheTrace().Recorder();
  const bool tracing = tracer.On();
  const viewer::PlanFrame frame = connected ? plan.Frame(s) : viewer::PlanFrame();
  const bool wanted = connected && frame.valid && (plan.showInVr || grab_ || tracing);
  const auto letGo = [&] {
    if (grabber_.Any()) changed_ = true;
    grabber_.Drop();
  };
  if (!wanted) {
    fast_ = false;
    letGo();
    HideAll();
    return;
  }
  fast_ = grab_ || tracing;
  if (now < nextWork_) return;
  nextWork_ = now + (fast_ ? 0.03 : 0.1);
  vr::IVRSystem* system = vr::VRSystem();
  if (!system || !vr::VROverlay()) return;
  vr::TrackedDevicePose_t poses[vr::k_unMaxTrackedDeviceCount];
  system->GetDeviceToAbsoluteTrackingPose(vr::TrackingUniverseStanding, 0, poses, vr::k_unMaxTrackedDeviceCount);

  // Where the room is in the play space.
  if (now >= nextPair_) {
    nextPair_ = now + 0.5;
    Pairs(now, s, poses);
  }
  if (!fit_.Valid()) {
    letGo();
    HideAll();
    return;
  }
  // The panels follow the fit in steps: a few millimetres of its jitter would send every panel again. Not under a hand.
  const Vec3 here = frame.origin, away{frame.origin[0] + 3, frame.origin[1], frame.origin[2] + 3};
  if (!haveDrawn_ || (!grabber_.Any() && (Distance(fit_.Map().ToPlay(here), drawn_.ToPlay(here)) > 0.004 ||
                                          Distance(fit_.Map().ToPlay(away), drawn_.ToPlay(away)) > 0.004))) {
    drawn_ = fit_.Map();
    haveDrawn_ = true;
  }

  // The eye, in the room: strips turn toward it. In steps of 10 cm, for the same reason.
  Vec3 eye = frame.origin;
  if (poses[vr::k_unTrackedDeviceIndex_Hmd].bPoseIsValid) eye = drawn_.ToRoom(Position(poses[vr::k_unTrackedDeviceIndex_Hmd]));
  for (auto& c : eye) c = std::round(c * 10) / 10;

  // Hands on blocks. A trace has the trigger while it runs.
  int held = -1;
  if (grab_ && !tracing) {
    for (int hand = 0; hand < 2; ++hand) {
      const auto index = system->GetTrackedDeviceIndexForControllerRole(hand == 0 ? vr::TrackedControllerRole_LeftHand : vr::TrackedControllerRole_RightHand);
      const bool tracked = index < vr::k_unMaxTrackedDeviceCount && poses[index].bPoseIsValid;
      const auto event = grabber_.Update(hand, tracked && (hand == 0 ? left : right), tracked ? drawn_.ToRoom(Position(poses[index])) : Vec3{}, &plan, frame);
      if (event == viewer::BlockGrab::Event::Grabbed) buzz_ = hand == 0 ? "left_hand" : "right_hand";
      if (event == viewer::BlockGrab::Event::Released) changed_ = true;
      if (grabber_.Block(hand) >= 0) held = grabber_.Block(hand);
    }
  } else {
    letGo();
  }

  // What to show, the most wanted first: the trace under way, the blocks from the nearest, the outlines.
  quads_.clear();
  if (tracing) {
    const auto inRoom = [&](const viewer::Stroke& stroke) {
      viewer::Stroke out;
      out.reserve(stroke.size());
      for (const auto& p : stroke) out.push_back(frame.FromAnchor(p));
      return out;
    };
    // The stroke under way grows a point a centimetre: shown in a few pieces, made anew five times a second.
    if (tracer.Current().size() != liveFrom_ && now >= nextLive_) {
      nextLive_ = now + 0.2;
      liveFrom_ = tracer.Current().size();
      live_ = viewer::Coarse(tracer.Current(), kLivePieces);
    }
    if (tracer.Current().empty()) { live_.clear(); liveFrom_ = 0; }
    viewer::StrokeQuads(inRoom(live_), eye, kLine * 1.5, kLive, &quads_);
    for (const auto& stroke : tracer.Strokes()) viewer::StrokeQuads(inRoom(stroke), eye, kLine, kLiveKept, &quads_);
  }
  if ((plan.showInVr && plan.showBlocks) || grab_) {  // grabbing shows the blocks whatever the map shows
    std::vector<std::pair<double, int>> order;
    for (int i = 0; i < int(plan.blocks.size()); ++i) {
      const auto& b = plan.blocks[size_t(i)];
      order.emplace_back(i == held ? -1.0 : Distance(frame.ToWorld(b.x, b.z, b.bottom + b.h / 2), eye), i);
    }
    std::sort(order.begin(), order.end());
    for (const auto& [distance, i] : order) {
      const bool marked = i == held || (held < 0 && i == plan.selected);
      viewer::BlockQuads(plan, plan.blocks[size_t(i)], frame, marked ? kHeldFill : kBlockFill, marked ? kHeldEdge : kBlockEdge, &quads_);
    }
  }
  if (plan.showInVr && plan.showOutlines) {
    viewer::Stroke placed;
    for (int i = 0; i < int(plan.outlines.size()); ++i) {
      const auto& o = plan.outlines[size_t(i)];
      const auto where = o.Placed();
      for (const auto& stroke : o.strokes) {
        placed.clear();
        for (const auto& p : stroke) placed.push_back(frame.FromAnchor(where.Of(p)));
        viewer::StrokeQuads(placed, eye, kLine, i == plan.selectedOutline ? kOutlineChosen : kOutline, &quads_);
      }
    }
  }
  Apply(now);
}

// The pool of world overlays told what changed: a new texture when a panel's shape or colour
// did, a new place when it moved, nothing when it is as it was.
void VrView::Apply(double now) {
  vr::IVROverlay* overlay = vr::VROverlay();
  if (full_ && now >= retryAt_) full_ = false;
  const std::size_t count = std::min(quads_.size(), kMaxPanels);
  std::size_t shown = 0;
  for (; shown < count; ++shown) {
    if (shown >= slots_.size()) slots_.emplace_back();
    Slot& slot = slots_[shown];
    if (!slot.made) {
      if (full_) break;
      char key[48], name[48];
      std::snprintf(key, sizeof key, "openhouse518.plan.%d", int(shown));
      std::snprintf(name, sizeof name, "openhouse room plan %d", int(shown));
      vr::VROverlayHandle_t handle = vr::k_ulOverlayHandleInvalid;
      if (overlay->CreateOverlay(key, name, &handle) != vr::VROverlayError_None) {
        full_ = true;
        retryAt_ = now + 10;
        break;
      }
      slot.handle = handle;
      slot.made = true;
    }
    const Quad& q = quads_[shown];
    int w = 0, h = 0, frame = 0;
    PixelSize(q, &w, &h, &frame);
    if (w != slot.pxW || h != slot.pxH || q.fill != slot.fill || q.edge != slot.edge) {
      Paint(&pixels_, w, h, q.fill, q.edge, frame);
      overlay->SetOverlayRaw(slot.handle, pixels_.data(), uint32_t(w), uint32_t(h), 4);
      slot.pxW = w;
      slot.pxH = h;
      slot.fill = q.fill;
      slot.edge = q.edge;
    }
    if (std::abs(slot.width - float(q.w)) > 1e-4f) {
      slot.width = float(q.w);
      overlay->SetOverlayWidthInMeters(slot.handle, slot.width);
    }
    // Its place in the play space: columns are its width's axis, its height's axis, the way it faces; then its middle.
    const Vec3 c = drawn_.ToPlay(q.centre), x = drawn_.Turn(q.x), y = drawn_.Turn(q.y), z = Cross(x, y);
    const float m[12] = {float(x[0]), float(y[0]), float(z[0]), float(c[0]), float(x[1]), float(y[1]),
                         float(z[1]), float(c[1]), float(x[2]), float(y[2]), float(z[2]), float(c[2])};
    bool moved = false;
    for (int k = 0; k < 12; ++k) moved |= std::abs(m[k] - slot.m[k]) > 1e-4f;
    if (moved) {
      std::memcpy(slot.m, m, sizeof m);
      vr::HmdMatrix34_t place;
      std::memcpy(place.m, m, sizeof m);
      overlay->SetOverlayTransformAbsolute(slot.handle, vr::TrackingUniverseStanding, &place);
    }
    if (!slot.shown) {
      overlay->ShowOverlay(slot.handle);
      slot.shown = true;
    }
  }
  for (std::size_t i = shown; i < slots_.size(); ++i)
    if (slots_[i].shown) {
      overlay->HideOverlay(slots_[i].handle);
      slots_[i].shown = false;
    }
  shown_ = shown;
  leftOut_ = quads_.size() - shown;
}

}  // namespace openhouse::overlay
