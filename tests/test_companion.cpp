// The companions' brain (tools/bot/companion.h), and one in a real server with a host bot.
#include <doctest/doctest.h>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <thread>

#include "bot.h"
#include "companion.h"
#include "enet_server.h"

using namespace fo3coop;
using bot::CompanionBrain;

namespace {

PlayerState leaderAt(float x, float y, uint32_t cell = 5) {
  PlayerState s;
  s.worldspace = 0x3C;
  s.cell = cell;
  s.pos[0] = x;
  s.pos[1] = y;
  return s;
}

NpcBatch oneNpc(float x, float y, uint8_t flags) {
  NpcBatch b;
  b.worldspace = 0x3C;
  b.cell = 5;
  NpcPose n;
  n.refId = 0x1234;
  n.pos[0] = x;
  n.pos[1] = y;
  n.flags = flags;
  b.npcs.push_back(n);
  return b;
}

// Runs `ms` in steps of 50, feeding the same NPCs; returns the hits dealt.
size_t run(CompanionBrain& b, uint64_t& t, uint64_t ms, PlayerState& out, const NpcBatch* npcs = nullptr) {
  std::vector<CombatMsg> hits;
  for (const uint64_t end = t + ms; t < end; t += 50) {
    if (npcs) b.onNpcs(*npcs, t);
    b.update(t, out, hits);
  }
  return hits.size();
}

}  // namespace

TEST_CASE("companion: follows along the leader's own path and stops behind") {
  CompanionBrain b(0);
  PlayerState out;
  std::vector<CombatMsg> none;
  CHECK_FALSE(b.update(1000, out, none));
  uint64_t t = 1000;
  // Around a corner: 2000 along X, then 2000 along Y.
  float worst = 0;
  for (int i = 0; i <= 200; ++i, t += 50) {
    b.onLeader(leaderAt(static_cast<float>(std::min(i, 100) * 20), static_cast<float>(std::max(0, i - 100) * 20)));
    b.update(t, out, none);
    if (i > 10) worst = std::max(worst, std::min(std::fabs(out.pos[1]), std::fabs(out.pos[0] - 2000)));
  }
  CHECK(worst < 80);  // never cuts the corner
  run(b, t, 10000, out);
  CHECK(out.moveFlags == 0);
  const float gap = std::hypot(out.pos[0] - 2000, out.pos[1] - 2000);
  CHECK(gap > 100);
  CHECK(gap < 200);
}

TEST_CASE("companion: goes through doors with the leader") {
  CompanionBrain b(1);
  PlayerState out;
  uint64_t t = 1000;
  b.onLeader(leaderAt(0, 0));
  run(b, t, 200, out);
  PlayerState inside = leaderAt(9000, -4000, 77);
  inside.worldspace = 0;
  b.onLeader(inside);
  run(b, t, 100, out);
  CHECK(out.worldspace == 0);
  CHECK(out.cell == 77);
  CHECK(std::hypot(out.pos[0] - 9000, out.pos[1] + 4000) < 100);
}

TEST_CASE("companion: shoots hostile NPCs only, facing them, and reloads") {
  PlayerState out;
  const auto hostile = oneNpc(800, 0, npcflag::kInCombat | npcflag::kHostile);
  const auto townsman = oneNpc(800, 0, npcflag::kInCombat);
  const auto corpse = oneNpc(800, 0, npcflag::kHostile | npcflag::kDead);
  for (const auto* npcs : {&townsman, &corpse}) {
    CompanionBrain b(0);
    uint64_t t = 1000;
    b.onLeader(leaderAt(0, 0));
    CHECK(run(b, t, 10000, out, npcs) == 0);
    CHECK(out.weaponState == 0);
  }
  CompanionBrain b(0);
  uint64_t t = 1000;
  b.onLeader(leaderAt(0, 0));
  const size_t hits = run(b, t, 30000, out, &hostile);
  CHECK(hits > 8);
  CHECK(hits < 30);
  CHECK(out.weaponState == 1);
  CHECK(out.rotZ == doctest::Approx(1.57f).epsilon(0.1));
  b.fire = false;
  CHECK(run(b, t, 5000, out, &hostile) == 0);
  run(b, t, 6000, out);
  CHECK(out.weaponState == 0);
}

TEST_CASE("companion: goes down, and a teammate helps it up") {
  CompanionBrain b(0);
  PlayerState out;
  uint64_t t = 1000;
  b.onLeader(leaderAt(0, 0));
  run(b, t, 100, out);
  CombatMsg hit;
  hit.op = CombatOp::PlayerHit;
  hit.ref = 9;
  hit.health = 250;
  b.onHit(hit, t);
  run(b, t, 100, out);
  CHECK((out.flags & pstate::kDowned) != 0);
  InteractMsg help;
  help.op = InteractOp::Revive;
  b.onHelp(help);
  run(b, t, 100, out);
  CHECK((out.flags & pstate::kDowned) == 0);
  CHECK(out.health > 100);
}

TEST_CASE("companion: joins a real server and goes live beside the host") {
  std::atomic<bool> stopServer{false}, stopHost{false};
  std::atomic<uint16_t> port{0};
  std::atomic<uint8_t> slot{kNoSlot};
  server::ServerConfig cfg;
  cfg.hostToken = "companion-token";
  cfg.dataDir = std::filesystem::temp_directory_path() / "fo3coop-test-companion";
  std::thread serverThread([&] { server::runServer(cfg, "127.0.0.1", 0, stopServer, &port); });
  for (int i = 0; i < 300 && !port; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
  bot::BotOptions host;
  host.port = port;
  host.role = Role::Host;
  host.hostToken = cfg.hostToken;
  host.name = "Host";
  host.snapshotBytes = 1 << 16;
  host.useContainers = false;
  host.welcomedSlot = &slot;
  std::thread hostThread([&] { bot::runBot(host, stopHost); });
  for (int i = 0; i < 1000 && slot == kNoSlot; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
  bot::CompanionOptions o;
  o.port = port;
  o.compat = bot::fakeCompat();
  bot::CompanionOrders orders;
  std::thread timer([&] { std::this_thread::sleep_for(std::chrono::seconds(2)); orders.quit = true; });
  const auto r = bot::runCompanion(o, orders);
  timer.join();
  stopHost = true;
  hostThread.join();
  stopServer = true;
  serverThread.join();
  CHECK(r.reachedLive);
  CHECK(r.statesSent > 5);
}
