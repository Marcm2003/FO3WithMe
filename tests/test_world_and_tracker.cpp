#include <cstdint>

#include <doctest/doctest.h>
#include "fo3coop/quest_sync.h"
#include "fo3coop/remote_tracker.h"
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
