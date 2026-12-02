#pragma once
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace fo3coop::server {

// Guests' character records, per world: <root>/worlds/<world>/players/<player>.bin.
// Writes are atomic (temp file + rename): a crash mid-write leaves the previous record.
class PlayerStore {
public:
  explicit PlayerStore(std::filesystem::path root) : root_(std::move(root)) {}

  bool save(std::string_view worldId, std::string_view playerId, const std::vector<uint8_t>& blob, std::string* error);
  std::optional<std::vector<uint8_t>> load(std::string_view worldId, std::string_view playerId) const;

  // A file name that can't escape its folder: [A-Za-z0-9_-] kept, everything else hex-escaped.
  static std::string safeName(std::string_view id);

private:
  std::filesystem::path fileFor(std::string_view worldId, std::string_view playerId) const;
  std::filesystem::path root_;
};

}  // namespace fo3coop::server
