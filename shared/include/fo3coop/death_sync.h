#pragma once
#include <cstdint>
#include <map>
#include <set>

namespace fo3coop {

// Deaths are a union across every player's world: an NPC dead in anyone's world is dead for
// everyone, and nobody's copy is ever brought back (ROADMAP 0.2.2). Each player announces the
// corpses around them as soon as they see them (EventKind::ActorDead), with the player who landed
// the last hit; everyone kills the NPCs announced dead that are still alive in their own world,
// at once if they are loaded, crediting that player.
//
// This class is the bookkeeping, free of the game: what to announce, and which announced deaths
// still have to happen here.
class DeathTracker {
public:
  static constexpr uint8_t kNoKiller = 0;  // fo3coop::kNoSlot: slots are 1..kMaxPlayers

  // Only refs placed by the game's data files, which every world shares: not the player, not refs
  // created at run time (each world numbers those its own way, and puppets are among them).
  static bool shareable(uint32_t refId) { return refId != 0 && refId != 0x14u && refId < 0xFF000000u; }

  // Our scan found `refId` dead. True once, when nobody announced it yet: the caller proposes it.
  bool observeDead(uint32_t refId) {
    if (!shareable(refId) || known_.count(refId)) return false;
    return proposed_.insert(refId).second;
  }

  // The server committed an ActorDead (ours or anyone's). True when it is news.
  bool committed(uint32_t refId, bool ours, uint8_t killer = kNoKiller) {
    if (!shareable(refId)) return false;
    proposed_.erase(refId);
    if (!known_.emplace(refId, killer).second) return false;
    if (!ours) pending_.insert(refId);  // ours is dead here already
    return true;
  }

  bool known(uint32_t refId) const { return known_.count(refId) != 0; }
  // The player who landed the last hit, or kNoKiller.
  uint8_t killer(uint32_t refId) const {
    const auto it = known_.find(refId);
    return it == known_.end() ? kNoKiller : it->second;
  }

  // Announced dead, not yet confirmed dead in our world.
  const std::set<uint32_t>& pending() const { return pending_; }

  // Dead here now (or left alone on purpose, like our own companion): nothing more to do.
  void settle(uint32_t refId) { pending_.erase(refId); }

  // Another save or a new game was loaded: any of them may be alive in it, so every death
  // announced this session applies again. Announcements already made stay made.
  void worldChanged() {
    pending_.clear();
    for (const auto& [refId, killer] : known_) pending_.insert(refId);
  }

  // A new session: nothing announced yet.
  void reset() {
    known_.clear();
    pending_.clear();
    proposed_.clear();
  }

private:
  std::map<uint32_t, uint8_t> known_;  // committed this session, with the killer
  std::set<uint32_t> pending_;          // committed, not yet dead here
  std::set<uint32_t> proposed_;         // sent by us, commit not back yet
};

}  // namespace fo3coop
