#pragma once
#include <cstdint>
#include <map>
#include <set>
#include <vector>

namespace fo3coop::server {

// Which client runs the NPCs of each loaded cell (ARCHITECTURE §5, "Cell ownership").
//
// The owner keeps a cell while it is eligible (has it loaded and is not paused). Only then does
// ownership move: to the host if eligible, else to the earliest-joined eligible player. If
// everyone with the cell loaded is paused, the current owner keeps it (the cell is frozen for
// everyone, as it would be in single player). A cell nobody has loaded has no owner.
class CellAuthority {
public:
  struct Change {
    uint32_t cell = 0;
    uint8_t owner = 0;     // 0 = none
    uint8_t previous = 0;  // 0 = none
  };

  void addPlayer(uint8_t slot, bool isHost, uint32_t joinOrder);
  std::vector<Change> setPresence(uint8_t slot, bool paused, const std::vector<uint32_t>& cells);
  std::vector<Change> removePlayer(uint8_t slot);

  uint8_t ownerOf(uint32_t cell) const;
  std::set<uint32_t> cellsOf(uint8_t slot) const {
    auto it = players_.find(slot);
    return it == players_.end() ? std::set<uint32_t>{} : it->second.cells;
  }
  std::vector<uint8_t> playersWith(uint32_t cell) const;
  size_t ownedCells() const { return owners_.size(); }

private:
  struct Player {
    bool isHost = false;
    uint32_t joinOrder = 0;
    bool paused = false;
    std::set<uint32_t> cells;
  };

  void resolve(uint32_t cell, std::vector<Change>& out);
  // Host first, then earliest joined; among `slots`.
  uint8_t pick(const std::vector<uint8_t>& slots) const;

  std::map<uint8_t, Player> players_;
  std::map<uint32_t, uint8_t> owners_;
};

}  // namespace fo3coop::server
