#include "ownership.h"

#include <algorithm>

namespace fo3coop::server {

void CellAuthority::addPlayer(uint8_t slot, bool isHost, uint32_t joinOrder) {
  auto& p = players_[slot];
  p.isHost = isHost;
  p.joinOrder = joinOrder;
}

std::vector<CellAuthority::Change> CellAuthority::setPresence(uint8_t slot, bool paused, const std::vector<uint32_t>& cells) {
  std::vector<Change> out;
  auto it = players_.find(slot);
  if (it == players_.end()) return out;
  std::set<uint32_t> touched = it->second.cells;
  it->second.paused = paused;
  it->second.cells = std::set<uint32_t>(cells.begin(), cells.end());
  touched.insert(cells.begin(), cells.end());
  for (uint32_t c : touched) resolve(c, out);
  return out;
}

std::vector<CellAuthority::Change> CellAuthority::removePlayer(uint8_t slot) {
  std::vector<Change> out;
  auto it = players_.find(slot);
  if (it == players_.end()) return out;
  const std::set<uint32_t> cells = it->second.cells;
  players_.erase(it);
  for (uint32_t c : cells) resolve(c, out);
  return out;
}

uint8_t CellAuthority::ownerOf(uint32_t cell) const {
  auto it = owners_.find(cell);
  return it == owners_.end() ? 0 : it->second;
}

std::vector<uint8_t> CellAuthority::playersWith(uint32_t cell) const {
  std::vector<uint8_t> out;
  for (const auto& [slot, p] : players_)
    if (p.cells.count(cell)) out.push_back(slot);
  return out;
}

uint8_t CellAuthority::pick(const std::vector<uint8_t>& slots) const {
  uint8_t best = 0;
  for (uint8_t s : slots) {
    if (best == 0) {
      best = s;
      continue;
    }
    const Player& a = players_.at(s);
    const Player& b = players_.at(best);
    if (a.isHost != b.isHost ? a.isHost : a.joinOrder < b.joinOrder) best = s;
  }
  return best;
}

void CellAuthority::resolve(uint32_t cell, std::vector<Change>& out) {
  std::vector<uint8_t> loaded, eligible;
  for (const auto& [slot, p] : players_) {
    if (!p.cells.count(cell)) continue;
    loaded.push_back(slot);
    if (!p.paused) eligible.push_back(slot);
  }
  const uint8_t current = ownerOf(cell);
  const bool currentLoaded = std::find(loaded.begin(), loaded.end(), current) != loaded.end();
  const bool currentEligible = std::find(eligible.begin(), eligible.end(), current) != eligible.end();

  uint8_t next = 0;
  if (currentEligible)
    next = current;
  else if (!eligible.empty())
    next = pick(eligible);
  else if (currentLoaded)
    next = current;  // everyone with it is paused: keep it frozen where it is
  else if (!loaded.empty())
    next = pick(loaded);

  if (next == current) return;
  if (next == 0)
    owners_.erase(cell);
  else
    owners_[cell] = next;
  out.push_back({cell, next, current});
}

}  // namespace fo3coop::server
