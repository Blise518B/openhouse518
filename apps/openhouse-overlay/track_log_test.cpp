// 518: the tracking record's own test (track_log.hpp): what a loss notes, what the floor's cells
// count, what a device switched off or still finding its place doesn't cause, the session's file.
// No driver, no ImGui: `build-518.bat test`.
#include "track_log.hpp"

#include <nlohmann/json.hpp>

#include <cmath>
#include <cstdio>
#include <filesystem>

using namespace openhouse::viewer;

namespace {
int g_failed = 0;
constexpr double kPi = 3.14159265358979323846;

void Check(bool ok, const char* what) {
  if (!ok) { std::printf("FAILED: %s\n", what); ++g_failed; }
}

bool Near(double a, double b, double within) { return std::abs(a - b) <= within; }

// A driver sending 20 states a second: two base stations the plan hangs on, one tracker.
struct Driver {
  State state;
  RoomPlan plan;
  TrackRecorder recorder;
  double unix = 1800000000;

  Driver() {
    Base a, b;
    a.serial = "LHB-A"; a.placed = true; a.p = {0.5, 0.3, -0.2};
    b.serial = "LHB-B"; b.placed = true; b.p = {-2.0, 0.4, -4.0};
    state.bases = {a, b};
    plan.ChooseAnchors(state);
    Device d;
    d.serial = "LHR-T";
    d.connected = d.enabled = d.valid = true;
    d.state = "tracking";
    d.primary = "LHB-A";
    d.coverage = {{"LHB-A", 40, 6.0}, {"LHB-B", 40, 2.0}};
    state.devices = {d};
  }
  Device& Tracker() { return state.devices[0]; }
  bool Step(double seconds = 0.05) {
    state.time += seconds;
    unix += seconds;
    return recorder.Feed(state, plan.Frame(state), plan.AnchorA(), plan.AnchorB(), unix);
  }
  void Run(double seconds) {
    for (int i = 0; i < int(std::lround(seconds * 20)); ++i) Step();
  }
};

void Record() {
  Driver driver;
  Device& tracker = driver.Tracker();
  const PlanFrame frame = driver.plan.Frame(driver.state);
  // Two seconds tracked in one place, turned a quarter about the vertical.
  const Vec3 first = frame.FromAnchor({1.1, -0.5, 2.1});
  tracker.p = first;
  tracker.q = {std::cos(kPi / 4), 0, std::sin(kPi / 4), 0};
  driver.Run(2);
  TrackSession& session = driver.recorder.session;
  const TrackDevice* device = &session.devices["LHR-T"];
  Check(Near(device->tracked, 1.95, 0.01) && device->hidden == 0 && device->losses.empty(), "tracked time counts, from the second state on");
  const int64_t cell = TrackSession::CellAt({1.1, -0.5, 2.1});
  Check(TrackSession::CellX(cell) == 4 && TrackSession::CellZ(cell) == 8 && device->cells.count(cell) == 1, "in the cell of the floor it stands in");
  const int a = session.BaseIndex("LHB-A"), b = session.BaseIndex("LHB-B");
  const TrackCell& here = device->cells.at(cell);
  Check(Near(here.tracked, 1.95, 0.01) && here.lit.size() > size_t(a) && Near(here.lit[size_t(a)], 1.95, 0.01), "a base station lighting six sensors covers the cell");
  Check(here.lit.size() <= size_t(b) || here.lit[size_t(b)] == 0, "one lighting two does not");

  // Its light fades, then: half a second briefly hidden, a second given up, tracked again elsewhere.
  tracker.coverage = {{"LHB-A", 40, 1.0}};
  driver.Run(0.3);
  tracker.state = "coasting";
  tracker.p = frame.FromAnchor({1.4, -0.5, 2.3});  // the driver's guess while it is hidden: not where it was lost
  driver.Run(0.5);
  Check(device->losses.size() == 1 && !device->losses[0].lost && Near(device->losses[0].seconds, 0.5, 0.01), "leaving tracking opens a loss that grows");
  tracker.state = "lost";
  driver.Run(1.0);
  tracker.state = "tracking";
  tracker.p = frame.FromAnchor({-0.6, -0.5, 0.4});
  tracker.coverage = {{"LHB-A", 40, 6.0}, {"LHB-B", 40, 7.0}};
  driver.Run(1.0);
  Check(device->losses.size() == 1, "one loss, however its state changed while hidden");
  if (!device->losses.empty()) {
    const Loss& loss = device->losses[0];
    Check(loss.lost && Near(loss.seconds, 1.5, 0.01), "as long as it took, and marked as given up");
    Check(Near(loss.p[0], 1.1, 1e-6) && Near(loss.p[1], -0.5, 1e-6) && Near(loss.p[2], 2.1, 1e-6), "placed where it was last tracked");
    const auto turned = TurnedAboutUp(frame.yaw, loss.q);
    Check(Near(std::abs(turned[0] * tracker.q[0] + turned[2] * tracker.q[2]), 1, 1e-9), "turned as it was, kept in the plan's frame");
    Check(loss.primary == a && loss.light.size() == 2 && loss.light[0].first == a && Near(loss.light[0].second, 6, 1e-6), "with the light it had a second before, not the faded last");
    Check(Near(loss.start, 1800000000 + 2.0 + 0.3 + 0.05, 0.06), "and when");
  }
  Check(Near(device->cells.at(cell).hidden, 1.5, 0.01) && Near(device->hidden, 1.5, 0.01), "the hidden time counts for the cell it was lost in");
  const TrackCell& there = device->cells.at(TrackSession::CellAt({-0.6, -0.5, 0.4}));
  Check(there.lit.size() > size_t(b) && Near(there.lit[size_t(b)], 0.95, 0.06) && there.hidden == 0, "the other cell has its own light");
  Check(TrackSession::CellX(TrackSession::CellAt({-0.6, 0, 0.4})) == -3, "cells left of the anchor count down");

  // Switched off while hidden, switched on again and finding its place: no second loss.
  tracker.state = "coasting";
  driver.Run(0.2);
  tracker.connected = false;
  driver.Run(3);
  tracker.connected = true;
  tracker.state = "acquiring";
  driver.Run(2);
  Check(device->losses.size() == 2 && Near(device->losses[1].seconds, 0.2, 0.01), "a device switched off ends its loss there");
  Check(Near(device->hidden, 1.7, 0.02), "and finding its place after switching on is no loss");
  // The driver silent for a while: that time is nobody's.
  tracker.state = "tracking";
  driver.Run(0.5);
  const double before = device->tracked;
  driver.Step(5.0);
  Check(Near(device->tracked, before, 1e-9), "a gap between two states is not counted");
  Check(driver.recorder.Dirty(), "the recorder knows it has something to save");

  // The file.
  const std::string path = (std::filesystem::temp_directory_path() / "openhouse518-track-test.json").string();
  Check(session.Save(path), "a session is saved");
  TrackSession back;
  Check(back.Load(path), "and read again");
  std::filesystem::remove(path);
  Check(back.anchorA == "LHB-A" && back.anchorB == "LHB-B" && back.bases == session.bases && back.devices.count("LHR-T") == 1, "with its anchors and base stations");
  if (back.devices.count("LHR-T")) {
    const TrackDevice& read = back.devices["LHR-T"];
    Check(read.losses.size() == 2 && read.cells.size() == device->cells.size() && Near(read.tracked, device->tracked, 0.01), "its losses and cells");
    Check(read.losses[0].lost && Near(read.losses[0].seconds, 1.5, 0.01) && Near(read.losses[0].p[2], 2.1, 0.001) && read.losses[0].light.size() == 2 &&
              Near(read.losses[0].q[2], device->losses[0].q[2], 0.0001),
          "a loss as it was noted");
    Check(read.cells.count(cell) == 1 && Near(read.cells.at(cell).lit[size_t(a)], here.lit[size_t(a)], 0.01), "a cell as it was counted");
  }
  TrackSession broken;
  Check(!broken.FromJson(nlohmann::json()), "what is no session is refused");

  // Hand-overs: a base station that lights the tracker without a place, and gets one two seconds later.
  {
    Driver turn;
    Device& t = turn.Tracker();
    const PlanFrame f = turn.plan.Frame(turn.state);
    t.p = f.FromAnchor({0.3, -0.5, 0.3});
    t.bases = {"LHB-A", "LHB-B"};
    t.coverage = {{"LHB-A", 40, 6.0}, {"LHB-B", 40, 5.0}};
    turn.Run(1);
    const TrackDevice& d = turn.recorder.session.devices["LHR-T"];
    Check(d.handovers.empty() && d.waiting == 0, "the four it starts with are no hand-overs");
    t.coverage = {{"LHB-A", 40, 6.0}, {"LHB-C", 40, 7.0}};  // B goes dark, C lights it but has no place
    turn.Run(2);
    Check(d.handovers.empty() && Near(d.waiting, 2.0, 0.06), "a lit base station without a place, beside a dark one with: that time is counted as waiting");
    t.bases = {"LHB-A", "LHB-C"};
    turn.Run(1);
    Check(d.handovers.size() == 1, "it taking the place is a hand-over");
    if (d.handovers.size() == 1) {
      const Handover& h = d.handovers[0];
      TrackSession& session = turn.recorder.session;
      Check(h.base == session.BaseIndex("LHB-C") && h.replaced == session.BaseIndex("LHB-B") && Near(h.waited, 2.0, 0.06) && !h.main && !h.mainOnly && !h.afterLoss,
            "from whom, and after how long in its light");
    }
    Check(Near(d.waiting, 2.0, 0.06), "nothing waits once it has the place");
    t.primary = "LHB-C";
    turn.Run(0.5);
    Check(d.handovers.size() == 2 && d.handovers[1].mainOnly && d.handovers[1].main && d.handovers[1].replaced == turn.recorder.session.BaseIndex("LHB-A"),
          "becoming the main base station is noted as that");
    t.state = "lost";
    turn.Run(1);
    t.state = "tracking";
    t.bases = {"LHB-B"};
    t.primary = "LHB-B";
    t.coverage = {{"LHB-B", 40, 6.0}};
    turn.Run(0.5);
    Check(d.handovers.size() == 3 && d.handovers[2].afterLoss && d.handovers[2].main, "a base station taken up after a loss is a reacquisition, told apart");
    // The driver's own lines.
    TrackRecorder& r = turn.recorder;
    Check(r.Note(100, true, "LHR-T", "coasting -> lost") && !r.Note(100, true, "LHR-T", "coasting -> lost"), "a warning is kept, once");
    Check(r.Note(101, false, "LHR-T", "----- REACQUIRED base B distance 2.1m -----") && !r.Note(102, false, "", "light mode LH2 (room has 6 bases)"),
          "of the rest only what it says about switching");
    const std::string path = (std::filesystem::temp_directory_path() / "openhouse518-track-test2.json").string();
    TrackSession back;
    Check(r.session.Save(path) && back.Load(path), "hand-overs and notes are saved");
    std::filesystem::remove(path);
    Check(back.notes.size() == 2 && back.notes[0].text == "coasting -> lost" && back.devices["LHR-T"].handovers.size() == 3 &&
              Near(back.devices["LHR-T"].handovers[0].waited, 2.0, 0.06) && back.devices["LHR-T"].handovers[2].afterLoss && Near(back.devices["LHR-T"].waiting, 2.0, 0.06),
          "and read again as they were");
  }

  // Places hang on the plan's base stations: under others nothing is recorded.
  Check(!driver.recorder.Feed(driver.state, frame, "LHB-B", "LHB-A", driver.unix), "a plan hung on other base stations is not mixed in");
  Check(!driver.recorder.Feed(driver.state, PlanFrame(), "LHB-A", "LHB-B", driver.unix), "nor is anything recorded without the plan's frame");
}
}  // namespace

int main() {
  Record();
  std::printf(g_failed ? "%d checks failed\n" : "tracking record: all checks passed\n", g_failed);
  return g_failed ? 1 : 0;
}
