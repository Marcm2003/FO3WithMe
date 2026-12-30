#include <cstdint>
#include <limits>

#include <doctest/doctest.h>
#include "fo3coop/death_sync.h"
#include "fo3coop/door_sync.h"
#include "fo3coop/downed.h"
#include "fo3coop/leveled_sync.h"
#include "fo3coop/lock_sync.h"
#include "fo3coop/prop_sync.h"
#include "fo3coop/quest_sync.h"
#include "fo3coop/remote_tracker.h"
#include "fo3coop/world_clock.h"
#include "fo3coop/world_presence.h"

using namespace fo3coop;

namespace {

MotionSample sampleInCell(uint32_t senderMs, uint32_t ws, uint32_t cell, float x, float y, float z, float yaw = 0.0f) {
  MotionSample s;
  s.senderMs = senderMs;
  s.worldspace = ws;
  s.cell = cell;
  s.pos[0] = x;
  s.pos[1] = y;
  s.pos[2] = z;
  s.yaw = yaw;
  return s;
}

}  // namespace

TEST_CASE("world_presence: stays out of world at the main menu and enters on New Game") {
  WorldPresence wp;
  CHECK_FALSE(wp.worldLoaded());

  // At startup / main menu: even if player has a cell pointer, atMainMenu blocks entry.
  CHECK_FALSE(wp.pollEnteredWorld(100, /*hasPlayerCell=*/false, /*atMainMenu=*/true, /*loadingMenu=*/false));
  CHECK_FALSE(wp.pollEnteredWorld(200, /*hasPlayerCell=*/true, /*atMainMenu=*/true, /*loadingMenu=*/false));
  CHECK_FALSE(wp.worldLoaded());

  // Loading into a new game: LoadingMenu blocks early entry.
  CHECK_FALSE(wp.pollEnteredWorld(300, /*hasPlayerCell=*/true, /*atMainMenu=*/false, /*loadingMenu=*/true));
  CHECK_FALSE(wp.worldLoaded());

  // Once the new game world is active (no main menu, no loading screen, live cell), fallback enters once.
  CHECK(wp.pollEnteredWorld(400, /*hasPlayerCell=*/true, /*atMainMenu=*/false, /*loadingMenu=*/false));
  CHECK(wp.worldLoaded());
  // Subsequent frames do not re-trigger the transition.
  CHECK_FALSE(wp.pollEnteredWorld(450, /*hasPlayerCell=*/true, /*atMainMenu=*/false, /*loadingMenu=*/false));
  CHECK(wp.worldLoaded());
}

TEST_CASE("world_presence: New Game from pause menu recovers after ExitToMainMenu") {
  WorldPresence wp(/*exitGuardMs=*/1500, /*exitGuardFrames=*/5);
  wp.onLoadGame();
  CHECK(wp.worldLoaded());

  // Pause menu -> New Game delivers ExitToMainMenu (after or without NewGame).
  wp.onExitToMainMenu(10000);
  CHECK_FALSE(wp.worldLoaded());

  // Guard blocks the first frames and first 1500 ms so tearing down the old cell cannot false-trigger.
  for (int i = 1; i <= 4; ++i) {
    CHECK_FALSE(wp.pollEnteredWorld(10000 + static_cast<uint64_t>(i) * 100, true, false, false));
  }
  CHECK_FALSE(wp.pollEnteredWorld(11400, true, false, false));
  CHECK_FALSE(wp.worldLoaded());

  // Still loading: wait until loading finishes.
  CHECK_FALSE(wp.pollEnteredWorld(11600, true, false, true));
  CHECK_FALSE(wp.worldLoaded());

  // Past guard and in the new game cell -> enters world cleanly.
  CHECK(wp.pollEnteredWorld(11650, true, false, false));
  CHECK(wp.worldLoaded());
}

TEST_CASE("world_presence: Quit to Main Menu never re-enters at the main menu") {
  WorldPresence wp(/*exitGuardMs=*/1500, /*exitGuardFrames=*/5);
  wp.onLoadGame();
  wp.onExitToMainMenu(5000);
  CHECK_FALSE(wp.worldLoaded());

  // Even long after the guard expires, being at the main menu keeps worldLoaded false.
  for (uint64_t t = 5100; t <= 20000; t += 500) {
    CHECK_FALSE(wp.pollEnteredWorld(t, /*hasPlayerCell=*/true, /*atMainMenu=*/true, /*loadingMenu=*/false));
    CHECK_FALSE(wp.worldLoaded());
  }
}

