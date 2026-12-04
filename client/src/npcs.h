#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <set>

#include "fo3coop/protocol.h"
#include "game.h"

// Host-authoritative cell NPC synchronization.
//
// The host periodically broadcasts the live state of the non-dynamic actors in its current cell:
// position, heading and look pitch, movement flags, weapon state, health, and deaths (with who
// got the kill). Guests steer the matching NPCs in the same cell toward that state, keep their
// health at the host's, and kill them when they die on the host, crediting the killer. Their
// inventories stay each player's own. Every controlled NPC is released (unrestrained + override
// cleared) on dialogue, death, cell change, disconnect, and right before every save so saves stay
// clean.
class NpcSync {
public:
  using SendFn = std::function<void(const fo3coop::NpcBatch&)>;
  // The live puppet ref id of a remote player's slot, or 0.
  using PuppetRefFn = std::function<uint32_t(uint8_t slot)>;

  void onBatch(const fo3coop::NpcBatch& batch, uint64_t nowMs);

  void frame(uint64_t nowMs, bool active, bool isHost, bool inCutscene, const game::PlayerSnapshot& me, uint32_t localDialogNpc,
             uint8_t mySlot, const PuppetRefFn& puppetRefOf, const SendFn& sendFn);

  // Restores AI control on all NPCs currently steered by Host updates (before save / world change).
  void releaseAll();
  // A different world or session: also forgets which NPCs were seen alive.
  void reset();

  // Host: the living NPCs we streamed last. Guest: the living NPCs the host drives for us.
  const std::set<uint32_t>& authoritative() const { return authoritative_; }
  const std::set<uint32_t>& steered() const { return steered_; }

private:
  struct TrackedNpc {
    uint32_t cell = 0;
    uint32_t worldspace = 0;
    float targetPos[3] = {0, 0, 0};
    float targetPitch = 0;
    float targetYaw = 0;
    uint16_t moveFlags = 0;
    uint8_t weaponState = 0;
    uint64_t updatedAt = 0;

    uint16_t health = fo3coop::kFullHealth;
    bool healthDirty = false;
    bool dead = false;
    uint8_t killer = fo3coop::kNoSlot;
    bool killApplied = false;
    uint8_t killTries = 0;
    uint64_t killTriedAt = 0;

    bool controlled = false;
    uint32_t appliedAnim = game::anim::kIdle;
    bool appliedAlert = false;
    uint64_t lastAnimAt = 0;
  };

  void releaseOne(uint32_t refId, TrackedNpc& t);
  void applyDeath(uint32_t refId, TrackedNpc& t, void* ref, uint64_t nowMs, uint8_t mySlot, const PuppetRefFn& puppetRefOf);

  std::map<uint32_t, TrackedNpc> npcs_;
  std::set<uint32_t> seenAlive_;      // host: NPCs alive at some point this session (their deaths are news)
  std::set<uint32_t> authoritative_;  // host
  std::set<uint32_t> steered_;        // guest
  uint64_t lastSendAt_ = 0;
  uint64_t lastFrameAt_ = 0;
  uint32_t loggedCell_ = 0;
};
