#pragma once
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "fo3coop/motion.h"
#include "fo3coop/protocol.h"
#include "fo3coop/remote_tracker.h"
#include "game.h"

// Remote players drawn as actors in this game (M1, "Ghosts").
//
// Each remote player gets a temporary cloned TESNPC base form (never saved in .fos) carrying their
// exact race/face/hair/gender/name, and an actor reference placed while in the same space. The
// actor is restrained, solid and hittable (what a hit on it does is combat.h's call), marked as a
// PlayerTeammate (compass & local-map ally), dressed with their equipped items, and driven every
// frame with position, look yaw+pitch, sneak, weapon draw/holster, and walk/run/strafe/talking
// animations (played again whenever the engine cuts them). Puppets are removed right before every save and
// come back on the next frame; leftovers from a crash are purged after every load.
class Puppets {
public:
  static constexpr uint32_t kBaseForm = 0x000568DF;  // CGPresetCaucasianM06, Fallout3.esm (RE-NOTES)

  struct TagInfo {
    uint8_t slot = 0;
    uint32_t refId = 0;  // live puppet TESObjectREFR id for 0-lag Bip01 Head lookup at render time
    std::string name;
    std::string talkingTo;  // non-empty when talking to an NPC
    float worldPos[3] = {0, 0, 0};
    float headPos[3] = {0, 0, 0};
    bool hasHeadPos = false;
    float scale = 1.0f;
    float distance = 0;
    float relativeBearing = 0;  // radians relative to local player's heading (-pi..pi; 0 = straight ahead)
    bool samePlace = false;
    uint32_t pillColor = 0;  // 0 = auto (cyan party / amber other), else 0x00RRGGBB
    bool pvp = false;        // has PvP on
  };

  void onState(const fo3coop::PlayerState& s, uint64_t nowMs);
  void onLook(const fo3coop::PlayerLook& look);
  void setName(uint8_t slot, const std::string& name);
  void setTalkingNpc(uint8_t slot, uint32_t npcRefId, const std::string& npcName);
  void onPlayerLeft(uint8_t slot);

  // Once per frame on the main thread, between frames. `me` matters only when `inWorld`.
  void frame(uint64_t nowMs, bool inWorld, const game::PlayerSnapshot& me);

  // Takes every puppet out of the world (before a save; when the session ends). They come back on
  // the next frame if they should be there.
  void despawnAll(const char* why);

  // A save was loaded, a new game started or we went to the main menu: our references went with
  // the old world. Forget them, and purge leftovers once the new world is up.
  void worldChanged();

  // Snapshot of remote players for the HUD/3D overlay (nametags + compass markers).
  std::vector<TagInfo> overlayTags(const game::PlayerSnapshot& me) const;

  // Looks up the latest known location of a remote player for Pip-Boy Online teleport.
  bool teleportTarget(uint8_t slot, uint32_t& worldspace, uint32_t& cell, float pos[3], float& yaw, std::string& name) const;

  // True if `slot` has a valid recent state in the same space as `me`.
  bool isSlotNearby(uint8_t slot, const game::PlayerSnapshot& me) const;

  // True if `refId` belongs to one of our remote player puppets (so we don't open NPC dialogue on them).
  bool isPuppetRef(uint32_t refId) const;
  // The live puppets of the players who are down (for the HUD's "Revive" and the Stimpak).
  std::vector<uint32_t> downRefIds() const;
  uint8_t slotForPuppetRef(uint32_t refId) const;
  uint32_t refIdForSlot(uint8_t slot) const;
  // Live puppet ref id -> slot, and the remote players with PvP on (for the hit filter).
  void combatView(std::unordered_map<uint32_t, uint8_t>& puppetSlots, std::set<uint8_t>& pvpSlots) const;
  void triggerEmote(uint8_t slot, uint64_t nowMs);

  void report() const;

private:
  struct Puppet {
    fo3coop::RemoteLocation loc;
    std::string name;
    fo3coop::PlayerLook look;
    bool hasLook = false;
    bool appearanceDirty = false;  // body/face/hair/race/gender changed -> rebuild base + respawn
    bool equipmentDirty = false;
    uint32_t clonedBaseId = 0;
    uint32_t refId = 0;
    uint64_t retryAt = 0;
    fo3coop::MotionFrame shown;  // what the live spawned puppet itself draws