TEST_CASE("remote_tracker: keeps latest location across different cells and drops after timeout") {
  RemoteLocation loc(/*lostMs=*/10000);
  CHECK_FALSE(loc.hasLatest());

  // Guest in Mothership Zeta interior cell (0x05000EF8), host in Vault 101 (0x00028138).
  const float hostPos[3] = {100.0f, 200.0f, 0.0f};
  loc.push(sampleInCell(1000, /*ws=*/0, /*cell=*/0x05000EF8u, 2008.0f, -2247.0f, -255.0f, 1.25f), 1000);
  REQUIRE(loc.update(1050));
  REQUIRE(loc.hasLatest());
  CHECK(loc.latest().cell == 0x05000EF8u);
  CHECK(loc.latest().worldspace == 0u);
  CHECK(loc.latest().pos[0] == doctest::Approx(2008.0f));
  CHECK(loc.latest().yaw == doctest::Approx(1.25f));
  CHECK_FALSE(isSameSpace(loc.latest(), /*myWs=*/0, /*myCell=*/0x00028138u, hostPos));

  // Once the host teleports to the guest's cell, sameSpace immediately becomes true.
  const float arrivedPos[3] = {1960.0f, -2240.0f, -255.0f};
  CHECK(isSameSpace(loc.latest(), /*myWs=*/0, /*myCell=*/0x05000EF8u, arrivedPos));

  // Exterior reach: same worldspace within reach is sameSpace, far away is Other Cell.
  loc.push(sampleInCell(2000, /*ws=*/0x0000003Cu, /*cell=*/0x00009755u, 10000.0f, 0.0f, 0.0f), 2000);
  REQUIRE(loc.update(2100));
  const float farMe[3] = {0.0f, 0.0f, 0.0f};
  const float nearMe[3] = {9000.0f, 0.0f, 0.0f};
  CHECK_FALSE(isSameSpace(loc.latest(), 0x0000003Cu, 0x00009756u, farMe));
  CHECK(isSameSpace(loc.latest(), 0x0000003Cu, 0x00009756u, nearMe));

  // If the remote player stops sending for more than lostMs, latest clears and update returns false.
  CHECK(loc.update(12000));   // exactly 10000 ms since last push -> still alive
  CHECK(loc.hasLatest());
  CHECK_FALSE(loc.update(12001));  // > 10000 ms -> dropped
  CHECK_FALSE(loc.hasLatest());
}

TEST_CASE("quest_sync: stages are strictly monotonic and never ping-pong") {
  QuestStageTracker q;
  constexpr uint32_t kCG02 = 0x00014E84u;

  // Local advance 10 -> 15 publishes once.
  CHECK(q.shouldPublishLocal(kCG02, 10, 15));
  // Repeated script calls setting stage 15 again (even if prevStage were 10 or 15) do not re-publish.
  CHECK_FALSE(q.shouldPublishLocal(kCG02, 15, 15));
  CHECK_FALSE(q.shouldPublishLocal(kCG02, 10, 15));

  // Remote echo of stage 15 (or lower) is ignored.
  CHECK_FALSE(q.shouldApplyRemote(kCG02, 15, 15));
  CHECK_FALSE(q.shouldApplyRemote(kCG02, 15, 10));

  // Local advance 15 -> 35 publishes once.
  CHECK(q.shouldPublishLocal(kCG02, 15, 35));
  // A stale remote stage 15 arriving after stage 35 is never re-applied.
  CHECK_FALSE(q.shouldApplyRemote(kCG02, 35, 15));
  CHECK_FALSE(q.shouldApplyRemote(kCG02, 0, 15));

  // Remote advance 35 -> 40 applies once, and a second copy does not re-apply or echo locally.
  CHECK(q.shouldApplyRemote(kCG02, 35, 40));
  CHECK_FALSE(q.shouldApplyRemote(kCG02, 35, 40));
  CHECK_FALSE(q.shouldPublishLocal(kCG02, 35, 40));

  // Reset (e.g. loading an earlier save) allows syncing from scratch again.
  q.reset();
  CHECK(q.shouldPublishLocal(kCG02, 10, 15));
}

TEST_CASE("death tracker: a corpse is announced the moment it is seen, once") {
  DeathTracker d;
  constexpr uint32_t kJonas = 0x00004E6Fu;
  CHECK(d.observeDead(kJonas));                     // first seen dead: announce
  CHECK_FALSE(d.observeDead(kJonas));               // proposed, commit not back yet
  CHECK(d.committed(kJonas, true, 1));              // our own announcement
  CHECK(d.pending().empty());                       // dead here already
  CHECK(d.killer(kJonas) == 1);
  CHECK_FALSE(d.observeDead(kJonas));               // never again this session
  CHECK_FALSE(d.committed(kJonas, false, 2));       // a repeat is no news, and keeps the first killer
  CHECK(d.killer(kJonas) == 1);
}

TEST_CASE("death tracker: deaths from other worlds wait until they happen here") {
  DeathTracker d;
  CHECK(d.committed(0x1111u, false, 3));
  CHECK(d.committed(0x2222u, false));
  CHECK(d.pending().size() == 2);
  CHECK(d.killer(0x1111u) == 3);
  CHECK(d.killer(0x2222u) == DeathTracker::kNoKiller);
  CHECK_FALSE(d.observeDead(0x1111u));              // already known: nothing to announce
  d.settle(0x1111u);
  CHECK(d.pending().size() == 1);
  CHECK(d.known(0x1111u));

  // Loading another save: anything may be alive again, so every death applies again.
  d.worldChanged();
  CHECK(d.pending().size() == 2);

  // A new session forgets everything.
  d.reset();
  CHECK(d.pending().empty());
  CHECK_FALSE(d.known(0x1111u));
}

