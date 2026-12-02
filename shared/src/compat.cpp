#include "fo3coop/compat.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <map>

namespace fo3coop {

void CompatProfile::write(ByteWriter& w) const {
  w.u32(exeCrc);
  w.u32(exeSize);
  w.u32(foseVersion);
  w.u16(static_cast<uint16_t>(plugins.size()));
  for (const auto& p : plugins) {
    w.str(p.name);
    w.u32(p.size);
    w.u32(p.crc);
  }
}

bool CompatProfile::read(ByteReader& r) {
  uint16_t n = 0;
  if (!r.u32(exeCrc) || !r.u32(exeSize) || !r.u32(foseVersion) || !r.u16(n)) return false;
  if (n > kMaxPlugins) return false;
  plugins.assign(n, {});
  for (auto& p : plugins)
    if (!r.str(p.name, kMaxPluginName) || !r.u32(p.size) || !r.u32(p.crc)) return false;
  return true;
}

namespace {

std::string lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return s;
}

std::string joinNames(const std::vector<PluginFile>& v) {
  std::string out;
  for (const auto& p : v) {
    if (!out.empty()) out += ", ";
    out += p.name;
  }
  return out;
}

std::string foseText(uint32_t v) {
  if (v == 0) return "none";
  char buf[32];
  std::snprintf(buf, sizeof buf, "%u.%u beta %u", (v >> 24) & 0xFF, (v >> 16) & 0xFF, (v >> 4) & 0xFFF);
  return buf;
}

}  // namespace

const std::vector<std::string>& officialMasters() {
  static const std::vector<std::string> v = {"Fallout3.esm", "Anchorage.esm", "ThePitt.esm", "BrokenSteel.esm", "PointLookout.esm", "Zeta.esm"};
  return v;
}

bool isOfficialMaster(const std::string& name) {
  const std::string n = lower(name);
  return std::any_of(officialMasters().begin(), officialMasters().end(), [&](const std::string& m) { return lower(m) == n; });
}

std::vector<std::string> compatDiff(const CompatProfile& host, const CompatProfile& mine) {
  std::vector<std::string> out;
  if (host.exeCrc != mine.exeCrc || host.exeSize != mine.exeSize)
    out.push_back("Your Fallout3.exe is not the same as the host's. Both must be the 1.7.0.3 made by the Anniversary Patcher (run `fo3coop doctor`).");
  if (host.foseVersion != mine.foseVersion)
    out.push_back("Your FOSE is " + foseText(mine.foseVersion) + ", the host's is " + foseText(host.foseVersion) + ".");

  std::map<std::string, const PluginFile*> hostByName, mineByName;
  for (const auto& p : host.plugins) hostByName[lower(p.name)] = &p;
  for (const auto& p : mine.plugins) mineByName[lower(p.name)] = &p;

  bool sameSet = true;
  for (const auto& p : host.plugins) {
    auto it = mineByName.find(lower(p.name));
    if (it == mineByName.end()) {
      out.push_back("You don't have " + p.name + " active (the host does).");
      sameSet = false;
    } else if ((it->second->crc != p.crc || it->second->size != p.size) && !isOfficialMaster(p.name)) {
      // An official master in another language has the same records: only mods must match.
      out.push_back("Your " + p.name + " is a different file from the host's.");
    }
  }
  for (const auto& p : mine.plugins) {
    if (!hostByName.count(lower(p.name))) {
      out.push_back("You have " + p.name + " active and the host doesn't.");
      sameSet = false;
    }
  }
  if (sameSet) {
    bool sameOrder = host.plugins.size() == mine.plugins.size();
    for (size_t i = 0; sameOrder && i < host.plugins.size(); ++i)
      sameOrder = lower(host.plugins[i].name) == lower(mine.plugins[i].name);
    if (!sameOrder)
      out.push_back("Your load order differs. Host: " + joinNames(host.plugins) + ". Yours: " + joinNames(mine.plugins) + ". Run `fo3coop doctor --fix`.");
  }
  return out;
}

}  // namespace fo3coop
