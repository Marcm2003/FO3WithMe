// The real server over real ENet (localhost), one host bot and three guest bots joining at
// different moments while events and container traffic flow. Checks the session invariants.
#include <doctest/doctest.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <future>
#include <thread>

#include "bot.h"
#include "enet_server.h"

using namespace fo3coop;
using namespace std::chrono_literals;

namespace {

struct LiveServer {
  std::atomic<bool> stop{false};
  std::atomic<uint16_t> port{0};
  std::thread thread;

  LiveServer() {
    server::ServerConfig cfg;
    cfg.hostToken = "it-token";
    cfg.dataDir = std::filesystem::temp_directory_path() / "fo3coop-test-integration";
    thread = std::thread([this, cfg] { server::runServer(cfg, "127.0.0.1", 0, stop, &port); });
    for (int i = 0; i < 200 && port == 0; ++i) std::this_thread::sleep_for(10ms);
    REQUIRE(port != 0);
  }
  ~LiveServer() {
    stop = true;
    thread.join();
  }
};

// Guests join only once the host holds its slot: a fixed head start races ENet's connect on slow
// machines (CI), where a guest's hello can land first and take slot 1. If the host never gets in,
// the checks after `stop` report it.
void waitForWelcome(const std::atomic<uint8_t>& slot) {
  for (int i = 0; i < 1000 && slot == kNoSlot; ++i) std::this_thread::sleep_for(10ms);
}

}  // namespace

TEST_CASE("integration: host + 3 guests over ENet keep one consistent world") {
  LiveServer server;
  std::atomic<bool> stop{false};

  bot::BotOptions host;
  host.port = server.port;
  host.role = Role::Host;
  host.hostToken = "it-token";
  host.name = "Host";
  host.snapshotBytes = 3u << 20;
  host.eventEveryMs = 40;
  std::atomic<uint8_t> hostSlot{kNoSlot};
  host.welcomedSlot = &hostSlot;

  auto hostRun = std::async(std::launch::async, [&] { return bot::runBot(host, stop); });
  waitForWelcome(hostSlot);

  std::vector<bot::BotOptions> guests(3);
  std::vector<std::future<bot::BotResult>> guestRuns;
  for (size_t i = 0; i < guests.size(); ++i) {
    guests[i].port = server.port;
    guests[i].name = "Guest" + std::to_string(i + 1);
    guests[i].eventEveryMs = 60;
    guestRuns.push_back(std::async(std::launch::async, [&, i] { return bot::runBot(guests[i], stop); }));
    std::this_thread::sleep_for(400ms);  // join while the world keeps moving
  }
  std::this_thread::sleep_for(2500ms);
  stop = true;

  const auto h = hostRun.get();
  std::vector<bot::BotResult> g;
  for (auto& f : guestRuns) g.push_back(f.get());

  REQUIRE(h.connected);
  CHECK(h.reachedLive);
  CHECK(h.slot == 1);
  CHECK(h.gaps == 0);
  CHECK(h.malformed == 0);
  CHECK(h.events.size() > 20);

  for (const auto& r : g) {
    INFO(r.rejectDetail);
    REQUIRE(r.connected);
    CHECK_FALSE(r.rejected);
    CHECK(r.reachedLive);
    CHECK(r.snapshotOk);
    CHECK(r.gaps == 0);
    CHECK(r.malformed == 0);
    CHECK(r.playerStates > 0);
    REQUIRE_FALSE(r.events.empty());
    // A guest sees every event after its snapshot, contiguously…
    CHECK(r.events.begin()->first == r.snapshotSeq + 1);
    CHECK(r.events.rbegin()->first - r.events.begin()->first + 1 == r.events.size());
    // …and each one is the same event the host saw under that number.
    for (const auto& [seq, hash] : r.events) {
      auto it = h.events.find(seq);
      if (it != h.events.end()) CHECK(it->second == hash);
    }
  }

  // Nobody ever held the shared container at the same time as someone else.
  std::vector<bot::Hold> holds = h.holds;
  for (const auto& r : g) holds.insert(holds.end(), r.holds.begin(), r.holds.end());
  CHECK(holds.size() > 10);
  for (size_t i = 0; i < holds.size(); ++i)
    for (size_t j = i + 1; j < holds.size(); ++j) {
      const bool apart = holds[i].toUs <= holds[j].fromUs || holds[j].toUs <= holds[i].fromUs;
      CHECK(apart);
    }
}

TEST_CASE("integration: an incompatible guest is refused over the wire") {
  LiveServer server;
  std::atomic<bool> stop{false};
  bot::BotOptions host;
  host.port = server.port;
  host.role = Role::Host;
  host.hostToken = "it-token";
  host.name = "Host";
  host.eventEveryMs = 0;
  host.useContainers = false;
  std::atomic<uint8_t> hostSlot{kNoSlot};
  host.welcomedSlot = &hostSlot;
  auto hostRun = std::async(std::launch::async, [&] { return bot::runBot(host, stop); });
  waitForWelcome(hostSlot);

  bot::BotOptions odd;
  odd.port = server.port;
  odd.name = "Odd";
  odd.durationMs = 3000;
  odd.compat = bot::fakeCompat();
  odd.compat.plugins.push_back({"Zeta.esm", 1, 1});
  const auto r = bot::runBot(odd, stop);
  stop = true;
  hostRun.get();

  CHECK(r.rejected);
  CHECK(r.rejectReason == RejectReason::Incompatible);
  CHECK(r.rejectDetail.find("Zeta.esm") != std::string::npos);
}
