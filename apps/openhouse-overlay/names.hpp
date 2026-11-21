// 518: the names the user gives devices and base stations ("Left foot", "Window high"), shown
// in place of "Tracker" and "Channel 3" wherever the overlay names one. They are the overlay's
// own (overlay.json, "names": {serial: name}); the driver knows nothing of them.
#pragma once
#include <cstdint>
#include <map>
#include <string>

namespace openhouse::viewer {

class Names {
 public:
  static constexpr std::size_t kMaxLength = 40;  // bytes

  // The user's name for a device or base station ("LHR-...", "LHB-..."); "" when it has none.
  const std::string& Of(const std::string& serial) const;
  // Trimmed and cut to kMaxLength; "" takes the name away. True when something changed.
  bool Set(const std::string& serial, std::string name);
  const std::map<std::string, std::string>& All() const { return names_; }
  void Replace(std::map<std::string, std::string> names);

 private:
  std::map<std::string, std::string> names_;
};

// The one set every page reads.
Names& TheNames();

// Names this PC's other 518 tools already hold, for serials that have none yet: base stations
// from Space Calibrator 518 (%APPDATA%\space-calibrator\base_stations.json, "stations"), devices
// from SpiderPair (%APPDATA%\SpiderPair\state.json, "devices" nicknames). Missing files are
// nothing to import. Returns how many names it added.
int ImportLocalNames(Names* names);

}  // namespace openhouse::viewer
