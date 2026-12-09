#pragma once
#include <cstdint>
#include <set>
#include <unordered_map>

namespace fo3coop {

// Leveled actors: the host's pick for everyone (ROADMAP 0.2.4).
//
// Most raiders, super mutants, mole rats and the like are an NPC_ or CREA whose template is a
// leveled list. The first time one loads, the game picks one of the list's entries for it, at
// random and by the player's level, and the save keeps that pick until the cell resets. Each world
// picked its own, so the raider by the door was a different raider for each player.
//
// The host's world decides. The host reads the pick of every leveled actor around it and announces
// a new one (EventKind::LeveledPick); the server keeps the order and replays them to players who
// join later. A guest's world takes the host's pick: the game's own leveling uses it when it levels
// the actor there, and an actor it already leveled with another pick is leveled again with it.
// Guests never announce. A cell that resets on the host levels its actors again there, and the new
// pick is news like the first one: the last pick announced wins.
//
// This class is the bookkeeping, free of the game: which readings the host announces, and which
// actors still have to take the host's pick here.
class LeveledTracker {
public:
  // Only refs placed by the game's data files, which every world shares.
  static bool shareable(uint32_t refId) { return refId != 0 && refId != 0x14u && refId < 0xFF000000u; }
  // Only picks from the data files: a form made at run time has another id in each world.
  static bool shareablePick(uint32_t formId) { return formId != 0 && formId < 0xFF000000u; }

  // Host: one reading of a leveled actor around us. True when its pick is news (nobody announced it,
  // or the last one announced was another): the caller announces it.
  bool observe(uint32_t refId, uint32_t pick) {
    if (!shareable(refId) || !shareablePick(pick)) return false;
    const auto c = committed_.find(refId);
    if (c != committed_.end() && c->second == pick) {
      announced_.erase(refId);
      return false;
    }
    auto [a, first] = announced_.try_emplace(refId, pick);
    if (!first && a->second == pick) return false;  // already on its way to the server
    a->second = pick;
    return true;
  }

  // The server committed a pick (the host's, maybe from catch-up). True when it is news here.
  bool committed(uint32_t refId, uint32_t pick) {
    if (!shareable(refId) || !shareablePick(pick)) return false;
    const auto a = announced_.find(refId);
    if (a != announced_.end() && a->second == pick) announced_.erase(a);
    auto [it, first] = committed_.try_emplace(refId, pick);
    if (!first && it->second == pick) return false;
    it->second = pick;
    pending_.insert(refId);  // settles at once when it already has that pick here
    return true;
  }

  // The host's pick for this actor, or 0 when it announced none.
  uint32_t pick(uint32_t refId) const {
    const auto it = committed_.find(refId);
    return it == committed_.end() ? 0u : it->second;
  }
  const std::unordered_map<uint32_t, uint32_t>& picks() const { return committed_; }

  // Picked by the host, maybe still another pick here.
  const std::set<uint32_t>& pending() const { return pending_; }
  void settle(uint32_t refId) { pending_.erase(refId); }
  // The host takes no picks: it only announces them.
  void settleAll() { pending_.clear(); }

  // Another save or a new game was loaded: every actor may have its own pick again in it.
  void worldChanged() {
    pending_.clear();
    for (const auto& [refId, pick] : committed_) pending_.insert(refId);
    announced_.clear();
  }

  // A new session.
  void reset() {
    committed_.clear();
    announced_.clear();
    pending_.clear();
  }

private:
  std::unordered_map<uint32_t, uint32_t> committed_;  // refId -> the last pick announced
  std::unordered_map<uint32_t, uint32_t> announced_;  // host: refId -> a pick sent, not back yet
  std::set<uint32_t> pending_;                         // committed, maybe another pick here
};

}  // namespace fo3coop
