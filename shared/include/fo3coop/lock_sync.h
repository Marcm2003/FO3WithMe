#pragma once
#include <cstdint>
#include <iterator>
#include <set>
#include <unordered_map>

namespace fo3coop {

// Locks are shared: what one player unlocks is unlocked in every world (ROADMAP 0.2.4). That covers a
// door, container or safe opened with a lockpick or a key, a hacked terminal, and whatever a
// terminal or a script unlocks. What is inside stays each player's own.
//
// Only unlocks travel (EventKind::Lock). Players never lock anything; scripts do, and a script that
// locks a door in one world must not lock a teammate out in theirs. So, like deaths, the unlocked
// set is a union: unlocked anywhere is unlocked everywhere, and nothing is locked again for it.
//
// Every player reads the locks around them and announces one that was locked and no longer is. The
// server keeps the order and replays them to players who join later. Each world unlocks its copy
// as soon as it is loaded there.
//
// This class is the bookkeeping, free of the game: which readings are someone unlocking here, and
// which locks still have to open here.
class LockTracker {
public:
  // Only refs placed by the game's data files, which every world shares.
  static bool shareable(uint32_t refId) { return refId != 0 && refId != 0x14u && refId < 0xFF000000u; }

  // One reading of a loaded lock from our scan. True when it was locked at the last reading and is
  // not now, and nobody announced it yet: the caller announces it. The first reading of a lock (it
  // just loaded) only notes how it is.
  bool observe(uint32_t refId, bool locked) {
    if (!shareable(refId)) return false;
    auto [it, first] = seen_.try_emplace(refId);
    it->second.scan = scan_;
    const bool was = it->second.locked;
    it->second.locked = locked;
    if (first || locked || !was) return false;
    return unlocked_.count(refId) == 0;  // one we unlocked for an event is no news
  }

  // Call after each scan's readings: a lock the scan did not see has unloaded, and whatever
  // happens to it until it loads again is no player's doing.
  void endScan() {
    for (auto it = seen_.begin(); it != seen_.end();) it = it->second.scan == scan_ ? std::next(it) : seen_.erase(it);
    ++scan_;
  }

  // The server committed an unlock (anyone's, ours, or from catch-up). True when it is news here.
  bool committed(uint32_t refId) {
    if (!shareable(refId) || !unlocked_.insert(refId).second) return false;
    pending_.insert(refId);  // settles at once when it is already unlocked here
    return true;
  }

  bool unlocked(uint32_t refId) const { return unlocked_.count(refId) != 0; }

  // Unlocked for everyone, maybe still locked here.
  const std::set<uint32_t>& pending() const { return pending_; }
  void settle(uint32_t refId) { pending_.erase(refId); }

  // Another save or a new game was loaded: every lock opened this session may be locked in it.
  void worldChanged() {
    pending_ = unlocked_;
    seen_.clear();
  }

  // A new session.
  void reset() {
    unlocked_.clear();
    pending_.clear();
    seen_.clear();
  }

private:
  struct Seen {
    bool locked = false;
    uint64_t scan = 0;
  };

  std::set<uint32_t> unlocked_;               // committed unlocks
  std::set<uint32_t> pending_;                // committed, maybe still locked here
  std::unordered_map<uint32_t, Seen> seen_;   // loaded locks, as last seen
  uint64_t scan_ = 1;
};

}  // namespace fo3coop