TEST_CASE("death tracker: only refs every world shares") {
  DeathTracker d;
  CHECK_FALSE(DeathTracker::shareable(0));
  CHECK_FALSE(DeathTracker::shareable(0x14u));        // the player
  CHECK_FALSE(DeathTracker::shareable(0xFF000ABCu));  // made at run time (puppets too)
  CHECK(DeathTracker::shareable(0x00004E6Fu));
  CHECK_FALSE(d.committed(0xFF000ABCu, false));
  CHECK_FALSE(d.observeDead(0xFF000ABCu));
  CHECK(d.pending().empty());
}

namespace {
constexpr uint8_t kOpen = DoorTracker::kOpen;
constexpr uint8_t kOpening = DoorTracker::kOpening;
constexpr uint8_t kClosed = DoorTracker::kClosed;
constexpr uint8_t kClosing = DoorTracker::kClosing;
constexpr uint32_t kDoor = 0x0002A1B3u;

// One scan that sees only `refId`, in `state`.
bool scanOne(DoorTracker& t, uint32_t refId, uint8_t state, uint64_t nowMs) {
  const bool announce = t.observe(refId, state, nowMs);
  t.endScan();
  return announce;
}
}  // namespace

TEST_CASE("door tracker: a door someone moves here is announced as it starts to move") {
  DoorTracker t;
  CHECK_FALSE(scanOne(t, kDoor, kClosed, 0));      // it loads: only noted
  CHECK_FALSE(scanOne(t, kDoor, kClosed, 150));
  CHECK(scanOne(t, kDoor, kOpening, 300));          // starts opening: announce
  CHECK_FALSE(scanOne(t, kDoor, kOpening, 450));    // once
  CHECK_FALSE(scanOne(t, kDoor, kOpen, 600));
  t.committed(kDoor, true);                         // our own, back from the server
  CHECK(t.pending().count(kDoor) == 1);             // checked once, settles at once here
  CHECK(scanOne(t, kDoor, kClosing, 900));          // and shut again
  CHECK_FALSE(scanOne(t, kDoor, kClosed, 1200));
}

TEST_CASE("door tracker: a door that loads the other way is not anyone's doing") {
  DoorTracker t;
  t.committed(kDoor, true);                         // someone opened it
  CHECK_FALSE(scanOne(t, kDoor, kClosed, 0));       // it loads closed here: noted, not announced
  bool open = false;
  REQUIRE(t.shared(kDoor, open));
  CHECK(open);
  CHECK(t.pending().count(kDoor) == 1);             // it still has to open here
}

TEST_CASE("door tracker: what a door does while we move it is ours") {
  DoorTracker t;
  CHECK_FALSE(scanOne(t, kDoor, kClosed, 0));
  t.committed(kDoor, true);                         // another player opened it
  t.moving(kDoor, 1000);                            // so we open it here
  CHECK(t.busy(kDoor, 1000));
  CHECK_FALSE(scanOne(t, kDoor, kOpening, 1050));   // our doing, and the shared state anyway
  CHECK_FALSE(scanOne(t, kDoor, kOpen, 2000));
  t.settle(kDoor);

  // A door a script keeps shut here: it springs back while we move it, which is not news either.
  t.committed(kDoor, false);
  CHECK_FALSE(scanOne(t, kDoor, kOpen, 5000));
  t.committed(kDoor, true);
  t.moving(kDoor, 6000);
  CHECK_FALSE(scanOne(t, kDoor, kOpening, 6100));
  CHECK_FALSE(scanOne(t, kDoor, kClosing, 6500));   // springs back: still ours
  CHECK_FALSE(scanOne(t, kDoor, kClosed, 6000 + DoorTracker::kOursMs + 1));  // after: still how it is
  CHECK_FALSE(t.busy(kDoor, 6000 + DoorTracker::kOursMs));
}

TEST_CASE("door tracker: moving a door to the shared state is not news") {
  DoorTracker t;
  CHECK_FALSE(scanOne(t, kDoor, kClosed, 0));
  t.committed(kDoor, true);                         // announced open elsewhere; not moved here yet
  CHECK_FALSE(scanOne(t, kDoor, kOpening, 500));    // someone here opened it too: nothing to add
  CHECK(scanOne(t, kDoor, kClosing, 1000));         // closing it is news
}

TEST_CASE("door tracker: an unloaded door starts over when it loads again") {
  DoorTracker t;
  CHECK_FALSE(scanOne(t, kDoor, kOpen, 0));
  t.endScan();                                      // a scan without it: its cell unloaded
  CHECK_FALSE(scanOne(t, kDoor, kClosed, 1000));    // a cell reset shut it: no player did
  CHECK(scanOne(t, kDoor, kOpen, 1500));
}

