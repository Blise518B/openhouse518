// 518: see track_log.hpp.
#include "track_log.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>

namespace openhouse::viewer {
namespace {
using json = nlohmann::json;
using Quat = std::array<double, 4>;

double Rounded(double v, double perUnit) { return std::round(v * perUnit) / perUnit; }

Quat Times(const Quat& a, const Quat& b) {  // w x y z
  return {a[0] * b[0] - a[1] * b[1] - a[2] * b[2] - a[3] * b[3], a[0] * b[1] + a[1] * b[0] + a[2] * b[3] - a[3] * b[2],
          a[0] * b[2] - a[1] * b[3] + a[2] * b[0] + a[3] * b[1], a[0] * b[3] + a[1] * b[2] - a[2] * b[1] + a[3] * b[0]};
}

std::filesystem::path FromUtf8(const std::string& text) { return std::filesystem::path(std::u8string(text.begin(), text.end())); }
}  // namespace

std::array<double, 4> TurnedAboutUp(double yaw, const std::array<double, 4>& q) {
  return Times({std::cos(yaw / 2), 0, std::sin(yaw / 2), 0}, q);
}

int TrackSession::BaseIndex(const std::string& serial) {
  for (std::size_t i = 0; i < bases.size(); ++i)
    if (bases[i] == serial) return int(i);
  bases.push_back(serial);
  return int(bases.size()) - 1;
}

json TrackSession::ToJson() const {
  json j;
  j["format"] = 1;
  j["start"] = Rounded(start, 100);
  j["end"] = Rounded(end, 100);
  j["cell"] = kCell;
  j["anchors"] = json::array({anchorA, anchorB});
  j["bases"] = bases;
  json all = json::object();
  for (const auto& [serial, d] : devices) {
    json losses = json::array();
    for (const auto& l : d.losses) {
      json light = json::array();
      for (const auto& [base, sensors] : l.light) {
        light.push_back(base);
        light.push_back(Rounded(sensors, 10));
      }
      losses.push_back(json::array({Rounded(l.start, 100), Rounded(l.seconds, 100), l.lost ? 1 : 0, Rounded(l.p[0], 1000), Rounded(l.p[1], 1000),
                                    Rounded(l.p[2], 1000), Rounded(l.q[0], 10000), Rounded(l.q[1], 10000), Rounded(l.q[2], 10000),
                                    Rounded(l.q[3], 10000), l.primary, std::move(light)}));
    }
    json handovers = json::array();
    for (const auto& h : d.handovers)
      handovers.push_back(json::array({Rounded(h.t, 100), h.base, h.replaced, Rounded(h.waited, 100), h.main ? 1 : 0, h.mainOnly ? 1 : 0, h.afterLoss ? 1 : 0}));
    json cells = json::array();
    for (const auto& [key, c] : d.cells) {
      json row = json::array({CellX(key), CellZ(key), Rounded(c.tracked, 100), Rounded(c.hidden, 100)});
      for (const float lit : c.lit) row.push_back(Rounded(lit, 100));
      cells.push_back(std::move(row));
    }
    all[serial] = {{"tracked", Rounded(d.tracked, 100)}, {"hidden", Rounded(d.hidden, 100)}, {"waiting", Rounded(d.waiting, 100)},
                   {"losses", std::move(losses)}, {"handovers", std::move(handovers)}, {"cells", std::move(cells)}};
  }
  j["devices"] = std::move(all);
  json lines = json::array();
  for (const auto& n : notes) lines.push_back(json::array({Rounded(n.t, 100), n.serial, n.text}));
  j["notes"] = std::move(lines);
  return j;
}

bool TrackSession::FromJson(const json& j) {
  *this = TrackSession();
  if (!j.is_object() || j.value("format", 0) != 1 || !j.contains("devices") || !j["devices"].is_object()) return false;
  const auto number = [](const json& v) { return v.is_number() ? v.get<double>() : 0.0; };
  start = number(j.value("start", json()));
  end = number(j.value("end", json()));
  if (const auto a = j.find("anchors"); a != j.end() && a->is_array() && a->size() == 2 && (*a)[0].is_string() && (*a)[1].is_string()) {
    anchorA = (*a)[0].get<std::string>();
    anchorB = (*a)[1].get<std::string>();
  }
  if (const auto b = j.find("bases"); b != j.end() && b->is_array())
    for (const auto& serial : *b) bases.push_back(serial.is_string() ? serial.get<std::string>() : std::string());
  for (const auto& [serial, d] : j["devices"].items()) {
    if (!d.is_object()) continue;
    TrackDevice device;
    device.tracked = number(d.value("tracked", json()));
    device.hidden = number(d.value("hidden", json()));
    device.waiting = number(d.value("waiting", json()));
    if (const auto handovers = d.find("handovers"); handovers != d.end() && handovers->is_array())
      for (const auto& row : *handovers) {
        if (!row.is_array() || row.size() < 7) continue;
        Handover h;
        h.t = number(row[0]);
        h.base = int(number(row[1]));
        h.replaced = int(number(row[2]));
        h.waited = float(number(row[3]));
        h.main = number(row[4]) != 0;
        h.mainOnly = number(row[5]) != 0;
        h.afterLoss = number(row[6]) != 0;
        device.handovers.push_back(h);
      }
    if (const auto losses = d.find("losses"); losses != d.end() && losses->is_array())
      for (const auto& row : *losses) {
        if (!row.is_array() || row.size() < 12) continue;
        Loss l;
        l.start = number(row[0]);
        l.seconds = number(row[1]);
        l.lost = number(row[2]) != 0;
        l.p = {number(row[3]), number(row[4]), number(row[5])};
        l.q = {number(row[6]), number(row[7]), number(row[8]), number(row[9])};
        l.primary = int(number(row[10]));
        if (row[11].is_array())
          for (std::size_t i = 0; i + 1 < row[11].size(); i += 2) l.light.emplace_back(int(number(row[11][i])), float(number(row[11][i + 1])));
        device.losses.push_back(std::move(l));
      }
    if (const auto cells = d.find("cells"); cells != d.end() && cells->is_array())
      for (const auto& row : *cells) {
        if (!row.is_array() || row.size() < 4) continue;
        TrackCell c;
        c.tracked = float(number(row[2]));
        c.hidden = float(number(row[3]));
        for (std::size_t i = 4; i < row.size(); ++i) c.lit.push_back(float(number(row[i])));
        device.cells[CellKey(int(number(row[0])), int(number(row[1])))] = std::move(c);
      }
    devices[serial] = std::move(device);
  }
  if (const auto lines = j.find("notes"); lines != j.end() && lines->is_array())
    for (const auto& row : *lines)
      if (row.is_array() && row.size() >= 3 && row[1].is_string() && row[2].is_string())
        notes.push_back({number(row[0]), row[1].get<std::string>(), row[2].get<std::string>()});
  return true;
}

bool TrackSession::Save(const std::string& path) const {
  const std::filesystem::path file = FromUtf8(path);
  std::error_code ec;
  std::filesystem::create_directories(file.parent_path(), ec);
  std::filesystem::path beside = file;
  beside += ".new";
  {
    std::ofstream out(beside, std::ios::binary | std::ios::trunc);
    out << ToJson().dump() << "\n";
    if (!out) return false;
  }
  std::filesystem::rename(beside, file, ec);
  if (ec) {  // the other window is reading it: next time
    std::filesystem::remove(beside, ec);
    return false;
  }
  return true;
}

bool TrackSession::Load(const std::string& path) {
  std::ifstream in(FromUtf8(path), std::ios::binary);
  if (!in) return false;
  return FromJson(json::parse(in, nullptr, false));
}

bool TrackRecorder::Note(double unix, bool warning, const std::string& serial, const std::string& text) {
  static const char* const kWords[] = {"REACQUIRED", "reacquiring", "switching to base", "room reset", "Resetting tracking", "rejected in a row"};
  bool keep = warning;
  for (const char* word : kWords) keep = keep || text.find(word) != std::string::npos;
  if (!keep || session.notes.size() >= kMaxNotes) return false;
  const std::size_t hash = std::hash<std::string>{}(std::to_string(std::llround(unix * 10)) + serial + text);
  if (std::find(noted_.begin(), noted_.end(), hash) != noted_.end()) return false;
  noted_.push_back(hash);
  session.notes.push_back({unix, serial, text});
  dirty_ = true;
  return true;
}

bool TrackRecorder::Feed(const State& s, const PlanFrame& frame, const std::string& anchorA, const std::string& anchorB, double unixNow) {
  if (!frame.valid) return false;
  if (session.start == 0) {
    session.start = unixNow;
    session.anchorA = anchorA;
    session.anchorB = anchorB;
  }
  if (session.anchorA != anchorA || session.anchorB != anchorB) return false;  // its places hang on other base stations
  session.end = unixNow;
  for (const auto& d : s.devices) {
    Live& live = live_[d.serial];
    const double step = live.time < 0 ? 0 : s.time - live.time;
    live.time = s.time;
    if (!d.connected || !d.enabled) {  // switched off: not a loss, and coming back is not one either
      live.open = -1;
      live.everTracked = false;
      live.light.clear();
      live.haveBases = live.wasTracking = false;
      live.litSince.clear();
      continue;
    }
    const double counted = step > 0 && step <= kGap ? step : 0;
    TrackDevice& device = session.devices[d.serial];
    const bool trackingNow = d.valid && d.state == "tracking";

    // Its four base stations against the state before: who took a place, from whom, after how long in its light.
    std::vector<int> bases;
    for (const auto& serial : d.bases) bases.push_back(session.BaseIndex(serial));
    const int main = d.primary.empty() ? -1 : session.BaseIndex(d.primary);
    const auto has = [](const std::vector<int>& set, int base) { return std::find(set.begin(), set.end(), base) != set.end(); };
    if (live.haveBases) {
      int left = -1;
      for (const int base : live.bases)
        if (!has(bases, base)) left = base;
      const auto add = [&](Handover h) {
        h.t = unixNow;
        h.afterLoss = !live.wasTracking;
        if (device.handovers.size() < kMaxHandovers) device.handovers.push_back(h);
        dirty_ = true;
      };
      for (const int base : bases) {
        if (has(live.bases, base)) continue;
        Handover h;
        h.base = base;
        h.replaced = left;
        if (const auto since = live.litSince.find(base); since != live.litSince.end()) h.waited = float(std::max(0.0, s.time - since->second));
        h.main = base == main;
        add(h);
      }
      if (main >= 0 && main != live.main && has(live.bases, main)) {
        Handover h;
        h.base = main;
        h.replaced = live.main;
        h.main = h.mainOnly = true;
        add(h);
      }
    }
    // Since when each base station without a place lights it; and the time one waits while a place gives no light.
    bool waits = false, dark = false;
    std::vector<int> lit;
    for (const auto& c : d.coverage)
      if (c.frames > 0 && c.sensors >= 3) lit.push_back(session.BaseIndex(c.base));
    for (const int base : lit)
      if (!has(bases, base)) {
        live.litSince.emplace(base, s.time);
        waits = true;
      }
    for (auto it = live.litSince.begin(); it != live.litSince.end();) it = has(lit, it->first) && !has(bases, it->first) ? std::next(it) : live.litSince.erase(it);
    for (const int base : bases) dark |= !has(lit, base);
    if (trackingNow && waits && dark) device.waiting += counted;
    live.bases = std::move(bases);
    live.main = main;
    live.haveBases = true;
    live.wasTracking = trackingNow;

    if (trackingNow) {
      live.open = -1;
      live.everTracked = true;
      live.p = frame.ToAnchor(d.p);
      live.q = TurnedAboutUp(-frame.yaw, d.q);
      live.primary = d.primary.empty() ? -1 : session.BaseIndex(d.primary);
      TrackCell& cell = device.cells[TrackSession::CellAt(live.p)];
      std::vector<std::pair<int, float>> light;
      for (const auto& c : d.coverage) {
        if (c.frames <= 0 || c.sensors <= 0) continue;
        const int base = session.BaseIndex(c.base);
        light.emplace_back(base, float(c.sensors));
        if (c.sensors < 3) continue;  // a base station counts as seeing it from three sensors
        if (cell.lit.size() <= std::size_t(base)) cell.lit.resize(std::size_t(base) + 1, 0.f);
        cell.lit[std::size_t(base)] += float(counted);
      }
      cell.tracked += float(counted);
      device.tracked += counted;
      // The front stays the newest note that is a second old: what a loss starting now is told.
      live.light.emplace_back(s.time, std::move(light));
      while (live.light.size() > 1 && live.light[1].first <= s.time - kLightBefore) live.light.pop_front();
      if (counted > 0) dirty_ = true;
      continue;
    }
    if (!live.everTracked) continue;  // finding its place at the start: nothing was lost
    if (live.open < 0 && device.losses.size() < kMaxLosses) {
      Loss loss;
      loss.start = unixNow;
      loss.p = live.p;
      loss.q = live.q;
      loss.primary = live.primary;
      if (!live.light.empty()) loss.light = live.light.front().second;
      device.losses.push_back(std::move(loss));
      live.open = int(device.losses.size()) - 1;
    }
    if (live.open >= 0) {
      Loss& loss = device.losses[std::size_t(live.open)];
      loss.seconds += counted;
      loss.lost |= d.state == "lost";
    }
    device.cells[TrackSession::CellAt(live.p)].hidden += float(counted);
    device.hidden += counted;
    dirty_ = true;
  }
  return true;
}

}  // namespace openhouse::viewer
