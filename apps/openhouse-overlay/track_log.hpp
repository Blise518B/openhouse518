// 518: the tracking record: how each device was tracked over a session, to look at afterwards
// and to place the base stations by.
//
// Two things are kept per device, from the driver's telemetry as it arrives:
// - Every loss of tracking: where the device was and how it was turned when it was last
//   tracked, how long it stayed hidden, which base stations it had and how much light each
//   gave it a second before.
// - A map of the floor in cells: how long the device was tracked in each, how long hidden, and
//   for how long each base station lit it there. That is each station's real coverage, and
//   where the dead zones are.
//
// And how the driver moves a device from one base station to another:
// - Every hand-over: a base station taking one of the device's four places, which one it took
//   it from, and how long it had been lighting the device before it got the place. That wait is
//   the delay of the switch.
// - The driver's own warnings and what it says about reacquiring, as it logs them.
//
// Places are in the room plan's frame (room_plan.hpp, hung on two base stations) with heights
// from anchor A, as traced outlines are: a room reset moves nothing. A session is one file in
// the settings folder's "tracking"; one process records (the dashboard overlay, when both
// windows run), the other reads its file.
//
// Nothing here knows ImGui or OpenVR (track_log_test.cpp runs it alone).
#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "room_plan.hpp"
#include "telemetry_client.hpp"

namespace openhouse::viewer {

struct Loss {
  double start = 0;    // unix time
  double seconds = 0;  // until it tracked again (still growing while it is hidden)
  bool lost = false;   // the driver gave it up ("lost"); false: only briefly hidden
  Vec3 p{};                           // where it was last tracked: x, height above anchor A, z
  std::array<double, 4> q{1, 0, 0, 0};  // how it was turned there, in the plan's frame (w x y z)
  int primary = -1;                   // its main base station (an index into the session's bases)
  std::vector<std::pair<int, float>> light;  // a second before: base station, sensors it lit
};

// q turned about the vertical by yaw (rad): between the room's frame and the plan's.
std::array<double, 4> TurnedAboutUp(double yaw, const std::array<double, 4>& q);

// A base station taking one of a device's four places (the driver's filter), or becoming its main one.
struct Handover {
  double t = 0;             // unix time
  int base = -1;            // an index into the session's bases
  int replaced = -1;        // the one that left as it came; -1: a free place (or, for `mainOnly`, the main one before)
  float waited = 0;         // s it had lit the device (3 sensors or more) without a place: the switch's delay
  bool main = false;        // it is the device's main base station now
  bool mainOnly = false;    // it had a place already and only became the main one
  bool afterLoss = false;   // the device was not tracking just before: a reacquisition, not a hand-over under way
};

// A line of the driver's log worth keeping with the session.
struct DriverNote {
  double t = 0;  // unix time
  std::string serial, text;
};

struct TrackCell {
  float tracked = 0, hidden = 0;  // s
  std::vector<float> lit;         // s per base station (the session's order) with 3 sensors or more in its light
};

struct TrackDevice {
  double tracked = 0, hidden = 0;  // s over the session
  double waiting = 0;  // s tracked while a base station lit it without a place and one of its four gave it no light
  std::vector<Handover> handovers;
  std::vector<Loss> losses;
  std::unordered_map<int64_t, TrackCell> cells;  // by CellKey
};

struct TrackSession {
  static constexpr double kCell = 0.25;  // m

  double start = 0, end = 0;  // unix time
  std::string anchorA, anchorB;      // the base stations the places hang on
  std::vector<std::string> bases;    // serials; a station's index never changes within a session
  std::map<std::string, TrackDevice> devices;  // by serial
  std::vector<DriverNote> notes;

  static int64_t CellKey(int ix, int iz) { return (int64_t(ix) << 32) | uint32_t(iz); }
  static int CellX(int64_t key) { return int(key >> 32); }
  static int CellZ(int64_t key) { return int(int32_t(uint32_t(key))); }
  static int64_t CellAt(const Vec3& p) { return CellKey(int(std::floor(p[0] / kCell)), int(std::floor(p[2] / kCell))); }
  int BaseIndex(const std::string& serial);  // added if new

  nlohmann::json ToJson() const;
  bool FromJson(const nlohmann::json& j);
  bool Save(const std::string& path) const;  // beside and renamed: a reader never sees half a file
  bool Load(const std::string& path);
};

// The driver's states in, a session out.
class TrackRecorder {
 public:
  static constexpr double kGap = 0.25;         // s: more than this between two states is not counted
  static constexpr double kLightBefore = 1.0;  // s before a loss: the light that is noted for it
  static constexpr std::size_t kMaxLosses = 4000;  // per device
  static constexpr std::size_t kMaxHandovers = 4000;  // per device
  static constexpr std::size_t kMaxNotes = 3000;

  TrackSession session;

  // One state of the driver. frame: the plan's, of this state; unixNow: the wall clock.
  // False: not recorded (the plan's frame isn't there yet).
  bool Feed(const State& s, const PlanFrame& frame, const std::string& anchorA, const std::string& anchorB, double unixNow);
  // A line of the driver's log, if it is one to keep: a warning or an error, or what the driver
  // says about reacquiring, switching or relearning base stations. unix: when it was logged.
  // The same line twice (the driver resends its backlog to a client that reconnects) counts once.
  bool Note(double unix, bool warning, const std::string& serial, const std::string& text);
  bool Dirty() const { return dirty_; }  // something was recorded since the last Saved()
  void Saved() { dirty_ = false; }

 private:
  struct Live {  // one device as it was in the state before
    double time = -1;
    bool everTracked = false;
    int open = -1;  // the loss still growing
    Vec3 p{};
    std::array<double, 4> q{1, 0, 0, 0};
    int primary = -1;
    std::deque<std::pair<double, std::vector<std::pair<int, float>>>> light;  // the last second's
    bool haveBases = false, wasTracking = false;
    std::vector<int> bases;            // its four in the state before
    int main = -1;
    std::map<int, double> litSince;    // a base station without a place: since when it lights the device
  };
  std::vector<std::size_t> noted_;  // hashes of the notes kept
  std::map<std::string, Live> live_;
  bool dirty_ = false;
};

}  // namespace openhouse::viewer