TEST_CASE("door tracker: another save, a new session, and refs every world shares") {
  DoorTracker t;
  t.committed(kDoor, true);
  t.committed(0x1111u, false);
  t.settle(kDoor);
  t.settle(0x1111u);
  CHECK(t.pending().empty());
  t.worldChanged();                                 // another save: every door applies again
  CHECK(t.pending().size() == 2);
  t.reset();                                        // a new session forgets them
  CHECK(t.pending().empty());
  bool open = false;
  CHECK_FALSE(t.shared(kDoor, open));

  t.committed(0xFF000ABCu, true);                   // made at run time: not shared
  CHECK(t.pending().empty());
  CHECK_FALSE(scanOne(t, 0xFF000ABCu, kClosed, 0));
  CHECK_FALSE(scanOne(t, 0xFF000ABCu, kOpen, 500));
  CHECK_FALSE(scanOne(t, 0, kOpen, 500));
}

namespace {
constexpr uint32_t kSafe = 0x0001F0E3u;

// One scan that sees only `refId`.
bool scanLock(LockTracker& t, uint32_t refId, bool locked) {
  const bool announce = t.observe(refId, locked);
  t.endScan();
  return announce;
}
}  // namespace

TEST_CASE("lock tracker: a lock someone opens here is announced once") {
  LockTracker t;
  CHECK_FALSE(scanLock(t, kSafe, true));    // it loads locked: only noted
  CHECK_FALSE(scanLock(t, kSafe, true));
  CHECK(scanLock(t, kSafe, false));         // picked: announce
  CHECK_FALSE(scanLock(t, kSafe, false));   // once
  CHECK(t.committed(kSafe));                // our own, back from the server
  CHECK(t.pending().count(kSafe) == 1);     // checked once, settles at once here
  CHECK_FALSE(t.committed(kSafe));          // twice is no news
  CHECK(t.unlocked(kSafe));
}

TEST_CASE("lock tracker: only unlocks travel") {
  LockTracker t;
  CHECK_FALSE(scanLock(t, kSafe, false));   // loads unlocked
  CHECK_FALSE(scanLock(t, kSafe, true));    // a script locks it here: not announced
  CHECK_FALSE(scanLock(t, kSafe, true));
  CHECK(scanLock(t, kSafe, false));         // then someone opens it: announced
}

TEST_CASE("lock tracker: what loads unlocked, or we unlock for an event, is nobody's doing") {
  LockTracker t;
  CHECK(t.committed(kSafe));                // someone unlocked it elsewhere
  CHECK_FALSE(scanLock(t, kSafe, true));    // it loads locked here: noted, still to open
  CHECK(t.pending().count(kSafe) == 1);
  t.settle(kSafe);                          // we unlocked it
  CHECK_FALSE(scanLock(t, kSafe, false));   // our doing: not announced again
  CHECK_FALSE(scanLock(t, 0x0003BEEFu, false));  // loads unlocked: never announced
}

TEST_CASE("lock tracker: a lock that unloads, another save, a new session") {
  LockTracker t;
  CHECK_FALSE(scanLock(t, kSafe, true));
  t.endScan();                              // a scan without it: it unloaded
  CHECK_FALSE(scanLock(t, kSafe, false));   // it loads unlocked (a cell reset, say): not announced

  CHECK(t.committed(kSafe));
  t.settle(kSafe);
  t.worldChanged();                         // another save: it may be locked in it
  CHECK(t.pending().count(kSafe) == 1);
  CHECK(t.unlocked(kSafe));

  t.reset();                                // a new session
  CHECK(t.pending().empty());
  CHECK_FALSE(t.unlocked(kSafe));

  CHECK_FALSE(t.committed(0xFF000ABCu));    // made at run time: not every world has it
  CHECK_FALSE(scanLock(t, 0xFF000ABCu, true));
  CHECK_FALSE(scanLock(t, 0xFF000ABCu, false));
  CHECK_FALSE(t.committed(0x14u));          // the player
}

namespace {
constexpr uint32_t kRaider = 0x0006C48Eu;
constexpr uint32_t kRaiderA = 0x0001D8D8u;
constexpr uint32_t kRaiderB = 0x0001D8D9u;
}  // namespace

TEST_CASE("leveled tracker: the host announces each pick once, and again when it changes") {
  LeveledTracker t;
  CHECK(t.observe(kRaider, kRaiderA));        // news: announce
  CHECK_FALSE(t.observe(kRaider, kRaiderA));  // on its way: not twice
  CHECK(t.committed(kRaider, kRaiderA));      // back from the server
  CHECK_FALSE(t.observe(kRaider, kRaiderA));  // known
  CHECK(t.pick(kRaider) == kRaiderA);
  CHECK(t.observe(kRaider, kRaiderB));        // the cell reset: a new pick is news
  CHECK_FALSE(t.observe(kRaider, kRaiderB));
  CHECK(t.committed(kRaider, kRaiderB));
  CHECK(t.pick(kRaider) == kRaiderB);
  CHECK_FALSE(t.committed(kRaider, kRaiderB));  // twice is no news
}

