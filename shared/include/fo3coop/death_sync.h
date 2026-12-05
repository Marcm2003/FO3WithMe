#pragma once
#include <cstdint>
#include <set>
#include <unordered_map>

namespace fo3coop {

// Deaths are a union across every player's world: an NPC dead in anyone's world is dead for
// everyone, and nobody's copy is ever brought back (ROADMAP 0.2.2). Each player announces the
// corpses around them once (EventKind::ActorDead); everyone kills the NPCs announced dead
// that are still alive in their own world, as soon as they are loaded.
//
// This class is the bookkeeping, free of the game: what to announce, and which announced deaths
// still have to happen here.
class DeathTracker {
public:
  // A corpse is announced once it has stayed dead this long: a kill in progress is the host's
  // to settle first (with the killer's XP), and a stale read of a reloading cell does not count.
  static constexpr uint64_t kStableMs = 3000;

  // Only refs placed by the game's data files, which every world shares: not the player, not refs
  // created at run time (each world numbers those its own way, and puppets are among them).
  static bool shareable(uint32_t refId) { return refId != 0 && refId != 0x14u && refId < 0xFF000000u; }

  // Our scan found `refId` dead. True once: when it has stayed dead for kStableMs and nobody
  // announced it yet. The caller then proposes it.
  bool observeDead(uint32_t refId, uint64_t nowMs) {
    if (!shareable(refId) || known_.count(refId) || proposed_.count(refId)) return false;
    const auto [it, first] = deadSince_.try_emplace(refId, nowMs);
    if (first || nowMs - it->second < kStableMs) return false;
    deadSince_.erase(it);
    proposed_.insert(refId);
    return true;
  }

  // Our scan found it alive: a death seen before was a stale read.
  void observeAlive(uint32_t refId) { deadSince_.erase(refId); }

  // The server committed an ActorDead (ours or anyone's). True when it is news.
  bool committed(uint32_t refId, bool ours) {
    if (!shareable(refId)) return false;
    proposed_.erase(refId);
    deadSince_.erase(refId);
    if (!known_.insert(refId).second) return false;
    if (!ours) pending_.insert(refId);  // ours is dead here already
    return true;
  }

  bool known(uint32_t refId) const { return known_.count(refId) != 0; }

  // Announced dead, not yet confirmed dead in our world.
  const std::set<uint32_t>& pending() const { return pending_; }

  // Dead here now (or left alone on purpose, like our own companion): nothing more to do.
  void settle(uint32_t refId) { pending_.erase(refId); }

  // Another save or a new game was loaded: any of them may be alive in it, so every death
  // announced this session applies again. Announcements already made stay made.
  void worldChanged() {
    pending_ = known_;
    deadSince_.clear();
  }

  // A new session: nothing announced yet.
  void reset() {
    known_.clear();
    pending_.clear();
    proposed_.clear();
    deadSince_.clear();
  }

private:
  std::set<uint32_t> known_;      // committed this session
  std::set<uint32_t> pending_;    // committed, not yet dead here
  std::set<uint32_t> proposed_;   // sent by us, commit not back yet
  std::unordered_map<uint32_t, uint64_t> deadSince_;  // first seen dead, not announced yet
};

}  // namespace fo3coop
