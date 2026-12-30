#pragma once
#include <cstdint>
#include <iterator>
#include <map>
#include <set>
#include <unordered_map>

namespace fo3coop {

// Where a prop rests: its cell (interiors) or worldspace (exteriors), position and rotation
// (radians, as TESObjectREFR keeps them).
struct PropPlace {
  uint32_t cell = 0;
  uint32_t worldspace = 0;
  float pos[3] = {0, 0, 0};
  float rot[3] = {0, 0, 0};
};

// Props are shared: an object someone pushes, kicks or drops (a tire, a cart, a bottle) comes to
// rest in the same place in every world (ROADMAP 0.2.2). Every player reads the loose objects
// around them and announces the ones that came to rest away from where they last rested
// (EventKind::PropRest). The server keeps the order, the latest announcement for an object is
// where it rests for everyone, and each world puts its copy there once it is loaded. Corpses are
// props too (0.2.7): their place is where their body is, not their reference.
//
// This class is the bookkeeping, free of the game: which readings are someone moving an object
// here, and which objects still have to move here.
class PropTracker {
public:
  // A rest this far from the last one is a move (game units: 24 is about a foot and a half).
  static constexpr float kMovedUnits = 24.0f;
  // Two readings this close are the object standing still.
  static constexpr float kStillUnits = 1.0f;
  // Still for this many readings in a row (each scan's reading against the one before) is at rest.
  static constexpr int kStillReadings = 2;
  // After we move an object ourselves, what it does is ours for at least this long, and until it
  // rests again (it may roll or fall a little).
  static constexpr uint64_t kOursMs = 2000;
  // ...but never for longer than this past that time, even if it never reads still (a body that
  // keeps jittering after we placed it): where it is then is where it rests, and it is news again.
  static constexpr uint64_t kOursGraceMs = 3000;
  // Moving this far from where it last rested, by something in this world, its motion is streamed
  // to the others while it moves (PropMotion). Less is a cell settling after it loads.
  static constexpr float kStreamUnits = 8.0f;

  // Only refs placed by the game's data files, which every world shares.
  static bool shareable(uint32_t refId) { return refId != 0 && refId != 0x14u && refId < 0xFF000000u; }

  static bool apart(const PropPlace& a, const PropPlace& b) {
    if (a.worldspace != b.worldspace || (a.worldspace == 0 && a.cell != b.cell)) return true;
    return distSq(a, b) > kMovedUnits * kMovedUnits;
  }

  // One reading of a loaded object from our scan. True when it has come to rest away from where it
  // last rested and from where it rests for everyone: the caller announces `place`. The first rest
  // after it loads only notes where it lies.
  bool observe(uint32_t refId, const PropPlace& place, uint64_t nowMs) {
    if (!shareable(refId)) return false;
    auto [it, first] = seen_.try_emplace(refId);
    Seen& s = it->second;
    s.scan = scan_;
    const bool still = !first && !s.lastApart(place);
    s.moved = !first && !still;
    s.last = place;
    s.still = still ? s.still + 1 : 0;
    if (const auto b = busy_.find(refId); b != busy_.end() && nowMs >= b->second + kOursGraceMs) {
      busy_.erase(b);
      s.known = true;
      s.rest = place;
      return false;
    }
    if (s.still < kStillReadings) return false;  // moving, or not long enough
    const auto busy = busy_.find(refId);
    if (busy != busy_.end()) {
      if (nowMs >= busy->second) busy_.erase(busy);  // the first rest after our move: ours too
      s.known = true;
      s.rest = place;
      return false;
    }
    if (!s.known) {
      s.known = true;
      s.rest = place;
      return false;
    }
    if (!apart(s.rest, place)) return false;
    s.rest = place;
    const auto sh = shared_.find(refId);
    return sh == shared_.end() || apart(sh->second, place);
  }

  // Moved since the reading before, well away from where it last rested, and not by us placing it:
  // someone carries, pushes or knocks it over in this world right now.
  bool movingHere(uint32_t refId) const {
    const auto it = seen_.find(refId);
    if (it == seen_.end() || busy_.count(refId) != 0) return false;
    const Seen& s = it->second;
    return s.known && s.moved && (s.rest.worldspace != s.last.worldspace || s.rest.cell != s.last.cell ||
                                  distSq(s.rest, s.last) > kStreamUnits * kStreamUnits);
  }

  // Has come to rest here at least once since it loaded (a corpse: since it fell): from then on,
  // what our scans see is the object as it lies, not one still settling.
  bool restedHere(uint32_t refId) const {
    const auto it = seen_.find(refId);
    return it != seen_.end() && it->second.known;
  }

  // Still loaded, but not read this scan: nothing changes until it is.
  void keep(uint32_t refId) {
    const auto it = seen_.find(refId);
    if (it != seen_.end()) it->second.scan = scan_;
  }

  // Call after each scan's readings: an object the scan did not see has unloaded (or was picked
  // up), and starts over when it is back.
  void endScan() {
    for (auto it = seen_.begin(); it != seen_.end();) {
      if (it->second.scan == scan_) {
        ++it;
        continue;
      }
      busy_.erase(it->first);
      it = seen_.erase(it);
    }
    ++scan_;
  }

  // The server committed a PropRest (anyone's, ours, or from catch-up): it rests there now.
  void committed(uint32_t refId, const PropPlace& place) {
    if (!shareable(refId)) return;
    shared_[refId] = place;
    pending_.insert(refId);  // settles at once when it already lies there here
  }

  bool shared(uint32_t refId, PropPlace& out) const {
    const auto it = shared_.find(refId);
    if (it == shared_.end()) return false;
    out = it->second;
    return true;
  }

  // Objects that may not lie in their shared place here yet.
  const std::set<uint32_t>& pending() const { return pending_; }
  void settle(uint32_t refId) { pending_.erase(refId); }

  // We are moving it now.
  void moving(uint32_t refId, uint64_t nowMs) { busy_[refId] = nowMs + kOursMs; }
  // Moved by us and not at rest again yet.
  bool ours(uint32_t refId) const { return busy_.count(refId) != 0; }

  // Another save or a new game was loaded: every object moved this session may lie elsewhere in it.
  void worldChanged() {
    pending_.clear();
    for (const auto& [refId, place] : shared_) pending_.insert(refId);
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
  static float distSq(const PropPlace& a, const PropPlace& b) {
    const float dx = a.pos[0] - b.pos[0], dy = a.pos[1] - b.pos[1], dz = a.pos[2] - b.pos[2];
    return dx * dx + dy * dy + dz * dz;
  }

  struct Seen {
    PropPlace last;   // the previous reading
    PropPlace rest;   // where it last came to rest
    int still = 0;    // readings in a row without moving
    bool moved = false;  // the last reading moved from the one before
    bool known = false;
    uint64_t scan = 0;
    bool lastApart(const PropPlace& p) const {
      return last.cell != p.cell || last.worldspace != p.worldspace || distSq(last, p) > kStillUnits * kStillUnits;
    }
  };

  std::map<uint32_t, PropPlace> shared_;          // the latest committed place
  std::set<uint32_t> pending_;                    // committed, maybe not there here yet
  std::unordered_map<uint32_t, Seen> seen_;       // loaded objects
  std::unordered_map<uint32_t, uint64_t> busy_;   // moved by us: ours until then, and until it rests
  uint64_t scan_ = 1;
};

}  // namespace fo3coop