TEST_CASE("leveled tracker: a guest takes the last pick announced") {
  LeveledTracker t;
  CHECK(t.pick(kRaider) == 0);
  CHECK(t.committed(kRaider, kRaiderA));
  CHECK(t.pending().count(kRaider) == 1);
  t.settle(kRaider);                          // it took it
  CHECK(t.pending().empty());
  CHECK(t.committed(kRaider, kRaiderB));      // the host's cell reset
  CHECK(t.pending().count(kRaider) == 1);
  CHECK(t.pick(kRaider) == kRaiderB);
  t.settleAll();
  CHECK(t.pending().empty());
}

TEST_CASE("leveled tracker: another save, a new session, and what every world shares") {
  LeveledTracker t;
  CHECK(t.committed(kRaider, kRaiderA));
  t.settle(kRaider);
  CHECK(t.observe(0x0006C48Fu, kRaiderB));    // in flight when the save changes
  t.worldChanged();                           // another save: its own picks again
  CHECK(t.pending().count(kRaider) == 1);
  CHECK(t.pick(kRaider) == kRaiderA);
  CHECK(t.observe(0x0006C48Fu, kRaiderB));    // announced again from the new save

  t.reset();                                  // a new session
  CHECK(t.pending().empty());
  CHECK(t.pick(kRaider) == 0);
  CHECK(t.picks().empty());

  CHECK_FALSE(t.observe(0xFF000ABCu, kRaiderA));    // made at run time: not every world has it
  CHECK_FALSE(t.committed(0xFF000ABCu, kRaiderA));
  CHECK_FALSE(t.observe(kRaider, 0xFF000123u));     // a pick made at run time
  CHECK_FALSE(t.committed(kRaider, 0xFF000123u));
  CHECK_FALSE(t.observe(0x14u, kRaiderA));          // the player
  CHECK_FALSE(t.observe(kRaider, 0));
}

namespace {
constexpr uint32_t kTire = 0x0001D0DDu;
constexpr uint32_t kWasteland = 0x0000003Cu;

PropPlace outside(float x, float y, float z = 0.0f) {
  PropPlace p;
  p.cell = 0x0000A1B2u;
  p.worldspace = kWasteland;
  p.pos[0] = x;
  p.pos[1] = y;
  p.pos[2] = z;
  return p;
}

// One scan that sees only `refId`, at `place`.
bool scanProp(PropTracker& t, uint32_t refId, const PropPlace& place, uint64_t nowMs) {
  const bool announce = t.observe(refId, place, nowMs);
  t.endScan();
  return announce;
}

// Readings at the same place until it counts as at rest; true if any of them announced it.
bool restProp(PropTracker& t, uint32_t refId, const PropPlace& place, uint64_t& nowMs) {
  bool announced = false;
  for (int i = 0; i <= PropTracker::kStillReadings; ++i) {
    announced = scanProp(t, refId, place, nowMs) || announced;
    nowMs += 500;
  }
  return announced;
}
}  // namespace

TEST_CASE("prop tracker: an object pushed away is announced once it rests") {
  PropTracker t;
  uint64_t now = 0;
  CHECK_FALSE(restProp(t, kTire, outside(100, 100), now));    // it loads: only noted
  CHECK_FALSE(scanProp(t, kTire, outside(140, 100), now));    // rolling
  now += 500;
  CHECK_FALSE(scanProp(t, kTire, outside(180, 110), now));
  now += 500;
  CHECK(restProp(t, kTire, outside(200, 120), now));          // at rest, far off: announce
  CHECK_FALSE(restProp(t, kTire, outside(200, 120), now));    // once
  t.committed(kTire, outside(200, 120));                      // ours, back from the server
  CHECK(t.pending().count(kTire) == 1);
  CHECK_FALSE(restProp(t, kTire, outside(210, 125), now));    // a nudge is not a move
}

TEST_CASE("prop tracker: small nudges add up to a move") {
  PropTracker t;
  uint64_t now = 0;
  CHECK_FALSE(restProp(t, kTire, outside(0, 0), now));
  CHECK_FALSE(restProp(t, kTire, outside(15, 0), now));
  CHECK(restProp(t, kTire, outside(30, 0), now));             // 30 units from where it rested
}

TEST_CASE("prop tracker: an object carried here is moving here, one we place is not") {
  PropTracker t;
  uint64_t now = 0;
  CHECK_FALSE(scanProp(t, kTire, outside(0, 0, 100), now));   // loads mid-air
  now += 250;
  CHECK_FALSE(scanProp(t, kTire, outside(0, 0, 60), now));    // falls: not rested yet, not streamed
  CHECK_FALSE(t.movingHere(kTire));
  now += 250;
  CHECK_FALSE(restProp(t, kTire, outside(0, 0, 0), now));
  CHECK_FALSE(t.movingHere(kTire));
  CHECK_FALSE(scanProp(t, kTire, outside(4, 0, 0), now));     // a nudge
  CHECK_FALSE(t.movingHere(kTire));
  now += 250;
  CHECK_FALSE(scanProp(t, kTire, outside(20, 0, 30), now));   // picked up and carried
  CHECK(t.movingHere(kTire));
  now += 250;
  CHECK_FALSE(scanProp(t, kTire, outside(20, 0, 30), now));   // held still in the air
  CHECK_FALSE(t.movingHere(kTire));
  now += 250;
  t.moving(kTire, now);                                        // now we place it (another world moves it)
  CHECK_FALSE(scanProp(t, kTire, outside(60, 0, 30), now));
  CHECK_FALSE(t.movingHere(kTire));
}

