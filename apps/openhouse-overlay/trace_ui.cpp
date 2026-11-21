// 518: see trace_ui.hpp.
#include "trace_ui.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>

#include "names.hpp"

#ifdef _WIN32
#include <windows.h>
#endif

namespace openhouse::viewer {
namespace {
const ImVec4 kGood{0.36f, 0.80f, 0.45f, 1}, kWarn{1.00f, 0.78f, 0.30f, 1};
// Pink: no block, link or pill of the map has it.
constexpr ImU32 kLine = IM_COL32(240, 120, 200, 225), kChosen = IM_COL32(255, 185, 230, 255), kOnFloor = IM_COL32(240, 120, 200, 70);
constexpr ImU32 kLive = IM_COL32(120, 235, 255, 255), kLiveKept = IM_COL32(120, 235, 255, 170);

std::string NameOf(const Device& d) {
  if (const std::string& own = TheNames().Of(d.serial); !own.empty()) return own;
  std::string kind = d.role == "hmd" ? "Headset" : d.role == "controller" ? "Controller" : "Tracker";
  if (d.hand == "left_hand") kind += " (left)";
  else if (d.hand == "right_hand") kind += " (right)";
  return kind;
}

bool Usable(const Device& d) { return d.valid && d.connected && d.role != "hmd"; }

const Device* Find(const State& s, const std::string& serial) {
  for (const auto& d : s.devices)
    if (d.serial == serial) return &d;
  return nullptr;
}

bool Wide(const char* label, float width) { return ImGui::Button(label, ImVec2(width, ImGui::GetFrameHeight() * 1.25f)); }

void Tip(const char* text) {
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", text);
}

// What the pen did, for ears in a headset: one high note down, two notes up, a low one when
// nothing was kept. Off its own thread: Beep waits for the note to end.
void Sound(Tracer::Event event) {
#ifdef _WIN32
  static const bool quiet = std::getenv("OPENHOUSE_OVERLAY_SNAPSHOT") != nullptr;  // a test run
  if (quiet) return;
  std::thread([event] {
    if (event == Tracer::Event::Down) {
      Beep(1175, 70);
    } else if (event == Tracer::Event::Up) {
      Beep(880, 60);
      Sleep(50);
      Beep(880, 60);
    } else {
      Beep(440, 120);
    }
  }).detach();
#else
  (void)event;
#endif
}
}  // namespace

TraceMode& TheTrace() {
  static TraceMode trace;
  return trace;
}

const Device* TraceMode::Chosen(const State& s) const {
  const Device* right = nullptr;
  const Device* any = nullptr;
  for (const auto& d : s.devices) {
    if (!Usable(d)) continue;
    if (d.serial == with_) return &d;
    if (!right && d.role == "controller" && d.hand == "right_hand") right = &d;
    if (!any) any = &d;
  }
  return right ? right : any;
}

bool TraceMode::TriggerFor(const Device* d) const {
  return readable_ && d && d->role == "controller" && (d->hand == "left_hand" || d->hand == "right_hand");
}

void TraceMode::Poll(bool connected, const State& s) {
  // OPENHOUSE_OVERLAY_TRACE=<serial>[:<seconds>] (testing against the stand-in driver): trace
  // mode on from the first state, holding still; after that many seconds what "Save outline"
  // and "Make a block from it" do.
  if (!fromEnvironment_ && connected) {
    fromEnvironment_ = true;
    if (const char* text = std::getenv("OPENHOUSE_OVERLAY_TRACE")) {
      const std::string spec = text;
      const auto colon = spec.rfind(':');
      // OPENHOUSE_OVERLAY_TRACE_PEN=trigger: with the trigger as the pen, as chosen in the panel.
      const char* pen = std::getenv("OPENHOUSE_OVERLAY_TRACE_PEN");
      tracer_.Start(spec.substr(0, colon), pen && std::string(pen) == "trigger" ? Tracer::Pen::Trigger : Tracer::Pen::HoldStill);
      if (colon != std::string::npos) saveAfter_ = std::atof(spec.c_str() + colon + 1);
    }
  }
  if (tracer_.On() && tracer_.PenKind() == Tracer::Pen::Trigger && !readable_) {
    tracer_.HoldStillInstead();  // SteamVR's input isn't there (any more)
    noTrigger_ = true;
  }
  if (!tracer_.On() || !connected || s.time == lastState_) return;  // off, or nothing new from the driver
  lastState_ = s.time;
  RoomPlan& plan = ThePlan();
  plan.ChooseAnchors(s);
  const PlanFrame frame = plan.Frame(s);
  if (!frame.valid) return;
  if (saveFrom_ < 0) saveFrom_ = s.time;
  if (saveAfter_ > 0 && s.time - saveFrom_ >= saveAfter_) {
    saveAfter_ = 0;
    if (Save()) MakeBlock(plan.outlines.back(), frame);
    return;
  }
  const Device* d = Find(s, tracer_.Serial());
  tracked_ = d && d->valid && d->connected && d->state == "tracking";
  hand_ = d && d->role == "controller" ? d->hand : std::string();
  const bool held = hand_ == "left_hand" ? left_ : hand_ == "right_hand" && right_;
  const Tracer::Event event = tracer_.Feed(s.time, tracked_ ? frame.ToAnchor(d->p) : Vec3{}, tracked_, held);
  if (event == Tracer::Event::None) return;
  Sound(event);
  buzz_ += event == Tracer::Event::Down ? 1 : 2;
}

bool TraceMode::Save() {
  RoomPlan& plan = ThePlan();
  Outline o;
  o.strokes = tracer_.Take();
  if (o.strokes.empty()) return false;
  o.name = "Outline " + std::to_string(plan.outlines.size() + 1);
  o.SetPivot();
  plan.outlines.push_back(std::move(o));
  plan.selectedOutline = int(plan.outlines.size()) - 1;
  plan.showOutlines = true;
  return true;
}

bool TraceMode::MakeBlock(const Outline& o, const PlanFrame& frame) {
  const Footprint fit = Fit(o);
  if (!fit.valid) return false;
  RoomPlan& plan = ThePlan();
  Block b;
  b.name = o.name;
  b.x = fit.x;
  b.z = fit.z;
  b.yawDeg = fit.yawDeg;
  b.w = std::max(0.05, fit.w);
  b.d = std::max(0.05, fit.d);
  b.bottom = 0;  // from the floor up to the outline's highest point
  b.h = std::clamp(frame.origin[1] + fit.high - frame.floorY, 0.05, 4.0);
  plan.blocks.push_back(std::move(b));
  plan.selected = int(plan.blocks.size()) - 1;
  plan.showBlocks = true;
  return true;
}

bool TraceMode::Panel(const State& s, const PlanFrame& frame, const std::string& towardName) {
  RoomPlan& plan = ThePlan();
  bool changed = false;
  ImGui::SeparatorText("Outlines");
  const float full = ImGui::GetContentRegionAvail().x;
  const float half = (full - ImGui::GetStyle().ItemSpacing.x) / 2;
  const float field = ImGui::GetFontSize() * 11;

  if (tracer_.On()) {
    const Device* d = Find(s, tracer_.Serial());
    const bool trigger = tracer_.PenKind() == Tracer::Pen::Trigger;
    ImGui::TextColored(kGood, "Tracing with %s", d ? NameOf(*d).c_str() : tracer_.Serial().c_str());
    if (noTrigger_) ImGui::TextColored(kWarn, "The trigger can't be read (SteamVR's input): holding still instead");
    ImGui::TextWrapped("%s", trigger ? "Hold the trigger and follow a contour with that hand; let go to lift the pen. In VR close SteamVR's dashboard first: "
                                       "while it is open the trigger is its pointer. Save here when you are done."
                                     : "Hold that hand still for a second where a contour starts (one beep), follow the contour, hold still again "
                                       "to lift the pen (two beeps).");
    if (!tracked_) ImGui::TextColored(kWarn, "Not tracked right now");
    else if (tracer_.Moving()) ImGui::TextColored(kGood, "Pen down: %.2f m", tracer_.CurrentLength());
    else if (tracer_.Down()) ImGui::TextColored(kGood, "Pen down: follow the contour");
    else ImGui::TextDisabled("%s", trigger ? "Pen up" : "Pen up: hold still to start");
    const int strokes = int(tracer_.Strokes().size());
    ImGui::Text("%d %s kept, %.2f m", strokes, strokes == 1 ? "stroke" : "strokes", tracer_.Drawn() - tracer_.CurrentLength());
    ImGui::BeginDisabled(strokes == 0);
    if (Wide("Save outline", half)) changed |= Save();
    Tip("Keeps the strokes as an outline on the map. A stroke still under way is dropped");
    ImGui::SameLine();
    if (Wide("Undo stroke", half)) tracer_.RemoveLastStroke();
    ImGui::EndDisabled();
    if (tracer_.On() && Wide("Cancel", full)) tracer_.Stop();
    return changed;
  }

  changed |= ImGui::Checkbox("Show them on the map", &plan.showOutlines);
  for (int i = 0; i < int(plan.outlines.size()); ++i) {
    ImGui::PushID(i);
    if (ImGui::Selectable(plan.outlines[size_t(i)].name.c_str(), plan.selectedOutline == i)) plan.selectedOutline = plan.selectedOutline == i ? -1 : i;
    ImGui::PopID();
  }

  // What traces, and what its pen is.
  const Device* with = Chosen(s);
  ImGui::SetNextItemWidth(field);
  if (ImGui::BeginCombo("Traced with", with ? NameOf(*with).c_str() : "No device")) {
    for (const auto& d : s.devices)
      if (Usable(d) && ImGui::Selectable((NameOf(d) + "##" + d.serial).c_str(), &d == with)) with_ = d.serial;
    ImGui::EndCombo();
  }
  const bool trigger = TriggerFor(with);
  ImGui::SetNextItemWidth(field);
  if (ImGui::BeginCombo("Pen", trigger && !holdStill_ ? "The trigger" : "Holding still")) {
    ImGui::BeginDisabled(!trigger);
    if (ImGui::Selectable("The trigger", trigger && !holdStill_)) holdStill_ = false;
    ImGui::EndDisabled();
    if (ImGui::Selectable("Holding still", !trigger || holdStill_)) holdStill_ = true;
    ImGui::EndCombo();
  }
  Tip(trigger ? "The trigger: the pen is down while it is held. Holding still: down where the hand rests for a second, up where it rests again"
              : "No trigger to read (a tracker, or SteamVR isn't running): the pen goes down where the hand rests for a second, up where it rests again");
  ImGui::BeginDisabled(!with || !frame.valid);
  if (Wide("Trace an outline", half)) {
    tracer_.Start(with->serial, trigger && !holdStill_ ? Tracer::Pen::Trigger : Tracer::Pen::HoldStill);
    noTrigger_ = false;
    lastState_ = -1;
    tracked_ = false;
    hand_.clear();
    buzz_ = 0;
  }
  ImGui::EndDisabled();
  Tip("Follow a piece of furniture's contour with that device in the hand: the line is kept on the map");
  ImGui::SameLine();
  const bool chosen = plan.selectedOutline >= 0 && plan.selectedOutline < int(plan.outlines.size());
  ImGui::BeginDisabled(!chosen);
  if (Wide("Remove##outline", half)) {
    plan.outlines.erase(plan.outlines.begin() + plan.selectedOutline);
    plan.selectedOutline = -1;
    nameFor_ = -2;
    return true;
  }
  ImGui::EndDisabled();
  if (!chosen) return changed;

  // The chosen outline: its name, and where it is: fitted to the room by hand.
  Outline& o = plan.outlines[size_t(plan.selectedOutline)];
  ImGui::Spacing();
  if (nameFor_ != plan.selectedOutline) {
    nameFor_ = plan.selectedOutline;
    std::snprintf(name_, sizeof name_, "%s", o.name.c_str());
  }
  ImGui::SetNextItemWidth(field);
  ImGui::InputTextWithHint("Name##outline", "e.g. Bed", name_, sizeof name_);
  if (ImGui::IsItemDeactivatedAfterEdit()) {
    o.name = name_[0] ? name_ : "Outline";
    changed = true;
  }
  // Dragged left and right; the map follows while dragging, saved when let go.
  const auto drag = [&](const char* label, double* value, double low, double high, float speed, const char* format, const char* tip) {
    float v = float(*value);
    ImGui::SetNextItemWidth(field);
    if (ImGui::DragFloat(label, &v, speed, float(low), float(high), format, ImGuiSliderFlags_AlwaysClamp)) *value = v;
    if (ImGui::IsItemDeactivatedAfterEdit()) changed = true;
    Tip(tip);
  };
  drag(("Toward " + towardName + "##outline").c_str(), &o.z, -20, 20, 0.01f, "%+.2f m", "Moved from where it was traced, along the line between the two base stations the plan hangs on");
  drag("Sideways##outline", &o.x, -20, 20, 0.01f, "%+.2f m", "Moved from where it was traced, across that line");
  drag("Up##outline", &o.up, -4, 4, 0.01f, "%+.2f m", "Raised or lowered from where it was traced");
  drag("Turned##outline", &o.yawDeg, -180, 180, 1.f, "%+.0f deg", "About its own middle, around the vertical");
  if (o.x != 0 || o.z != 0 || o.up != 0 || o.yawDeg != 0) {
    if (ImGui::Button("Back where it was traced")) {
      o.x = o.z = o.up = o.yawDeg = 0;
      changed = true;
    }
  }
  if (Wide("Make a block from it", full)) changed |= MakeBlock(o, frame);
  Tip("A block as wide and deep as the outline, turned as it runs, from the floor up to its highest point. Set it right under Blocks");
  if (!frame.floorKnown) ImGui::TextColored(kWarn, "Set the floor first: a block's height is measured from it");
  return changed;
}

void TraceMode::Draw(ImDrawList* draw, const MapView& view, const PlanFrame& frame) const {
  if (!frame.valid) return;
  const RoomPlan& plan = ThePlan();
  static std::vector<ImVec2> line;  // one buffer for every stroke of every frame
  const auto flush = [&](ImU32 color, float width) {
    if (line.size() >= 2) draw->AddPolyline(line.data(), int(line.size()), color, ImDrawFlags_None, width);
    line.clear();
  };
  const auto stroke3 = [&](const Stroke& stroke, const Outline::Placement* placed, bool onFloor, ImU32 color, float width) {
    line.clear();
    for (const auto& traced : stroke) {
      Vec3 world = frame.FromAnchor(placed ? placed->Of(traced) : traced);
      if (onFloor) world[1] = frame.floorY;
      ImVec2 at;
      if (view.Project(world, &at)) line.push_back(at);
      else flush(color, width);  // behind the camera: the line breaks there
    }
    flush(color, width);
  };
  if (plan.showOutlines) {
    for (size_t i = 0; i < plan.outlines.size(); ++i) {
      const Outline& o = plan.outlines[i];
      const Outline::Placement placed = o.Placed();
      const bool chosen = int(i) == plan.selectedOutline;
      for (const auto& stroke : o.strokes) {
        stroke3(stroke, &placed, true, kOnFloor, 1.f);  // straight under it on the floor: where it stands
        stroke3(stroke, &placed, false, chosen ? kChosen : kLine, chosen ? 3.f : 2.f);
      }
      ImVec2 at;
      // Its name where it starts: a block made from it has its own name over its middle.
      if (!o.strokes.empty() && !o.strokes[0].empty() && view.Project(frame.FromAnchor(placed.Of(o.strokes[0][0])), &at))
        draw->AddText({at.x + 6, at.y - ImGui::GetFontSize() - 2}, chosen ? kChosen : kLine, o.name.c_str());
    }
  }
  if (!tracer_.On()) return;
  for (const auto& stroke : tracer_.Strokes()) stroke3(stroke, nullptr, false, kLiveKept, 2.f);
  stroke3(tracer_.Current(), nullptr, false, kLive, 3.f);
  ImVec2 pen;
  if (tracer_.HaveAt() && view.Project(frame.FromAnchor(tracer_.At()), &pen)) {
    if (tracer_.Down()) draw->AddCircleFilled(pen, 6.f, kLive);
    draw->AddCircle(pen, 11.f, kLive, 0, 2.f);
  }
}

}  // namespace openhouse::viewer
