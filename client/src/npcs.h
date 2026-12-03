#pragma once
#include <cstdint>
#include <functional>
#include <map>

#include "fo3coop/protocol.h"
#include "game.h"

// Host-authoritative cell NPC synchronization.
//
// Host periodically broadcasts live poses (position, heading, movement flags, weapon state) of
// non-dynamic Actor references in its current cell. Guests smoothly steer matching NPCs in the
// same cell so Dad, Amata, guards, and creatures appear in the exact same place for both players.
// Every controlled NPC is released (unrestrained + override cleared) on dialogue, cell change,
// disconnect, and right before every save so saves stay 100% clean.
class NpcSync {
public:
  using SendFn = std::function<void(const fo3coop::NpcBatch&)>;

  void onBatch(const fo3coop::NpcBatch& batch, uint64_t nowMs);

  void frame(uint64_t nowMs, bool active, bool isHost, bool inCutscene, const game::PlayerSnapshot& me, uint32_t localDialogNpc,
             const SendFn& sendFn);

  // Restores AI control on all NPCs currently steered by Host updates (before save / world change).
  void releaseAll();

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

    bool controlled = false;
    uint32_t appliedAnim = game::anim::kIdle;
    bool appliedAlert = false;
    uint64_t lastAnimAt = 0;
  };

  void releaseOne(uint32_t refId, TrackedNpc& t);

  std::map<uint32_t, TrackedNpc> npcs_;
  uint64_t lastSendAt_ = 0;
  uint64_t lastFrameAt_ = 0;
  uint32_t loggedCell_ = 0;
};