TEST_CASE("prop tracker: settling as it loads is not a move") {
  PropTracker t;
  uint64_t now = 0;
  CHECK_FALSE(scanProp(t, kTire, outside(0, 0, 100), now));   // loads mid-air
  now += 500;
  CHECK_FALSE(scanProp(t, kTire, outside(0, 0, 60), now));    // falls
  now += 500;
  CHECK_FALSE(restProp(t, kTire, outside(0, 0, 0), now));     // lands: where it lies
}

TEST_CASE("prop tracker: where we put it, and where it rolls from there, is ours") {
  PropTracker t;
  uint64_t now = 0;
  CHECK_FALSE(restProp(t, kTire, outside(0, 0), now));
  t.committed(kTire, outside(300, 0));                        // moved in another world
  t.moving(kTire, now);                                       // so we put it there
  CHECK(t.ours(kTire));
  CHECK_FALSE(restProp(t, kTire, outside(300, 0), now));      // resting there, inside our time
  for (int i = 0; i < 4; ++i) {                               // past our time, rolling on
    CHECK_FALSE(scanProp(t, kTire, outside(300.0f + 20.0f * static_cast<float>(i + 1), 0), now));
    now += 500;
  }
  CHECK_FALSE(restProp(t, kTire, outside(400, 0), now));      // its first rest after our move
  CHECK_FALSE(t.ours(kTire));
  CHECK(restProp(t, kTire, outside(500, 0), now));            // a later push is news again
}

TEST_CASE("prop tracker: one we placed that never reads still is ours only for a while") {
  PropTracker t;
  uint64_t now = 0;
  CHECK_FALSE(restProp(t, kTire, outside(0, 0), now));
  t.moving(kTire, now);                                       // we put it here, and it jitters
  float x = 0;
  for (uint64_t end = now + PropTracker::kOursMs + PropTracker::kOursGraceMs; now < end; now += 250) {
    x = x > 0 ? 0.0f : 2.0f;
    CHECK_FALSE(scanProp(t, kTire, outside(x, 0), now));
    CHECK_FALSE(t.movingHere(kTire));
  }
  CHECK_FALSE(scanProp(t, kTire, outside(x, 0), now));        // our time is over
  CHECK_FALSE(t.ours(kTire));
  now += 250;
  CHECK_FALSE(scanProp(t, kTire, outside(40, 0, 20), now));   // picked up here
  CHECK(t.movingHere(kTire));
  now += 250;
  CHECK(restProp(t, kTire, outside(60, 0), now));             // and dropped: news
}

TEST_CASE("prop tracker: a corpse falling where it died is no news, a drag after it is") {
  PropTracker t;
  uint64_t now = 0;
  CHECK_FALSE(scanProp(t, kRaider, outside(0, 0, 120), now));  // its body as it dies: the head up high
  CHECK_FALSE(t.restedHere(kRaider));                          // not to be moved here yet
  now += 250;
  CHECK_FALSE(scanProp(t, kRaider, outside(60, 0, 40), now));  // falling
  CHECK_FALSE(t.movingHere(kRaider));
  now += 250;
  CHECK_FALSE(restProp(t, kRaider, outside(130, 0, 8), now));  // on the ground: where it lies
  CHECK(t.restedHere(kRaider));
  CHECK_FALSE(scanProp(t, kRaider, outside(180, 20, 8), now)); // dragged away
  CHECK(t.movingHere(kRaider));
  now += 250;
  CHECK(restProp(t, kRaider, outside(400, 60, 8), now));       // and left: news
  t.endScan();                                                 // a scan without it: unloaded
  CHECK_FALSE(t.restedHere(kRaider));                          // back to settling when it loads
}

TEST_CASE("prop tracker: moving it to the shared place is not news") {
  PropTracker t;
  uint64_t now = 0;
  CHECK_FALSE(restProp(t, kTire, outside(0, 0), now));
  t.committed(kTire, outside(300, 0));
  CHECK_FALSE(restProp(t, kTire, outside(305, 0), now));      // someone here pushed it there too
}

