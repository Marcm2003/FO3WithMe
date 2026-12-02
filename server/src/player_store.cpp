#include "player_store.h"

#include <fstream>

namespace fs = std::filesystem;

namespace fo3coop::server {

std::string PlayerStore::safeName(std::string_view id) {
  static const char* hex = "0123456789abcdef";
  std::string out;
  for (unsigned char c : id) {
    const bool plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
    if (plain) {
      out += static_cast<char>(c);
    } else {
      out += '~';
      out += hex[c >> 4];
      out += hex[c & 15];
    }
  }
  return out.empty() ? "~" : out;
}

fs::path PlayerStore::fileFor(std::string_view worldId, std::string_view playerId) const {
  return root_ / "worlds" / safeName(worldId) / "players" / (safeName(playerId) + ".bin");
}

bool PlayerStore::save(std::string_view worldId, std::string_view playerId, const std::vector<uint8_t>& blob, std::string* error) {
  const fs::path file = fileFor(worldId, playerId);
  std::error_code ec;
  fs::create_directories(file.parent_path(), ec);
  const fs::path tmp = file.string() + ".tmp";
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(blob.data()), static_cast<std::streamsize>(blob.size()));
    out.flush();
    if (!out) {
      if (error) *error = "cannot write " + tmp.string();
      return false;
    }
  }
  fs::rename(tmp, file, ec);
  if (ec) {
    if (error) *error = "cannot replace " + file.string() + ": " + ec.message();
    return false;
  }
  return true;
}

std::optional<std::vector<uint8_t>> PlayerStore::load(std::string_view worldId, std::string_view playerId) const {
  std::ifstream in(fileFor(worldId, playerId), std::ios::binary);
  if (!in) return std::nullopt;
  return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), {});
}

}  // namespace fo3coop::server
