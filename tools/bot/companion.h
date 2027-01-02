#pragma once
#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <random>
#include <string>
#include <vector>

#include "fo3coop/protocol.h"

// Companions without a game: bots that join a real session, follow the host and shoot at what
// fights them. They see what any guest is sent (players and the host's NPC stream) and nothing of
// the world's geometry, so they walk exactly where the host walked and may shoot through a wall.
namespace fo3coop::bot {

// Decides; no clock and no network of its own, so tests drive it.
class CompanionBrain {
public:
  explicit CompanionBrain(int index, uint32_t seed = 1) : index_(index), random_(seed) {}

  void onLeader(const PlayerState& s);
  void onNpcs(const NpcBatch& b, uint64_t nowMs);
  void onHit(const CombatMsg& m, uint64_t nowMs);
  void onHelp(const InteractMsg& m);  // a stimpak, or helped up

  // Advances to `nowMs`. False until the leader was seen. Hits on NPCs are added to `hits`.
  bool update(uint64_t nowMs, PlayerState& out, std::vector<CombatMsg>& hits);

  bool follow = true, fire = true;
  float health() const { return health_; }
  bool downed() const { return downedUntil_ != 0; }
  uint32_t target() const { return target_; }
  int kills() const { return kills_; }

private:
  struct Point { float x, y, z; };
  const NpcPose* pickTarget() const;
  void walk(float dt);
  void teleportToLeader();

  int index_;
  std::mt19937 random_;
  std::optional<PlayerState> leader_;
  std::deque<Point> trail_;  // where the leader walked, oldest first
  PlayerState me_;
  bool placed_ = false;
  std::vector<NpcPose> npcs_;
  uint32_t npcWorld_ = 0, npcCell_ = 0;
  uint64_t npcsAt_ = 0, last_ = 0, targetSince_ = 0, lastTargetAt_ = 0, nextShot_ = 0, downedUntil_ = 0, lastHurt_ = 0;
  uint32_t target_ = 0;
  int rounds_ = 12, kills_ = 0;
  float health_ = 100;
};

struct CompanionOptions {
  std::string server = "127.0.0.1";
  uint16_t port = kDefaultPort;
  std::string name = "Companion";
  int index = 0;
  uint32_t pillColor = 0;
  CompatProfile compat;
  std::function<void(const char* doing, int health, int kills)> report;  // twice a second
};

struct CompanionResult {
  bool reachedLive = false, rejected = false;
  std::string rejectDetail;
  uint32_t statesSent = 0, hitsSent = 0;
};

// What the person typed or the DevKit sent, one per line: follow, stay, fire, hold, quit.
struct CompanionOrders {
  std::atomic<bool> follow{true}, fire{true}, quit{false};
};

CompanionResult runCompanion(const CompanionOptions& options, CompanionOrders& orders);

}  // namespace fo3coop::bot