TEST_CASE("prop tracker: places apart, unloading, another save, a new session") {
  PropPlace inside;
  inside.cell = 0x1234u;
  PropPlace otherRoom = inside;
  otherRoom.cell = 0x5678u;
  CHECK(PropTracker::apart(inside, otherRoom));               // another interior
  CHECK_FALSE(PropTracker::apart(inside, inside));
  PropPlace nextCell = outside(10, 0);
  nextCell.cell = 0x0000A1B3u;
  CHECK_FALSE(PropTracker::apart(outside(0, 0), nextCell));   // outside, the cell does not matter
  CHECK(PropTracker::apart(outside(0, 0), inside));

  PropTracker t;
  uint64_t now = 0;
  CHECK_FALSE(restProp(t, kTire, outside(0, 0), now));
  t.endScan();                                                // unloaded (or picked up)
  CHECK_FALSE(restProp(t, kTire, outside(500, 0), now));      // back elsewhere: only noted

  t.keep(kTire);                                              // loaded but not read this scan
  t.endScan();
  CHECK(restProp(t, kTire, outside(900, 0), now));            // still tracked

  t.committed(kTire, outside(900, 0));
  t.committed(0x2222u, outside(0, 0));
  t.settle(kTire);
  t.settle(0x2222u);
  t.worldChanged();
  CHECK(t.pending().size() == 2);
  t.reset();
  CHECK(t.pending().empty());
  PropPlace sh;
  CHECK_FALSE(t.shared(kTire, sh));
  t.committed(0xFF000ABCu, outside(0, 0));                    // made at run time: not shared
  CHECK(t.pending().empty());
}

// ——— Downed players (0.2.3) ———

namespace {

DownedMate mate(uint8_t slot, float distance, bool crouching = false, bool down = false, bool sameSpace = true) {
  DownedMate m;
  m.slot = slot;
  m.distance = distance;
  m.crouching = crouching;
  m.down = down;
  m.sameSpace = sameSpace;
  return m;
}

}  // namespace

TEST_CASE("downed: only with a teammate up to help") {
  CHECK_FALSE(DownedRules::mayGoDown({}));
  CHECK(DownedRules::mayGoDown({mate(2, 5000)}));
  CHECK_FALSE(DownedRules::mayGoDown({mate(2, 100, false, true)}));
  CHECK(DownedRules::mayGoDown({mate(2, 100, false, true), mate(3, 9000, false, false, false)}));
}

TEST_CASE("downed: a teammate crouching next to you helps you up") {
  DownedRules r;
  CHECK(r.update(0, false, {mate(2, 100)}).action == DownedRules::Action::None);
  CHECK(r.update(1000, true, {mate(2, 100)}).action == DownedRules::Action::WentDown);
  CHECK(r.down());
  CHECK(r.update(1100, true, {mate(2, 100)}).action == DownedRules::Action::None);   // standing next to you is not helping
  auto s = r.update(1200, true, {mate(2, 100, true)});
  CHECK(s.action == DownedRules::Action::Helping);
  CHECK(s.slot == 2);
  CHECK(r.update(1200 + DownedRules::kHelpMs - 1, true, {mate(2, 100, true)}).action == DownedRules::Action::None);
  s = r.update(1200 + DownedRules::kHelpMs, true, {mate(2, 100, true)});
  CHECK(s.action == DownedRules::Action::HelpedUp);
  CHECK(s.slot == 2);
  CHECK_FALSE(r.down());
  CHECK(r.update(5000, false, {mate(2, 100, true)}).action == DownedRules::Action::None);
}

TEST_CASE("downed: helping starts over when the helper stops") {
  DownedRules r;
  r.update(0, true, {});
  CHECK(r.update(100, true, {mate(2, 100, true)}).action == DownedRules::Action::Helping);
  CHECK(r.update(1500, true, {mate(2, 100, false)}).action == DownedRules::Action::None);   // stood up
  CHECK(r.update(1600, true, {mate(2, 100, true)}).action == DownedRules::Action::Helping);
  CHECK(r.update(1600 + DownedRules::kHelpMs - 1, true, {mate(2, 100, true)}).action == DownedRules::Action::None);
  // Too far, down themselves, or elsewhere: not helping.
  DownedRules q;
  q.update(0, true, {});
  CHECK(q.update(100, true, {mate(2, DownedRules::kHelpUnits + 1, true)}).action == DownedRules::Action::None);
  CHECK(q.update(200, true, {mate(2, 50, true, true)}).action == DownedRules::Action::None);
  CHECK(q.update(300, true, {mate(2, 50, true, false, false)}).action == DownedRules::Action::None);
  // The one helping keeps the progress when another joins.
  CHECK(q.update(400, true, {mate(3, 80, true)}).action == DownedRules::Action::Helping);
  CHECK(q.update(500, true, {mate(2, 60, true), mate(3, 80, true)}).action == DownedRules::Action::None);
  CHECK(q.update(400 + DownedRules::kHelpMs, true, {mate(2, 60, true), mate(3, 80, true)}).slot == 3);
}

TEST_CASE("downed: nobody helps: up after a while, next to a teammate if none is around") {
  DownedRules r;
  r.update(0, true, {mate(2, 400)});
  CHECK(r.update(DownedRules::kDownMs - 1, true, {mate(2, 400)}).action == DownedRules::Action::None);
  CHECK(r.update(DownedRules::kDownMs, true, {mate(2, 400)}).action == DownedRules::Action::GotUp);   // a teammate around
  CHECK_FALSE(r.down());

  DownedRules far;
  far.update(0, true, {});
  auto s = far.update(DownedRules::kDownMs, true, {mate(2, 400, false, true), mate(3, 0, false, false, false)});
  CHECK(s.action == DownedRules::Action::GotUpNextTo);
  CHECK(s.slot == 3);

  DownedRules alone;
  alone.update(0, true, {});
  CHECK(alone.update(DownedRules::kDownMs, true, {mate(2, 400, false, true)}).action == DownedRules::Action::GotUp);
}

