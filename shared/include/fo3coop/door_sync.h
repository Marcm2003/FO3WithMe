#pragma once
#include <cstdint>
#include <iterator>
#include <map>
#include <set>
#include <unordered_map>

namespace fo3coop {

// Doors are shared: one player opens or closes a door and it moves the same way in every world
// (ROADMAP 0.2.2). Every player reads the doors around them and announces the ones a player (or
// an NPC) set moving there, as soon as they start to move (EventKind::DoorOpen). The server keeps
// the order, and the latest announcement for a door is how it is for everyone: each world moves
// its copy at once if it is loaded, or when it loads. Doors include the activators that open like
// one, such as the Vault 101 gear door.
//
// This class is the bookkeeping, free of the game: which readings are someone moving a door here,
// and which doors still have to move here.
class DoorTracker {
public:
  // GetOpenState.
  static constexpr uint8_t kOpen = 1;
  static constexpr uint8_t kOpening = 2;
  static constexpr uint8_t kClosed = 3;
  static constexpr uint8_t kClosing = 4;

  // After we move a door ourselves, what it does for this long is our doing (the animation, or the
  // door refusing), not a player's.
  static constexpr uint64_t kOursMs = 3000;

  // Only refs placed by the game's data files, which every world shares.
  static bool shareable(uint32_t refId) { return refId != 0 && refId != 0x14u && refId < 0xFF000000u; }

  // Opening counts as open and closing as closed: a door is announced the moment it starts to move.
  static bool isOpen(uint8_t state) { return state == kOpen || state == kOpening; }

  // One reading of a loaded door from our scan. True when someone here set it opening or closing,
  // the other way from the shared state: the caller announces it. The first reading of a door (it
  // just loaded) only notes how it is.
  bool observe(uint32_t refId, uint8_t state, uint64_t nowMs) {
    if (!shareable(refId) || state < kOpen || state > kClosing) return false;
    auto [it, first] = seen_.try_emplace(refId);
    it->second.scan = scan_;
    const bool open = isOpen(state);
    if (first) {
      it->second.open = open;
      return false;
    }
    const auto busy = busy_.find(refId);
    if (busy != busy_.end()) {
      if (nowMs < busy->second) {
        it->second.open = open;
        return false;
      }
      busy_.erase(busy);
    }
    if (it->second.open == open) return false;
    it->second.open = open;
    const auto s = shared_.find(refId);
    return s == shared_.end() || s->second != open;
  }

  // Call after each scan's readings: a door the scan did not see has unloaded, and whatever
  // happens to it until it loads again (a cell reset, say) is no player's doing.
  void endScan() {
    for (auto it = seen_.begin(); it != seen_.end();) it = it->second.scan == scan_ ? std::next(it) : seen_.erase(it);
    ++scan_;
  }

  // The server committed a DoorOpen (anyone's, ours, or from catch-up): the door is this way now.
  void committed(uint32_t refId, bool open) {
    if (!shareable(refId)) return;
    shared_[refId] = open;
    pending_.insert(refId);  // settles at once when it is already this way here
  }

  // How the door is for everyone, if anyone moved it this session.
  bool shared(uint32_t refId, bool& open) const {
    const auto it = shared_.find(refId);
    if (it == shared_.end()) return false;
    open = it->second;
    return true;
  }

  // Doors that may not be the shared way here yet.
  const std::set<uint32_t>& pending() const { return pending_; }
  void settle(uint32_t refId) { pending_.erase(refId); }

  // We are moving it now.
  void moving(uint32_t refId, uint64_t nowMs) { busy_[refId] = nowMs + kOursMs; }
  bool busy(uint32_t refId, uint64_t nowMs) const {
    const auto it = busy_.find(refId);
    return it != busy_.end() && nowMs < it->second;
  }

  // Another save or a new game was loaded: every door moved this session may rest the other way
  // in it.
  void worldChanged() {
    pending_.clear();
    for (const auto& [refId, open] : shared_) pending_.insert(refId);
    seen_.clear();
    busy_.clear();
  }

  // A new session.
  void reset() {
    shared_.clear();
    pending_.clear();
    seen_.clear();
    busy_.clear();
  }

private:
  struct Seen {
    bool open = false;
    uint64_t scan = 0;
  };

  std::map<uint32_t, bool> shared_;            // the latest committed state
  std::set<uint32_t> pending_;                 // committed, maybe not this way here yet
  std::unordered_map<uint32_t, Seen> seen_;    // loaded doors, as last seen
  std::unordered_map<uint32_t, uint64_t> busy_;  // moved by us, until
  uint64_t scan_ = 1;
};

}  // namespace fo3coop
