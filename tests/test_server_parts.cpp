#include <doctest/doctest.h>

#include <filesystem>

#include "event_log.h"
#include "ownership.h"
#include "player_store.h"

using namespace fo3coop::server;

TEST_CASE("event log numbers, replays and trims") {
  EventLog log;
  CHECK(log.lastSeq() == 0);
  CHECK(log.covers(0));
  CHECK(log.append(1, 0, {1}) == 1);
  CHECK(log.append(2, 0, {2}) == 2);
  CHECK(log.append(1, 0, {3}) == 3);
  CHECK(log.after(1).size() == 2);
  CHECK(log.after(1)[0]->seq == 2);
  CHECK(log.covers(0));
  CHECK(log.covers(3));
  CHECK_FALSE(log.covers(4));  // nobody can be ahead of the log

  log.trimThrough(2);
  CHECK(log.count() == 1);
  CHECK_FALSE(log.covers(1));
  CHECK(log.covers(2));
  CHECK(log.after(2).size() == 1);

  log.reset();
  CHECK(log.lastSeq() == 0);
  CHECK(log.append(1, 0, {}) == 1);
}

TEST_CASE("event log drops the oldest when full, and says so") {
  EventLog log(100);
  for (int i = 0; i < 20; ++i) log.append(1, 0, std::vector<uint8_t>(10, 0));
  CHECK(log.bytes() <= 100);
  CHECK(log.lastSeq() == 20);
  CHECK_FALSE(log.covers(0));
  CHECK(log.covers(log.lastSeq()));
}

TEST_CASE("cell ownership: sticky, host first, frozen when everyone pauses") {
  CellAuthority a;
  a.addPlayer(1, true, 1);   // host
  a.addPlayer(2, false, 2);
  a.addPlayer(3, false, 3);
  const uint32_t cell = 0x1000;

  auto ch = a.setPresence(2, false, {cell});
  REQUIRE(ch.size() == 1);
  CHECK(ch[0].owner == 2);
  CHECK(ch[0].previous == 0);

  // The host arrives: ownership does not move while the owner is eligible.
  CHECK(a.setPresence(1, false, {cell}).empty());
  CHECK(a.ownerOf(cell) == 2);

  // The owner opens a menu: the host takes it (host before earlier-joined guests).
  a.setPresence(3, false, {cell});
  ch = a.setPresence(2, true, {cell});
  REQUIRE(ch.size() == 1);
  CHECK(ch[0].owner == 1);
  CHECK(ch[0].previous == 2);

  // Back from the menu: no ping-pong.
  CHECK(a.setPresence(2, false, {cell}).empty());
  CHECK(a.ownerOf(cell) == 1);

  // Everyone paused: frozen with the current owner.
  a.setPresence(2, true, {cell});
  a.setPresence(3, true, {cell});
  CHECK(a.setPresence(1, true, {cell}).empty());
  CHECK(a.ownerOf(cell) == 1);

  // The owner unloads the cell while the others are paused: one of them keeps it (earliest).
  ch = a.setPresence(1, false, {});
  REQUIRE(ch.size() == 1);
  CHECK(ch[0].owner == 2);

  // The last ones leave: no owner.
  a.removePlayer(2);
  CHECK(a.ownerOf(cell) == 3);
  ch = a.removePlayer(3);
  REQUIRE(ch.size() == 1);
  CHECK(ch[0].owner == 0);
  CHECK(a.ownedCells() == 0);
}

TEST_CASE("player store writes atomically and keeps ids inside its folder") {
  const auto root = std::filesystem::temp_directory_path() / "fo3coop-test-store";
  std::filesystem::remove_all(root);
  PlayerStore store(root);
  CHECK(PlayerStore::safeName("../../evil") == "~2e~2e~2f~2e~2e~2fevil");
  CHECK(PlayerStore::safeName("player_42-a") == "player_42-a");

  std::string error;
  REQUIRE(store.save("world-1", "pau", {1, 2, 3}, &error));
  REQUIRE(store.save("world-1", "pau", {4, 5}, &error));
  auto back = store.load("world-1", "pau");
  REQUIRE(back);
  CHECK(*back == std::vector<uint8_t>{4, 5});
  CHECK_FALSE(store.load("world-2", "pau"));
  std::filesystem::remove_all(root);
}
