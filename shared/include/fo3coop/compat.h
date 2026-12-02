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

// Every difference of `mine` against the host's `host`, as sentences for the player.
// Empty means compatible.
std::vector<std::string> compatDiff(const CompatProfile& host, const CompatProfile& mine);

}  // namespace fo3coop
