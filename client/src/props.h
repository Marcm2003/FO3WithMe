#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <unordered_map>
#include <vector>

#include "fo3coop/motion.h"
#include "fo3coop/prop_sync.h"
#include "fo3coop/protocol.h"
#include "game.h"

// Props shared between every world (0.2.2).
//
// Each player reads the loose objects loaded around them four times a second: the things a player
// can pick up, and the moveable statics (tires, carts, barrels, cones). An object that comes to
// rest away from where it last rested (pushed, kicked, knocked over by a blast, dropped after a
// grab) is announced as a PropRest world event. The server orders the announcements and keeps them for
// players who join later. The latest one for an object is where it lies for everyone: each world
// puts its copy there on the next frame if it is loaded, or as soon as it loads.
//
// While it moves (0.2.3), the world where someone moves it streams where it is about 20 times a
// second (PropMotion), and the others show their copy following it, a tenth of a second behind, so
// a carried or rolling object moves for everyone instead of jumping once it stops. The rest event
// still decides where it ends up.
//
// Corpses are props too (0.2.7): one someone drags, pushes or blasts away lies in the same place
// for everyone. A corpse's place is its body (its head bone), wherever the ragdoll has it, not
// its reference, which may stay where the NPC died. To put our copy there, its reference moves by
// as much as its body has to, the way MoveTo moves a corpse, ragdoll and all. Only a body that has
// come to rest here once is moved, never one still falling, and where it falls after dying is each
// world's own: only a move after that is news.
class SharedProps {
public:
  using ProposeFn = std::function<void(fo3coop::EventKind, std::vector<uint8_t>)>;
  using MotionFn = std::function<void(const fo3coop::PropMotion&)>;

  // `active`: in the world, session live, not in a cutscene.
  void frame(uint64_t nowMs, bool active, const ProposeFn& propose, const MotionFn& sendMotion);
  void onEvent(const fo3coop::EventCommit& e, uint8_t mySlot);
  // Another player's moving objects. Only notes them: the frame moves them (it may arrive outside
  // a frame).
  void onMotion(const fo3coop::PropMotion& m, uint64_t nowMs);

  // Another save or a new game loaded: every object moved this session applies again.
  void worldChanged();
  // A new session.
  void reset();

private:
  void scan(uint64_t nowMs, const ProposeFn& propose);
  void enforce(uint64_t nowMs);
  void stream(uint64_t nowMs, const MotionFn& sendMotion);
  void follow(uint64_t nowMs);
  // Puts our copy at `want`, read as `cur` a moment ago. Call before tracker_.moving() for it.
  bool place(uint32_t refId, void* ref, const game::PropReading& cur, const fo3coop::PropPlace& want, bool resting);

  // Moving here, sent to the others.
  struct Streamed {
    fo3coop::PropPlace last;  // where it was at the last send
    uint64_t movedAt = 0;     // when it last moved
  };
  // Moving in another world, shown here.
  struct Followed {
    uint8_t slot = 0;
    uint32_t worldspace = 0;
    uint32_t cell = 0;
    fo3coop::MotionBuffer motion;
    uint64_t heardAt = 0;
    bool placed = false;  // in the same place here, and moved at least once
  };

  fo3coop::PropTracker tracker_;
  std::map<uint32_t, uint8_t> tries_;
  std::unordered_map<uint32_t, Streamed> streaming_;
  std::unordered_map<uint32_t, Followed> following_;
  std::set<uint32_t> nodeLogged_;  // objects already logged as drawn away from their reference
  // Corpses we are moving: their body's offset from their reference when we started, kept while
  // the move is ours, so the reference goes where the body has to even if the body lags behind.
  std::unordered_map<uint32_t, std::array<float, 3>> bodyOffsets_;
  uint64_t lastScanAt_ = 0;
  uint64_t lastStreamAt_ = 0;
};
