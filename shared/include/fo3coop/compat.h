#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "fo3coop/bytes.h"

namespace fo3coop {

struct PluginFile {
  std::string name;  // as in Data\, e.g. "Fallout3.esm"
  uint32_t size = 0;
  uint32_t crc = 0;
};

// What must be identical on every PC of a session: the game executable, the script extender and
// every active plugin, byte for byte and in the same load order (load order decides FormIDs).
// The official masters are the exception: Fallout 3 keeps its text inside them, so each game
// language has its own files, with the same records and FormIDs. Those only have to be there.
struct CompatProfile {
  uint32_t exeCrc = 0;
  uint32_t exeSize = 0;
  uint32_t foseVersion = 0;
  std::vector<PluginFile> plugins;  // in load order

  void write(ByteWriter& w) const;
  bool read(ByteReader& r);
};

inline constexpr size_t kMaxPlugins = 255;
inline constexpr size_t kMaxPluginName = 260;

// Fallout 3 GOTY's own masters (the game and its five DLCs), in their load order.
const std::vector<std::string>& officialMasters();

// One of officialMasters(), compared case-insensitively like Windows.
bool isOfficialMaster(const std::string& name);

// Every difference of `mine` against the host's `host`, as sentences for the player.
// Empty means compatible. Official masters that differ (another language, a cleaned copy)
// are compatible.
std::vector<std::string> compatDiff(const CompatProfile& host, const CompatProfile& mine);

}  // namespace fo3coop
