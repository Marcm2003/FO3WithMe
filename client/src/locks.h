#pragma once
#include <cstdint>
#include <functional>
#include <vector>

#include "fo3coop/lock_sync.h"
#include "fo3coop/protocol.h"

// Locks shared between every world (0.2.4).
//
// Each player reads the locks loaded around them (doors, containers, safes, terminals) several
// times a second. One that was locked and no longer is, because someone picked it, opened it with
// a key, hacked it, or a terminal or script unlocked it, is announced as a Lock world event. The
// server orders the announcements and keeps them for players who join later. Each world unlocks
// its copy the way the Unlock command does, on the next frame if it is loaded, or as soon as it
// loads. Only unlocks travel: nothing is ever locked again for a teammate, and what is inside
// stays each player's own.
class SharedLocks {
public:
  using ProposeFn = std::function<void(fo3coop::EventKind, std::vector<uint8_t>)>;

  // `active`: in the world, session live, not in a cutscene.
  void frame(uint64_t nowMs, bool active, const ProposeFn& propose);
  void onEvent(const fo3coop::EventCommit& e, uint8_t mySlot);

  // Another save or a new game loaded: every lock opened this session opens again.
  void worldChanged();
  // A new session.
  void reset();

private:
  void scan(const ProposeFn& propose);
  void enforce();

  fo3coop::LockTracker tracker_;
  uint64_t lastScanAt_ = 0;
};
