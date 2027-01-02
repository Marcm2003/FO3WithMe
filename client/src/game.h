#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "fo3coop/protocol.h"

// Fallout3.exe 1.7.0.3 — the engine entry points the plugin touches. Every address here is
// listed with its source in docs/RE-NOTES.md. Call only from the game's main thread, at a safe
// point (the frame hook, between frames). Every accessor is guarded: a bad read returns false or
// nullptr instead of taking the game down.
namespace game {

// Animation group indices from Fallout3.exe's table at 0x00F5ACA0.
namespace anim {
inline constexpr uint32_t kIdle = 0;
inline constexpr uint32_t kForward = 3;
inline constexpr uint32_t kBackward = 4;
inline constexpr uint32_t kLeft = 5;
inline constexpr uint32_t kRight = 6;
inline constexpr uint32_t kFastForward = 7;
inline constexpr uint32_t kFastBackward = 8;
inline constexpr uint32_t kFastLeft = 9;
inline constexpr uint32_t kFastRight = 10;
inline constexpr uint32_t kAim = 17;
inline constexpr uint32_t kAimIS = 20;
inline constexpr uint32_t kHolster = 23;  // the weapon slot while the weapon is put away: it hangs at the hip or back
inline constexpr uint32_t kEquip = 24;
inline constexpr uint32_t kUnequip = 25;
inline constexpr uint32_t kAttackFirst = 26;  // AttackLeft; the weapon actions run to JamK (163)
inline constexpr uint32_t kAttackLoopFirst = 74;  // AttackLoop .. AttackLoopISDown (79)
inline constexpr uint32_t kAttackLoopLast = 79;
inline constexpr uint32_t kAttackLast = 96;  // AttackRightPower; then mines (97) and throws (109)
inline constexpr uint32_t kReloadA = 142;
inline constexpr uint32_t kWeaponActionLast = 163;  // JamK
inline constexpr uint32_t kTalking = 166;
inline constexpr uint32_t kJumpStart = 168;
}  // namespace anim

struct PlayerSnapshot {
  uint32_t refId = 0;
  uint32_t cellId = 0;
  uint32_t worldspaceId = 0;  // 0 in interiors
  float pos[3] = {0, 0, 0};
  float rot[3] = {0, 0, 0};  // radians: x = pitch, z = heading
  uint16_t moveFlags = 0;
  uint8_t weaponState = 0;
};

// False while there is no player (main menu, early loading) or the read faulted.
bool readPlayer(PlayerSnapshot& out);

// Reads the local player's appearance (race, face, hair, gender, height/weight) and worn items.
bool readPlayerLook(fo3coop::PlayerLook& out);

// The game's own corner notification (as quest updates use). Safe to call at the main menu: the
// message waits for the HUD.
void notify(const char* text, float seconds = 4.0f);

// ——— References & puppets ———
// A reference is handled by its form id: pointers are re-resolved every frame, because the game
// frees references on its own (cell unloads, deletion).

// The live reference with this id, or nullptr (never existed, deleted, or not a reference).
void* findRef(uint32_t refId);

// PlaceAtMe(player, base, 1): a new reference of `baseFormId` at the player's feet, or 0.
uint32_t spawnAtPlayer(uint32_t baseFormId);

// Creates a temporary clone of a TESNPC base form (not saved in .fos), returning its form id or 0.
uint32_t cloneNpcBase(uint32_t templateFormId);

// Copies PlayerLook (body/face/hair/race/gender) and display name onto a cloned TESNPC base form.
bool applyNpcAppearance(uint32_t npcFormId, const fo3coop::PlayerLook& look, const char* displayName);

// Sets only the TESFullName on a TESNPC base form.
bool applyNpcName(uint32_t npcFormId, const char* displayName);

struct RefState {
  uint32_t baseFormId = 0;
  uint32_t cellId = 0;
  uint32_t worldspaceId = 0;
  float pos[3] = {0, 0, 0};
  float rotX = 0;
  float rotY = 0;
  float rotZ = 0;
  bool disabled = false;
  bool loaded = false;  // has its 3D: in a cell the game keeps loaded around us
};
bool readRef(void* ref, RefState& out);

// Reads the display name of a reference's base form (empty if unavailable).
std::string refName(void* ref);
// Reads the display name of any form id (weapon, armor, aid, misc, NPC, etc.).
std::string formName(uint32_t formId);

// Reads the live 3D world position of an actor's head bone ("Bip01 Head").
bool readRefHeadPos(void* ref, float outPos[3]);

// Sets or clears Actor::SetRestrained (used for Host-authoritative NPC sync on Guest).
bool setActorRestrained(void* ref, bool restrained);

// Teleports the reference to `pos`, facing `yaw` and looking `pitch` radians.
// Only axes that changed by more than a hair are written.
bool moveRef(void* ref, const float pos[3], float yaw, float pitch);

// Sets TESObjectREFR::scale (child/teen/adult scaling) and refreshes 3D.
bool setRefScale(void* ref, float scale);

// For a puppet actor: restrained (no AI), teammate (compass/map ally) and in PlayerFaction. Not a
// ghost: enemies must be able to target and hit it (the hit filter decides what a hit does).
bool freezeActor(void* ref);

// Unsets PlayerTeammate before removing a puppet so player->teammateCount stays balanced.
bool unpreparePuppet(void* ref);

// Disable + MarkForDelete: gone from view now, and from the world when its cell unloads.
bool removeRef(void* ref);

// Equipment on a puppet actor, applied at once (not through the process's equip queue). A weapon
// taken off also leaves the inventory.
bool equipActorItem(void* ref, uint32_t itemFormId);
bool unequipActorItem(void* ref, uint32_t itemFormId);
// Takes a weapon the hands still hold out of them, even one already gone from the inventory.
bool dropHeldWeapon(void* ref, uint32_t itemFormId);
// Takes an item out of the inventory, without unequipping it first.
bool removeActorItem(void* ref, uint32_t itemFormId);

// Animation & stance on a puppet actor.
bool installAnimHooks();
void setPuppetMoveOverride(void* ref, uint32_t moveFlags);
void clearPuppetMoveOverride(void* ref);
void clearAllPuppetMoveOverrides();
bool setActorSneak(void* ref, bool sneak);
bool setActorAlert(void* ref, bool weaponOut);
bool playAnimGroup(void* ref, uint32_t groupId, uint32_t flags = 2);
// The sequence now playing in the slot that `groupId` plays in (idle, movement, weapon...), or
// nullptr. When it is no longer the one we started, the engine replaced or cut our animation.
void* animSequenceFor(void* ref, uint32_t groupId);
bool actorLookAt(void* ref, void* targetRef);
bool actorStopLook(void* ref);

// References in the player's current cell whose base is `baseFormId`. Returns how many were
// found (up to `capacity` written).
size_t refsInPlayerCell(uint32_t baseFormId, uint32_t* refIds, size_t capacity);

// Reads live non-dynamic Actor references in the player's current cell: pose, health and the
// dead / in-combat flags. Living actors come first, closest first; then the dead, closest first.
size_t readCellNpcs(const float playerPos[3], fo3coop::NpcPose* out, size_t maxCount);

// ——— Doors ———
// GetOpenState: 1 open, 2 opening, 3 closed, 4 closing.
struct DoorReading {
  uint32_t refId = 0;
  uint8_t state = 0;
};
// The non-dynamic doors in the loaded cells around the player, and the activators that open like
// one (the Vault gear doors). Returns how many were written.
size_t readCellDoors(DoorReading* out, size_t maxCount);
// GetOpenState of a reference, or 0 when it has none.
uint8_t doorOpenState(void* ref);
// What the SetOpenState command does: activates it with no action ref when it is the other way
// (it plays its animation and runs its OnActivate block, as for any script), and has it load that
// way. Only for a loaded door.
bool setDoorOpen(void* ref, bool open);

// ——— Locks ———
struct LockReading {
  uint32_t refId = 0;
  bool locked = false;
};
// The locks in the loaded cells around the player: doors and containers with a lock (a load door
// without one of its own reads the door at the other end), and terminals (locked until hacked).
// Returns how many were written.
size_t readCellLocks(LockReading* out, size_t maxCount);
// 1 locked, 0 unlocked, -1 no lock on this reference.
int lockState(void* ref);
// What the Unlock command does: clears the lock (or marks the terminal hacked) and records the
// change for the save. False when the reference has no lock.
bool unlockRef(void* ref);

// ——— Leveled actors ———
struct LeveledReading {
  uint32_t refId = 0;
  uint32_t pick = 0;  // the NPC_ or CREA its leveled template gave it
};
// The leveled actors in the loaded cells around the player, with their picks. Returns how many
// were written.
size_t readCellLeveled(LeveledReading* out, size_t maxCount);
// This reference's pick, or 0 when it is not a leveled actor (or not leveled yet).
uint32_t leveledPick(void* ref);
// The pick the game's leveling gives this reference instead of its own roll (a guest's: the
// host's), whenever it levels it. A pick of 0 forgets it.
void setLeveledPick(uint32_t refId, uint32_t pick);
void clearLeveledPicks();
// The references the game leveled with a pick set above instead of its roll, since the last call.
struct ForcedPick {
  uint32_t refId = 0;
  uint32_t rolled = 0;
  uint32_t pick = 0;
};
size_t takeForcedPicks(ForcedPick* out, size_t maxCount);
// What a cell reset does to a leveled actor, for one in the world: it leaves the world, gets its
// own base back, is leveled again (with the pick set above, if any) and comes back, its 3D,
// inventory and AI built anew. Only for an enabled one. True when it was leveled again.
bool relevelActor(void* ref);
// The hook on the game's leveling of actors that gives them the picks set above.
bool installLeveledHook();

// ——— Props ———
struct PropReading {
  uint32_t refId = 0;
  uint32_t cellId = 0;
  uint32_t worldspaceId = 0;  // 0 inside
  float pos[3] = {0, 0, 0};
  float rot[3] = {0, 0, 0};   // radians
  // Where its 3D is drawn (the root node's world position): where the physics has it, even when
  // the reference's own position lags behind.
  float nodePos[3] = {0, 0, 0};
  bool hasNodePos = false;
  // A dead actor (0.2.7): nodePos is where its body is, its head bone, which the ragdoll moves
  // away from the reference.
  bool corpse = false;
};
// The non-dynamic loose objects with their 3D in the loaded cells around the player: the things
// a player picks up, the moveable statics (tires, carts, barrels), and the corpses. Returns how
// many were written.
size_t readCellProps(PropReading* out, size_t maxCount);
// One loaded object read the same way. False when it is disabled, has no 3D, or is an actor
// still alive.
bool readProp(void* ref, PropReading& out);
// Puts a loaded object (and its physics body) at `pos`, rotated `rot` radians on X, Y and Z.
bool placeRef(void* ref, const float pos[3], const float rot[3]);

// The non-dynamic dead actors in the loaded cells around the player (ids only, cheap). Returns how
// many were written.
size_t readCellDead(uint32_t* refIds, size_t maxCount);

// The weapon its high process holds (the one its animations follow), or 0. Puppets only.
uint32_t actorWeaponInHand(void* ref);
// Actor::IsWeaponOut: drawn, as the engine sees it.
bool actorWeaponOut(void* ref);
// How many models hang from its skeleton's "Weapon" node (in the right hand): 0 when a drawn
// weapon shows nothing, -1 without 3D.
int weaponModels(void* ref);
// The group plays in another variant than the engine would pick now (the high byte of the anim id
// follows the weapon and whether it is out): an idle started before a draw keeps the weapon where
// its holster is.
bool animVariantStale(void* ref, uint32_t groupId, uint16_t& playing, uint16_t& wanted);
// The weapon slot (aim, draw, holster, attacks, reloads): -1 when it plays nothing, else the
// sequence's state (0 inactive: done; 1 animating; 3 easing out), and the anim it plays (the group in
// the low byte, the weapon's variant above).
int weaponSlot(void* ref, uint16_t& animId);
// The anim the engine would play for the group now, 0xFFFF none.
uint16_t animIdFor(void* ref, uint32_t groupId);
// The skeleton's "Weapon" bone hangs from the right hand for a drawn weapon and from the back or the
// pelvis for a holstered one: the engine moves it on its own draws and holsters, to the bone the
// Equip or Unequip animation names in its "prn:" key, at its "Attach" or "Detach" key. A puppet's
// draws skip that, and the aim then holds a bat hung from the back through the body.
// The bone the draw or holster now in the weapon slot puts it on, and when (seconds in).
bool weaponSlotBoneMove(void* ref, std::string& bone, float& atSec);
// Hangs the "Weapon" bone (and the weapon on it) from `bone`.
bool moveWeaponBone(void* ref, const std::string& bone);
// The bone the "Weapon" bone hangs from now, "" without 3D.
std::string weaponBoneParent(void* ref);
// The slot (sequence type) a group plays in: 0 idle, 1 movement, 4 weapon, 5 and 6 its Up and Down.
uint32_t animSlotOf(uint32_t groupId);
// What a slot plays: -1 nothing, else its state (0 inactive, 1 animating, 2 easing in, 3 easing
// out), and its group in `group`.
int animSlotState(void* ref, uint32_t slot, uint8_t& group);
// Aiming and firing up or down: a weapon-slot group's Up and Down variants play beside it, and the
// high process weights the three by the actor's pitch. Plays the variants (how many started).
int playAimVariants(void* ref, uint32_t groupId);
// Weights the weapon slot and its variants by the actor's pitch now, as the high process does.
bool updateAimBlend(void* ref);
// Fires the gun in the actor's hands once: the projectile and muzzle flash its attack's "Hit" key
// makes, from the muzzle, `pitch` and `heading` radians (where the player's camera looks: the pose
// alone aims it only roughly). 1 fired, 0 not a gun (melee, grenades and mines are left out), -1
// not now.
int fireWeapon(void* ref, float pitch, float heading);
// How long what the weapon slot plays runs, in seconds; 0 when nothing.
float weaponSlotSeconds(void* ref);
bool isWeaponForm(uint32_t formId);

// Weapon diagnostics for a puppet: the high process's weapon entry and weapon-out byte.
std::string weaponDiag(void* ref);

// ——— Combat ———
// Every hit in the game goes through Actor::DamageHealthAndFatigue (0x006FD240, vtable slot +0x338
// of Character, PlayerCharacter and Creature). The filter sees each hit first and returns false to
// drop it. It may run on a game worker thread: it gets raw pointers and may only compare them,
// read form ids (refIdOf) and take its own locks.
using HitFilter = bool (*)(void* victim, void* attacker, float health, float fatigue);
bool installCombatHooks(HitFilter filter);

// The form id of a reference pointer, or 0. Safe in the hit filter.
uint32_t refIdOf(void* ref);
// The local PlayerCharacter, or nullptr. Safe in the hit filter.
void* playerRef();

// Deals a hit as if `attacker` (may be nullptr) dealt it, past the filter: the victim's own
// difficulty and death rules apply.
bool applyHit(void* victimRef, float health, float fatigue, void* attackerRef);

// Health as a fraction of its maximum (0..1), or a negative value when it cannot be read.
float actorHealthPct(void* ref);
float playerHealthPct();
// Heals or hurts toward `pct` of maximum health, never below 1 point (killActor kills).
bool setActorHealthPct(void* ref, float pct);
bool isActorDead(void* ref);
// Kills through the damage path, so `killerRef` (may be nullptr) gets the credit (XP, karma).
bool killActor(void* ref, void* killerRef);
// Health in points (false when dead or not an actor).
bool actorHealthPoints(void* ref, float& cur, float& max);
// Every limb condition (fo3coop::kLimbCount, head first) as a fraction of its max; 1 for a limb
// the creature does not have.
bool readLimbs(void* ref, float pct[fo3coop::kLimbCount]);
// Moves a limb's condition to `pct` of its max (crippling it at 0, healing it above).
bool setLimbPct(void* ref, uint32_t limb, float pct);
// Damages a limb by `fraction` of its max, as `attackerRef`'s doing.
bool damageLimb(void* ref, uint32_t limb, float fraction, void* attackerRef);
// Full health and every limb whole again (a puppet after an effect reached it).
bool restoreActor(void* ref);
// True for the player's companions (SetPlayerTeammate).
bool isPlayerTeammate(void* ref);

// The actors the game runs AI for near the player that the last scan found in no cell's list
// (a diagnostic: the scans reach them through the process lists).
size_t actorsOutsideCells(uint32_t* out, size_t cap);

// ——— Downed players (0.2.3) ———
inline constexpr uint32_t kLifeAlive = 0;
inline constexpr uint32_t kLifeUnconscious = 3;    // SetUnconscious
inline constexpr uint32_t kLifeRestrained = 5;     // SetRestrained (puppets)
inline constexpr uint32_t kLifeEssentialDown = 6;  // an essential actor a blow would have killed
inline constexpr uint32_t kNoLifeState = 0xFFFFFFFFu;
uint32_t lifeState(void* ref);
// While the guard is on, a killing blow to the player (anything that leaves them below 1 health:
// a hit, a fall, an explosion) holds them at 1 health and marks them down instead of killing them.
// The game never knows: they stay alive (life state 0), and every later blow is held the same way
// until releasePlayerDown. Needs installDownedHook.
void setDownGuard(bool on);
bool playerHeldDown();
uint32_t blowsHeld();  // since the player went down
void releasePlayerDown();
bool installDownedHook();
// Moving, looking around, fighting (VATS too), the Pip-Boy and activating off for a player who is
// down, the way DisablePlayerControls turns them off; `on` false gives back the ones this turned off. They do not
// count as a cutscene (isInCutscene), and the game saves them: take them back before a save.
bool holdPlayerControls(bool on);
// A save was loaded or a new game started: the controls are the save's now, none of them ours.
void forgetHeldControls();
// PlayerCharacter+0x5DC: the controls off, by anyone (a diagnostic).
uint8_t playerControlsOff();
// A teammate's puppet while they are down: on the ground as an essential NPC knocked out
// (life state 6), its down timer kept full. `knock`: knock it down if it is not yet (only a puppet,
// whose base is its own clone); otherwise only the timer. Returns the life state after.
uint32_t holdPuppetDown(void* ref, bool knock);
// Gets a puppet that is down up: its down timer run out, so the game gets it up from the ground.
// `now`: up at once (life state 0) without waiting for the game, for one it does not get up.
bool raisePuppet(void* ref, bool now);
// The actor's knocked state (HighProcess+0x13C): 0 normal, 3 knocked out, 5/6 getting up; -1 none.
int knockState(void* ref);
// A puppet that is up again: its base no longer essential (freezeActor restrains it again).
bool unessentialPuppet(void* ref);
// "Revive" on the HUD's prompt for the puppets of `setRevivable`, and the player activating one
// noted for takeReviveRequest instead of what the game does with an NPC who is down.
bool installReviveHooks();
void setRevivable(const std::vector<uint32_t>& refIds);  // every frame: the puppets that are down
uint32_t takeReviveRequest();                             // the puppet the player activated, or 0

// ——— Weapon actions ———
// Whether a remote copy should play a weapon action it was told about: firing, reloading, a jam,
// a throw; aiming only to end an automatic weapon's firing loop it is still playing.
inline bool shouldReplayWeaponAction(uint8_t group, uint8_t lastPlayed) {
  if (group == fo3coop::kNoWeaponAction) return false;
  if (group >= anim::kAttackFirst && group <= 163) return true;
  return (group == anim::kAim || group == anim::kAimIS) && lastPlayed >= anim::kAttackLoopFirst && lastPlayed <= anim::kAttackLoopLast;
}

// Hooks the game's AnimData::ApplySequence to note, for every actor, the weapon animation it
// last started (fire, reload, jam, throw, aim): the group and a counter that bumps each time.
bool installWeaponActionHooks();
struct WeaponAction {
  uint8_t group = fo3coop::kNoWeaponAction;
  uint8_t seq = 0;
};
WeaponAction lastWeaponAction(uint32_t refId);
void forgetWeaponActions();

// ——— Camera & Renderer (overlay) ———

// Projects a world-space point into normalized screen space [0..1] (x: left->right, y: bottom->top).
// Returns false if behind the camera, outside the view frustum, or camera unavailable.
bool worldToScreen(const float worldPos[3], float& normX, float& normY);

// Returns the live IDirect3DDevice9* (opaque void* here so headers stay free of d3d9.h).
void* getD3D9Device();

// Runs one line as the in-game console does (DevKit). Main thread. False if it faulted.
bool runConsoleLine(const char* line);

// Whether this actor would attack the player: what the script function GetShouldAttack answers.
bool wouldAttackPlayer(uint32_t refId);

// Reads Fallout 3's live HUD and Pip-Boy colors (uHUDColor / uPipboyColor:Interface) as R, G, B.
void readHudColorRgb(uint8_t& r, uint8_t& g, uint8_t& b);
void readPipboyColorRgb(uint8_t& r, uint8_t& g, uint8_t& b);

// Reads Fallout 3's live DirectInput menu cursor position as normalized [0..1] screen coords.
bool readMenuCursor(float& xFrac, float& yFrac);

// Reads the vanilla bottom-left HUD compass bar as normalized [0..1] screen coordinates
// (top-down Y). Returns false when the HUD is hidden (menus, Pip-Boy, dialogue).
bool readHudCompassRect(float& xFrac, float& yFrac, float& wFrac, float& hFrac);

// True while any Pip-Boy tab (Stats, Inventory, Data/Map) is open.
bool isPipBoyOpen();

struct UiDiagState {
  uint8_t disabledControls = 0;  // PlayerCharacter+0x5DC
  uint32_t pipboyState = 0;      // InterfaceManager+0x4BC (0=closed, 3=open, 4=closing)
  uint8_t pipboyIsOpen = 0;      // PipBoyManager+0x28
  uint32_t menuMode = 0;         // InterfaceManager+0x0C
  bool pipboyMenuVis = false;
  bool anyMenuOpen = false;
};
UiDiagState readUiDiag();
// True while StartMenu is open as the Main Menu (flags bit 0 == 0; false on the in-game pause menu).
bool isAtMainMenu();
// True while Fallout 3's LoadingMenu (0x03EF) is visible.
bool isLoadingMenuOpen();
// True while Fallout 3 has disabled player movement (cutscenes, Metro ride, VR pod, abductions);
// not for a player who is down (holdPlayerControls).
bool isInCutscene();
// True while a modal menu (Pip-Boy, Dialog, Barter, Pause, Message, Loading, etc.) is open.
bool isAnyMenuOpen();
// True while Fallout 3's official BarterMenu (vendor dialog) is open.
bool isBarterMenuOpen();

// Opens Fallout 3's official BarterMenu (vendor dialog) against an actor reference.
bool openBarterMenu(void* vendorRef);

// Shows Fallout 3's official native MessageMenu with up to 5 buttons; `callback` runs on click.
bool showMessageBox(const char* body, const char* title, void(__cdecl* callback)(), const char* b0, const char* b1 = nullptr,
                    const char* b2 = nullptr, const char* b3 = nullptr, const char* b4 = nullptr);
// Reads the clicked button index (0..N, or -1) inside the MessageBox callback.
int8_t getMessageBoxResult();

// Inventory & healing helpers for player-to-player Barter trade and Stimpak healing.
bool readPlayerInventory(std::vector<fo3coop::TradeItem>& outItems, int32_t& outCaps, bool includeEquipped);
uint32_t getPlayerItemCount(uint32_t formId);
bool addActorItem(void* ref, uint32_t formId, uint32_t count);
bool removeActorItem(void* ref, uint32_t formId, uint32_t count);
bool addPlayerItem(uint32_t formId, uint32_t count);
bool removePlayerItem(uint32_t formId, uint32_t count);
bool clearNonEquippedItems(void* ref);
bool restorePlayerHealth(float amount);

// Reads StartMenu's Settings -> Display options_container rect in normalized [0..1] screen coords.
// Returns false unless the player is currently on Settings -> Display.
bool readDisplayMenuRect(float& xFrac, float& yFrac, float& wFrac, float& hFrac);

// Teleports the local player to the target worldspace/cell/position/yaw (works same-cell,
// cross-cell interior, and cross-worldspace) and closes menus cleanly.
bool teleportPlayerTo(uint32_t worldspaceId, uint32_t cellId, const float pos[3], float yaw);

// Fast travel the way the vanilla map does it: lowers the Pip-Boy through
// InterfaceManager::ClosePipboy and queues the teleport from its on-closed callback.
// Returns 1 once armed (the teleport follows, possibly within this call when the Pip-Boy is
// already down), 0 while the Pip-Boy is mid-animation (call again next frame), -1 on error.
int beginFastTravel(uint32_t worldspaceId, uint32_t cellId, const float pos[3], float yaw);
// Moves the armed destination (the teammate may walk while the arm lowers).
void updateFastTravelTarget(uint32_t worldspaceId, uint32_t cellId, const float pos[3], float yaw);
// 1 = teleport queued, -1 = refused, 0 = not yet. Reading it clears it.
int takeFastTravelResult();
// Disarms a pending travel; a late Pip-Boy callback then does nothing.
void cancelFastTravel();

// ——— Quests ———

uint16_t getQuestStage(uint32_t questId);
bool setQuestRunning(uint32_t questId, bool running);
bool setQuestStage(uint32_t questId, uint16_t stage);
bool setQuestCompleted(uint32_t questId, bool completed);
bool setQuestObjective(uint32_t questId, uint32_t index, fo3coop::QuestObjectiveOp op, bool value);

// ——— Dialogue ———

// Ref ID of the NPC currently in DialogMenu with the local player, or 0 if not in dialogue.
uint32_t activeDialogNpc();

// Forces DialogMenu closed (used when server reports Busy).
bool closeDialogMenu();

// ——— Clock, sky and VATS (0.2.7) ———

struct Clock {
  float hour = 0;        // GameHour, 0..24
  float daysPassed = 0;  // GameDaysPassed
  float timeScale = 30;  // game seconds per real second
};
bool readClock(Clock& out);
// The game's own clock update, as if that many game hours had gone by (days roll over).
bool advanceClock(float hours);
// Back that many hours (less than a day).
bool rewindClock(float hours);
bool setTimeScale(float scale);

// The sky's current weather (TESWeather id), or 0.
uint32_t currentWeather();
// That weather at once, held as the override (what `ForceWeather id 1` does).
bool forceWeather(uint32_t weatherId);
// That weather as the override, which the sky changes to over time (what `SetWeather id 1` does).
bool overrideWeather(uint32_t weatherId);
// Clears the override if it is still that weather (what ReleaseWeatherOverride does).
bool releaseWeather(uint32_t weatherId);

// A hook on the player entering VATS: while blocked, the game refuses it with its own "cannot"
// sound, and takeVatsRefused says it happened.
bool installVatsHook();
void setVatsBlocked(bool on);
bool takeVatsRefused();

}  // namespace game
