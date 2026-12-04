#pragma once
#include <atomic>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "fo3coop/protocol.h"

// A headless player: the real ClientSession over a real ENet connection, with the game replaced
// by synthetic behavior. Used by the integration test and by hand (fo3coop-bot.exe).
namespace fo3coop::bot {

struct BotOptions {
  std::string server = "127.0.0.1";
  uint16_t port = kDefaultPort;
  Role role = Role::Guest;
  std::string hostToken;
  std::string name = "Bot";
  std::string id;              // defaults to "bot-" + name
  bool worldSync = true;       // host: guests load its world
  uint32_t snapshotBytes = 2u << 20;  // host: size of the synthetic world
  uint32_t eventEveryMs = 100;
  bool useContainers = true;
  uint32_t containerRef = 0x0001F00D;
  uint32_t durationMs = 0;     // 0 = until `stop`
  CompatProfile compat;        // empty = fakeCompat()
  std::atomic<uint8_t>* welcomedSlot = nullptr;  // optional: set to our slot as soon as the server welcomes us
};

struct Hold {
  uint32_t ref = 0;
  int64_t fromUs = 0;
  int64_t toUs = 0;
};

struct BotResult {
  bool connected = false;
  bool rejected = false;
  RejectReason rejectReason = RejectReason::Malformed;
  std::string rejectDetail;
  uint8_t slot = kNoSlot;
  bool reachedLive = false;
  bool snapshotOk = false;
  uint64_t snapshotSeq = 0;
  std::map<uint64_t, uint32_t> events;  // seq → hash of (origin, kind, payload)
  uint32_t gaps = 0;
  uint32_t malformed = 0;
  uint32_t playerStates = 0;
  uint32_t proposed = 0;
  std::vector<Hold> holds;
  Phase finalPhase = Phase::Handshake;
};

CompatProfile fakeCompat();
// The synthetic world every host bot serves and every guest bot checks.
std::vector<uint8_t> fakeWorld(uint32_t size);
// Microseconds on a clock shared by every thread of the process.
int64_t nowUs();

BotResult runBot(const BotOptions& options, const std::atomic<bool>& stop);

}  // namespace fo3coop::bot
