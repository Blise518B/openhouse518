// 518: see names.hpp.
#include "names.hpp"

#include <nlohmann/json.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace openhouse::viewer {
namespace {
using json = nlohmann::json;

std::string Trimmed(std::string text) {
  const auto blank = [](unsigned char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
  while (!text.empty() && blank(static_cast<unsigned char>(text.back()))) text.pop_back();
  std::size_t start = 0;
  while (start < text.size() && blank(static_cast<unsigned char>(text[start]))) ++start;
  text.erase(0, start);
  if (text.size() > Names::kMaxLength) {
    // Cut between characters, not inside a UTF-8 sequence.
    std::size_t end = Names::kMaxLength;
    while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) --end;
    text.resize(end);
  }
  return text;
}

json ReadJson(const std::filesystem::path& path) {
  std::ifstream in(path);
  if (!in) return json();
  return json::parse(in, nullptr, false);
}
}  // namespace

const std::string& Names::Of(const std::string& serial) const {
  static const std::string none;
  const auto it = names_.find(serial);
  return it == names_.end() ? none : it->second;
}

bool Names::Set(const std::string& serial, std::string name) {
  if (serial.empty()) return false;
  name = Trimmed(std::move(name));
  const auto it = names_.find(serial);
  if (name.empty()) {
    if (it == names_.end()) return false;
    names_.erase(it);
    return true;
  }
  if (it != names_.end() && it->second == name) return false;
  names_[serial] = std::move(name);
  return true;
}

void Names::Replace(std::map<std::string, std::string> names) {
  names_.clear();
  for (auto& [serial, name] : names) Set(serial, std::move(name));
}

Names& TheNames() {
  static Names names;
  return names;
}

int ImportLocalNames(Names* names) {
  const char* appdata = std::getenv("APPDATA");
  if (!appdata || !*appdata) return 0;
  int added = 0;
  const auto take = [&](const std::string& serial, const json& value) {
    if (!value.is_string() || !names->Of(serial).empty()) return;
    added += names->Set(serial, value.get<std::string>());
  };
  const std::filesystem::path root(appdata);
  const json stations = ReadJson(root / "space-calibrator" / "base_stations.json");
  if (stations.is_object() && stations.contains("stations") && stations["stations"].is_object())
    for (const auto& [serial, station] : stations["stations"].items())
      if (station.is_object() && station.contains("name")) take(serial, station["name"]);
  const json pairs = ReadJson(root / "SpiderPair" / "state.json");
  if (pairs.is_object() && pairs.contains("devices") && pairs["devices"].is_object())
    for (const auto& [serial, device] : pairs["devices"].items())
      if (device.is_object() && device.contains("nickname")) take(serial, device["nickname"]);
  return added;
}

}  // namespace openhouse::viewer
