#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <set>

#include "fo3coop/protocol.h"
#include "game.h"

// Host-authoritative NPC synchronization.
//
// The host periodically broadcasts the live state of the non-dynamic actors around it (its cell,
// or every loaded cell outside): position, heading and look pitch, movement flags, weapon state
// and weapon actions (firing, reloading), health, limb conditions, and deaths (with who got the
// kill), its corpses from before the session included. Guests steer the matching NPCs toward that
// state, play the same weapon actions, keep their health and limbs at the host's, and kill them
// when they are dead on the host (crediting the killer); one that is dead only here stays dead.
// What our own weapons leave on them here (a crippled limb, burning, poison) is read off
// and sent to the host as a hit. Inventories stay each player's own. Every controlled NPC is
// released (unrestrained + override cleared) on dialogue, death, cell change, disconnect, and
// right before every save so saves stay clean.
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
  // Guest: this NPC was built anew here (leveled again with the host's pick): its health and limbs
  // are the new one's, not wounds of ours, and our hold on it starts over.
  void rebuilt(uint32_t refId);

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
    uint8_t limbs[fo3coop::kLimbCount] = {255, 255, 255, 255, 255, 255, 255};
    bool limbsDirty = false;
    uint8_t weaponAction = fo3coop::kNoWeaponAction;
    uint8_t weaponActionSeq = 0;
    bool actionSeqKnown = false;
    uint8_t appliedActionSeq = 0;
    uint8_t playedAction = fo3coop::kNoWeaponAction;

    // Guest: what the NPC had here after our last write, to tell our own wounds from the host's.
    bool sensed = false;
    float healthBase = 0;  // points
    float limbBase[fo3coop::kLimbCount] = {};
    uint64_t healthHoldUntil = 0;  // a wound of ours on its way to the host: no healing it meanwhile
    uint64_t limbHoldUntil[fo3coop::kLimbCount] = {};
    uint64_t lastSenseAt = 0;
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
  // Guest: our wounds on it go to the host; the host's health and limbs come here.
  void syncCondition(uint32_t refId, TrackedNpc& t, void* ref, uint64_t nowMs, uint8_t mySlot);
  void applyDeath(uint32_t refId, TrackedNpc& t, void* ref, uint64_t nowMs, uint8_t mySlot, const PuppetRefFn& puppetRefOf);

  std::map<uint32_t, TrackedNpc> npcs_;
  std::set<uint32_t> authoritative_;  // host
  std::set<uint32_t> steered_;        // guest
  uint64_t lastSendAt_ = 0;
  uint64_t lastFrameAt_ = 0;
  uint32_t loggedCell_ = 0;
};