TEST_CASE("downed: a Stimpak gets the player up at once") {
  DownedRules r;
  CHECK(r.revive(2).action == DownedRules::Action::None);  // not down: nothing to revive
  r.update(0, true, {mate(2, 100)});
  r.update(100, true, {mate(2, 100, true)});  // helping by crouching, too
  const auto s = r.revive(3);
  CHECK(s.action == DownedRules::Action::Revived);
  CHECK(s.slot == 3);
  CHECK_FALSE(r.down());
  CHECK(r.update(200, false, {mate(2, 100, true)}).action == DownedRules::Action::None);
  CHECK(r.revive(3).action == DownedRules::Action::None);  // a second Stimpak finds them up
}

TEST_CASE("downed: the game getting the player up ends it") {
  DownedRules r;
  r.update(0, true, {});
  CHECK(r.update(100, false, {}).action == DownedRules::Action::UpByGame);
  CHECK_FALSE(r.down());
  r.update(200, true, {});
  r.reset();
  CHECK_FALSE(r.down());
}

TEST_CASE("clock: a guest follows the host's hour the short way around the dial") {
  CHECK(followHostHour(10.0f, 10.01f).kind == ClockStep::Kind::None);  // within two game minutes
  auto s = followHostHour(10.0f, 11.5f);
  CHECK(s.kind == ClockStep::Kind::Advance);
  CHECK(s.hours == doctest::Approx(1.5f));
  s = followHostHour(18.0f, 10.0f);  // the guest waited eight hours
  CHECK(s.kind == ClockStep::Kind::Rewind);
  CHECK(s.hours == doctest::Approx(8.0f));
  s = followHostHour(23.5f, 0.5f);  // across midnight: an hour on, not 23 back
  CHECK(s.kind == ClockStep::Kind::Advance);
  CHECK(s.hours == doctest::Approx(1.0f));
  s = followHostHour(0.5f, 23.5f);
  CHECK(s.kind == ClockStep::Kind::Rewind);
  CHECK(s.hours == doctest::Approx(1.0f));
  CHECK(followHostHour(std::numeric_limits<float>::quiet_NaN(), 3.0f).kind == ClockStep::Kind::None);
}

TEST_CASE("clock: the host's hour runs on while the message travels, and a wait is a jump") {
  CHECK(hourLater(12.0f, 30.0f, 120000) == doctest::Approx(13.0f));  // two real minutes at 30x
  CHECK(hourLater(23.9f, 30.0f, 24000) == doctest::Approx(0.1f).epsilon(0.01));  // past midnight
  CHECK_FALSE(clockJumped(12.0f, 12.0f + 30.0f / 3600.0f, 30.0f, 1000));  // a second's worth
  CHECK(clockJumped(12.0f, 20.0f, 30.0f, 1000));                           // waited eight hours
  CHECK(clockJumped(23.0f, 7.0f, 30.0f, 1000));                            // slept past midnight
}

TEST_CASE("weather: held while outside in the host's worldspace, forced right after a load") {
  using S = WeatherFollower::Step;
  WeatherFollower w;
  constexpr uint32_t kAnchorage = 0x5D2, kClear = 0x0004A0DE, kRain = 0x0001A40D;
  CHECK(w.step(kWasteland, kClear, 0, kRain) == S::None);  // we are inside: as it is
  CHECK(w.step(kWasteland, kClear, kWasteland, kRain) == S::Force);  // first time out: at once
  CHECK(w.held() == kClear);
  CHECK(w.step(kWasteland, kClear, kWasteland, kClear) == S::None);
  CHECK(w.step(kWasteland, kRain, kWasteland, kClear) == S::Override);  // the host's sky changes: ours over time
  CHECK(w.held() == kRain);
  CHECK(w.step(0, kRain, kWasteland, kRain) == S::None);  // the host went inside: keep it
  CHECK(w.step(kAnchorage, kClear, kWasteland, kRain) == S::Release);  // other worldspaces
  w.released();
  CHECK(w.held() == 0);
  CHECK(w.step(kAnchorage, kClear, kWasteland, kRain) == S::None);
  CHECK(w.step(kWasteland, kClear, kWasteland, kRain) == S::Force);  // together again: at once

  // A save taken out the override; after it the same weather is held again, over time.
  w.released();
  CHECK(w.step(kWasteland, kClear, kWasteland, kClear) == S::Override);
  // Another save loaded: at once again, unless the sky already shows it.
  w.reset();
  CHECK(w.step(kWasteland, kClear, kWasteland, kClear) == S::Override);
  w.reset();
  CHECK(w.step(kWasteland, kClear, kWasteland, kRain) == S::Force);
  CHECK(w.step(kWasteland, 0, kWasteland, kRain) == S::None);  // no weather heard
}