    // Applied state on the live actor reference (so we only call engine fns on changes).
    std::vector<uint32_t> appliedEquipped;
    uint32_t appliedAnim = game::anim::kIdle;
    uint32_t appliedMoveFlags = 0;
    uint64_t lastAnimAt = 0;
    bool appliedSneak = false;
    bool appliedAlert = false;
    // The engine cuts or replaces our animations now and then: what we started, to notice it.
    bool animOk = false;
    void* playedSeq = nullptr;      // the sequence in the slot appliedAnim plays in
    void* playedMoveSeq = nullptr;  // the movement slot's sequence right after we played it
    uint64_t lastAnimCheckAt = 0;
    uint32_t animRestarts = 0;
    uint64_t weaponDiagAt = 0;
    uint64_t weaponCheckAt = 0;  // last check of the weapon while it is out
    uint32_t variantTried = 0;   // last anim variant mismatch played again (playing << 16 | wanted)
    uint64_t aimCheckAt = 0;     // last look at the weapon slot while the weapon is out
    uint64_t actionStartedAt = 0;  // our last draw or weapon action: it plays out before the aim
    uint64_t actionEndsAt = 0;     // when our last weapon action's sequence ends
    std::string boneTarget;        // where the weapon bone goes once our draw or holster reaches its key
    uint64_t boneMoveAt = 0;
    std::string drawnBone;         // where a drawn weapon's bone belongs (the last draw's "prn:")
    uint8_t aimLogs = 0;           // aim lines logged since the spawn (capped)
    uint64_t nextShotAt = 0;       // an automatic weapon's next shot while its firing loop plays
    uint8_t shotLogs = 0;
    uint8_t lostLogs = 0;
    uint8_t actionLogs = 0;        // weapon action lines logged since the spawn (capped)
    uint8_t weaponFixes = 0;     // draws again since the weapon was last seen right
    uint64_t weaponFixedAt = 0;
    bool weaponAnimPending = false;
    uint64_t weaponRetryAt = 0;
    uint8_t weaponAction = fo3coop::kNoWeaponAction;  // the player's latest (PlayerState)
    uint8_t weaponActionSeq = 0;
    bool actionSeqKnown = false;  // the first one seen is old news, not something to play
    uint8_t appliedActionSeq = 0;
    uint8_t playedAction = fo3coop::kNoWeaponAction;

    // From PlayerState.
    bool pvp = false;
    bool down = false;         // down instead of dead (pstate::kDowned)
    bool appliedDown = false;  // the live actor was knocked down and is not back to a puppet yet
    bool raising = false;      // up again: the live actor is getting up
    uint64_t knockedAt = 0;    // when we last knocked it down
    uint64_t raisedAt = 0;     // when we told it to get up
    uint64_t downLogAt = 0;
    uint8_t knockTries = 0;    // knock-downs logged since it went down
    uint8_t health = 255;

    // Smoothed velocity fallback & live 3D head bone position.
    float prevPos[3] = {0, 0, 0};
    uint64_t prevPosAt = 0;
    bool hasPrevPos = false;
    float headPos[3] = {0, 0, 0};
    bool hasHeadPos = false;

    // Active NPC conversation state (when remote player is talking to an NPC).
    uint32_t talkingNpcId = 0;
    std::string talkingNpcName;
    uint32_t npcLookingRefId = 0;  // NPC we told to look at this puppet
  };

  bool sameSpace(const fo3coop::MotionFrame& f, const game::PlayerSnapshot& me) const;
  uint32_t ensureBaseForm(uint8_t slot, Puppet& p);
  bool syncEquipment(uint8_t slot, Puppet& p, void* ref);
  void updateAnimation(Puppet& p, void* ref, const fo3coop::MotionFrame& f, float yaw, bool equipChanged, uint64_t nowMs);
  void despawn(uint8_t slot, Puppet& p, const char* why);
  static void resetApplied(Puppet& p);
  void purgeLeftovers();

  std::map<uint8_t, Puppet> puppets_;
  bool purgePending_ = true;
};
