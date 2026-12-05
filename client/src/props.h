#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <vector>

#include "fo3coop/prop_sync.h"
#include "fo3coop/protocol.h"

// Props shared between every world (0.2.2).
//
// Each player reads the loose objects loaded around them four times a second: the things a player
// can pick up, and the moveable statics (tires, carts, barrels, cones). An object that comes to
// rest away from where it last rested (pushed, kicked, knocked over by a blast, dropped after a
// grab) is announced as a PropRest world event. The server orders the announcements and keeps them for
// players who join later. The latest one for an object is where it lies for everyone: each world
// puts its copy there on the next frame if it is loaded, or as soon as it loads. Corpses are not
// props yet.
class SharedProps {
public:
  using ProposeFn = std::function<void(fo3coop::EventKind, std::vector<uint8_t>)>;

  // `active`: in the world, session live, not in a cutscene.
  void frame(uint64_t nowMs, bool active, const ProposeFn& propose);
  void onEvent(const fo3coop::EventCommit& e, uint8_t mySlot);

  // Another save or a new game loaded: every object moved this session applies again.
  void worldChanged();
  // A new session.
  void reset();

private:
  void scan(uint64_t nowMs, const ProposeFn& propose);
  void enforce(uint64_t nowMs);

  fo3coop::PropTracker tracker_;
  std::map<uint32_t, uint8_t> tries_;
  uint64_t lastScanAt_ = 0;
};
