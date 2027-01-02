#include "game.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <unordered_map>

#include "patch.h"

namespace game {
namespace {

// docs/RE-NOTES.md, "In use" & M1/M5 tables.
constexpr uintptr_t kThePlayer = 0x0107A104;             // PlayerCharacter**
constexpr uintptr_t kDataHandler = 0x0106CDCC;           // DataHandler**
constexpr uintptr_t kNiRenderer = 0x0108F048;            // NiDX9Renderer**
constexpr uintptr_t kWorldSceneGraph = 0x0107A224;       // SceneGraph**
constexpr uintptr_t kVatsCameraMode = 0x0108D0A0;        // uint32_t (4 = VATS camera active)
constexpr uintptr_t kInterfaceManager = 0x01075B24;      // InterfaceManager**
constexpr uintptr_t kHudMainMenu = 0x010762B4;           // HUDMainMenu**
constexpr uintptr_t kHudColorData = 0x01075B78;          // Setting uHUDColor:Interface .data.u (RGBA)
constexpr uintptr_t kPipboyColorData = 0x01075B88;       // Setting uPipboyColor:Interface .data.u (RGBA)
constexpr uintptr_t kScreenWidth = 0x00F4CC4C;           // int viewport width (InterfaceManager)
constexpr uintptr_t kScreenHeight = 0x00F4CC50;          // int viewport height (InterfaceManager)
constexpr uintptr_t kBip01HeadStr = 0x0106E7CC;          // NiFixedString* "Bip01 Head"
constexpr uintptr_t kFindNodeByName = 0x00470700;        // cdecl NiAVObject* (NiNode*, NiFixedString*)
constexpr uintptr_t kWeaponNodeStr = 0x0106E80C;         // NiFixedString* "Weapon": the skeleton node (in Bip01 R Hand) a drawn weapon's model hangs from
constexpr uintptr_t kStartMenu = 0x010770AC;             // StartMenu**
constexpr uintptr_t kMenuVisArray = 0x011797C4;          // bool[0x3C], indexed by menuType - 0x3E9 (0x011793DB + 0x3E9)
constexpr uintptr_t kGameHeap = 0x01090A78;              // GameHeap singleton
constexpr uintptr_t kBarterMenu = 0x01075E6C;            // BarterMenu**
constexpr uintptr_t kDialogMenu = 0x01076138;            // DialogMenu**
constexpr uintptr_t kQueueUIMessage = 0x0061B850;        // bool (msg, emotion, dds, sound, seconds)
constexpr uintptr_t kShowMessageBox = 0x00619700;        // cdecl bool (body, 0, title, cb, 0, 0x17, btns..., nullptr)
constexpr uintptr_t kGetMsgBoxResult = 0x00619750;       // cdecl int8_t ()
constexpr uintptr_t kOpenBarterMenu = 0x00619B10;        // cdecl void (Actor*, int barterDiscount)
constexpr uintptr_t kGetFormFullName = 0x004526E0;       // cdecl const char* (TESForm*)
constexpr uintptr_t kLookupFormByID = 0x00455190;        // TESForm* (UInt32)
constexpr uintptr_t kFormHeapAllocate = 0x00401000;      // void* (size_t)
constexpr uintptr_t kCreateFormInstance = 0x0043CDA0;    // TESForm* (uint8_t typeID)
constexpr uintptr_t kDataHandlerAddForm = 0x00444630;    // thiscall uint32_t (DataHandler*, TESForm*)
constexpr uintptr_t kStringSet = 0x004019C0;             // thiscall void (BSStringT*, const char*, int)
constexpr uintptr_t kFaceGenResize = 0x0055A0A0;         // thiscall void (FaceGenVec*, size_t, float)
constexpr uintptr_t kGetExtraContChanges = 0x0040AB00;   // thiscall ExtraContainerChanges* (ExtraDataList*)
constexpr uintptr_t kPlaceAtMe = 0x00539280;             // TESObjectREFR* (target, form, count, distance, direction, health)
constexpr uintptr_t kSetPosAxis = 0x00522910;            // void (ref, char axis, float value)
constexpr uintptr_t kSetAngleAxis = 0x00522B50;          // void (ref, char axis, float degrees)
constexpr uintptr_t kRefSetScale = 0x004EBB30;           // thiscall void (TESObjectREFR*, float)
constexpr uintptr_t kTileGetFloat = 0x00BECF40;          // thiscall float (Tile*, uint32_t traitId)
constexpr uintptr_t kGetTileMenu = 0x00BEAF00;           // cdecl TileMenu* (uint32_t menuType)
constexpr uintptr_t kFindTileChild = 0x00BEB8C0;         // cdecl Tile* (Tile* parent, const char* name)
constexpr uintptr_t kGameHeapAlloc = 0x0086B930;         // thiscall void* (GameHeap*, size_t)
constexpr uintptr_t kTeleportReqCtor = 0x00432E50;       // thiscall void* (TeleportRequest*)
constexpr uintptr_t kPlayerQueueTeleport = 0x007882F0;   // thiscall void (PlayerCharacter*, TeleportRequest*)
constexpr uintptr_t kIfaceClosePipboy = 0x0061E080;      // thiscall void (InterfaceManager*, void(__cdecl* onClosed)())
constexpr uintptr_t kRTDynamicCast = 0x00C0050A;         // void* (in, vfDelta, srcType, dstType, isRef)
constexpr uintptr_t kActorSetRestrained = 0x007010B0;    // thiscall void (Actor*, bool)
constexpr uintptr_t kActorStopMoving = 0x006F4D30;       // thiscall void (Actor*)
constexpr uintptr_t kActorSetGhost = 0x006F7BD0;         // thiscall void (Actor*, bool)
constexpr uintptr_t kActorSetTeammate = 0x006F9C20;      // thiscall void (Actor*, bool)
constexpr uintptr_t kActorAddToFaction = 0x006F8FB0;     // thiscall void (Actor*, TESFaction*, int8_t rank)
constexpr uintptr_t kActorGetMoveFlags = 0x006F58B0;     // thiscall uint32_t (Actor*)
constexpr uintptr_t kActorMoverGetFlagsSlot = 0x00E1E784;  // ActorMover vtbl[+0x20]
constexpr uintptr_t kActorMoverGetFlagsFn = 0x007DDAD0;
constexpr uintptr_t kActorIsWeaponOut = 0x006F6C70;      // thiscall bool (Actor*)
constexpr uintptr_t kActorSetAlert = 0x006F6F90;         // thiscall void (Actor*, bool)
constexpr uintptr_t kActorRestoreAV = 0x006F6120;        // thiscall void (Actor*, uint32_t avIndex, float amount)
// Downed players (0.2.3; RE-NOTES "Downed players").
constexpr uintptr_t kActorKill = 0x0071AC50;             // thiscall void (Actor*, Actor* killer, float damage)
constexpr uintptr_t kActorSetLifeState = 0x006FD990;     // thiscall void (Actor*, uint32_t state)
constexpr uintptr_t kActorHealthFloor = 0x006F6A80;      // thiscall void (Actor*): health back to 1 below 0, limbs +1000
constexpr uintptr_t kProcSetDownTimeFn = 0x0073AEB0;     // HighProcess vtbl+0xE8: thiscall void (proc, float seconds)
constexpr uintptr_t kProcKnockStateFn = 0x0073B1B0;      // HighProcess vtbl+0x408: thiscall int (proc), HighProcess+0x13C
// TESNPC::Activate (vtbl+0x124), what TESObjectREFR::Activate calls for an NPC's reference.
constexpr uintptr_t kNpcActivateSlot = 0x00DE4DE4 + 0x124;
constexpr uintptr_t kNpcActivate = 0x00556810;           // thiscall bool (TESNPC*, TESObjectREFR* target, TESObjectREFR* activator, u32, u32, u32)
// The HUD's activation prompt (0x0064A130) asks the crosshair reference's activation type here,
// then names it with the sTargetType* setting of that type.
constexpr uintptr_t kHudActivationTypeCall = 0x0064AEE8;
constexpr uintptr_t kRefActivationType = 0x004EF470;     // thiscall int (TESObjectREFR*)
constexpr uintptr_t kTargetTypeSettings = 0x010733C0;    // Setting*[16] by activation type; Setting: +0x04 the text
constexpr uintptr_t kHudCrosshairRef = 0x188;            // HUDMainMenu: TESObjectREFR* under the crosshair
// PlayerCharacter's OnHealthDamage (vtbl+0x4A8): Actor's (0x0071C320, a kill below 1 health), then IsDead.
constexpr uintptr_t kPlayerHealthDamageSlot = 0x00E18114 + 0x4A8;
constexpr uintptr_t kPlayerHealthDamage = 0x0076CC80;    // thiscall void (Actor*, Actor* attacker, float damage)
// What DisablePlayerControls (disable 1) and EnablePlayerControls (0) call: +0x5DC, then the HUD,
// the weapon put away (fighting) and sneaking ended to match (0x00780C20).
constexpr uintptr_t kPlayerSetControls = 0x00784160;     // thiscall void (PlayerCharacter*, bool disable, uint8_t mask)
constexpr uintptr_t kActorEquipItem = 0x007198E0;        // thiscall void (Actor*, TESForm*, u32, ExtraDataList*, u32, bool, u32)
constexpr uintptr_t kActorUnequipItem = 0x007133E0;      // thiscall void (Actor*, TESForm*, u32, ExtraDataList*, u32, bool, u32)
constexpr uintptr_t kActorEquipItemNow = 0x00713470;     // the two above, minus the high process's equip queue (0x0075DAC0)
constexpr uintptr_t kActorUnequipItemNow = 0x0070DA60;
constexpr uintptr_t kActorGetAnimGroup = 0x006FCB20;     // thiscall uint16_t (Actor*, u32 group, u32, u32, u32)
constexpr uintptr_t kAnimDataPlayAnim = 0x00461690;      // thiscall void (AnimData*, u32 animId, u32 flags, i32, i32)
constexpr uintptr_t kActorGetAnimAction = 0x006F7370;    // thiscall int32_t (Actor*)
constexpr uintptr_t kActorSetAnimAction = 0x006FF040;    // thiscall void (Actor*, int32_t action, void* anim)
constexpr uintptr_t kExtraSetLookTarget = 0x00410250;    // thiscall void (ExtraDataList*, TESObjectREFR*)
constexpr uintptr_t kActorClearLook = 0x006F8E10;        // thiscall void (Actor*)
constexpr uintptr_t kDisableRef = 0x00518F70;            // void (ref, bool fadeOut)
constexpr uintptr_t kCmdMarkForDelete = 0x00539E80;      // Cmd_MarkForDelete_Execute: uses only thisObj
// Doors: what GetOpenState / SetOpenState do (RE-NOTES "Doors").
constexpr uintptr_t kGetOpenState = 0x0044DF30;          // cdecl uint32_t (ref): 0 none, 1 open, 2 opening, 3 closed, 4 closing
constexpr uintptr_t kRefActivate = 0x004EE000;           // thiscall bool (ref, actionRef, u32, u32, u32)
constexpr uintptr_t kRefSetStartAnim = 0x004E8E80;       // thiscall void (ref, const char* sequence): the pose it loads in
constexpr uintptr_t kExtraClearAnimNote = 0x0040DF20;    // thiscall void (ExtraDataList*): drops extra 0x42
constexpr uintptr_t kStrOpen = 0x00DB379C;               // "Open"
constexpr uintptr_t kStrClose = 0x00DBB710;              // "Close"
// Locks: what GetLocked / UnLock do (RE-NOTES "Locks").
constexpr uintptr_t kRefGetLockData = 0x004E75F0;        // thiscall LockData* (ref): extra 0x2A, else the teleport door's (extra 0x2B)
constexpr uintptr_t kLockSetLocked = 0x0041CD30;         // thiscall void (LockData*, bool): false also clears the forced-lock count
constexpr uintptr_t kRefLockChanged = 0x004E8E10;        // thiscall void (ref): MarkAsModified(0x1000) on whichever ref holds the lock
constexpr uintptr_t kTermIsUnlocked = 0x004A85A0;        // thiscall bool (BGSTerminal*, ref)
constexpr uintptr_t kTermUnlock = 0x004A85E0;            // thiscall void (BGSTerminal*, ref)
constexpr uintptr_t kTermResetTries = 0x004A8460;        // cdecl void (ref, bool)
constexpr uintptr_t kLockFlags = 0x08;                   // LockData: bit 0 locked, bit 2 leveled
constexpr uintptr_t kVtRefUpdateChanged = 0xC8;          // TESObjectREFR vtbl (0x004E6730), (1) after UnLock and SetScale
// Leveled actors: what the game's leveling and a cell reset do (RE-NOTES "Leveled actors").
constexpr uintptr_t kExtraGetByType = 0x0040A4C0;        // thiscall BSExtraData* (ExtraDataList*, uint8_t type)
constexpr uintptr_t kRefSetLeveledCreature = 0x004E7A30; // thiscall void (ref, TESForm* base, TESForm* pick): (null, null) removes it
constexpr uintptr_t kRefSetBaseForm = 0x004E8670;        // thiscall void (ref, TESForm*)
constexpr uintptr_t kLevelActor = 0x0044FD40;            // thiscall void (TESActorBaseData* of the base, ref)
constexpr uintptr_t kLevelActorRollCall = 0x0044FDDE;    // in kLevelActor: the call that rolls the template's list
constexpr uintptr_t kLeveledListRoll = 0x00456E80;       // thiscall void (TESLeveledList*, ref, list* out)
constexpr uintptr_t kRefEnableNow = 0x004F91E0;          // thiscall void (ref): what the enable queue runs
constexpr uintptr_t kRefDisableNow = 0x004F9500;         // thiscall void (ref): what the disable queue runs
constexpr uintptr_t kEnableQueueLock = 0x01071C00;       // CRITICAL_SECTION the queues' drain (0x005190A0) holds
constexpr uintptr_t kVtRefSet3D = 0x1CC;                 // TESObjectREFR vtbl (0x004FC020): thiscall void (ref, NiNode*, bool)
constexpr uintptr_t kActorBaseData = 0x30;               // TESActorBase: its TESActorBaseData
constexpr uintptr_t kActorBaseTemplate = 0x24;           // TESActorBaseData: TESForm* template
constexpr uintptr_t kExtraLeveledBase = 0x0C;            // ExtraLeveledCreature: the actor's own base
constexpr uintptr_t kExtraLeveledPick = 0x10;            // ExtraLeveledCreature: what its template's list gave it
constexpr uintptr_t kRollFirstEntry = 0x04;              // the roll's list: its first node, inline: entry*, next*
constexpr uintptr_t kRollEntryForm = 0x04;               // an entry: +0x04 its form
constexpr uintptr_t kQuestSetRunning = 0x0055C690;       // thiscall void (TESQuest*, bool)
constexpr uintptr_t kQuestSetStage = 0x0055C9C0;         // thiscall bool (TESQuest*, uint16_t)
constexpr uintptr_t kQuestSetCompleted = 0x0055C6B0;     // thiscall void (TESQuest*, bool)
constexpr uintptr_t kQuestGetObjective = 0x0055C7D0;     // thiscall BGSQuestObjective* (TESQuest*, uint32_t)
constexpr uintptr_t kObjectiveSetStatus = 0x00547860;    // thiscall void (BGSQuestObjective*, uint32_t)
constexpr uintptr_t kDialogMenuClose = 0x0063D0A0;       // cdecl void ()
constexpr uintptr_t kActorDamageHF = 0x006FD240;         // thiscall bool (Actor*, float health, float fatigue, Actor* attacker)
constexpr uintptr_t kActorHealthPct = 0x006F65E0;        // thiscall float (Actor*): current / max health
// Actor::DamageHealthAndFatigue sits at +0x338 of every concrete actor vtable.
constexpr uintptr_t kDamageHFSlots[3] = {0x00E1447C + 0x338,   // Character
                                         0x00E18114 + 0x338,   // PlayerCharacter
                                         0x00E14A7C + 0x338};  // Creature
constexpr uintptr_t kAnimGroupTable = 0x00F5ACA0;        // {name, u8 at +0x04, sequenceType at +0x08, ...}, stride 0x24
constexpr uint32_t kAnimGroupCount = 183;   // Idle .. JumpLandRight
constexpr uintptr_t kAnimDataSequences = 0xE0;           // AnimData: BSAnimGroupSequence* by sequence type (0 idle, 1 movement, 4 weapon)
constexpr uintptr_t kAnimDataAnimIds = 0x4C;             // AnimData: u16 anim id playing, by sequence type (low byte group, high byte weapon variant)
constexpr uintptr_t kSequenceState = 0x44;               // NiControllerSequence: 0 inactive, 1 animating, 2 ease in, 3 ease out, 4..6 transitions
// Moving the weapon bone, as HighProcess::0x0075A290 does on a draw or holster: the skeleton's
// "Weapon" bone goes under the bone the Equip or Holster animation names in its "prn:" text key
// (the right hand, the back, the pelvis). The aim's own "prn:" is never read.
constexpr uintptr_t kSequenceTextKeys = 0x20;            // NiControllerSequence: NiTextKeyExtraData* (+0x0C count, +0x10 {float time, const char* text}[])
constexpr uintptr_t kSequenceAnimGroup = 0x74;           // BSAnimGroupSequence: TESAnimGroup*
constexpr uintptr_t kAnimGroupParentBone = 0x30;         // TESAnimGroup: const char*, the bone after "prn:" (parsed at 0x0054C7EF)
constexpr uintptr_t kFindNodeByCStr = 0x00AAB350;        // cdecl NiAVObject* (NiNode* root, const char* name, bool)
constexpr uintptr_t kNiAVParent = 0x18;                  // NiAVObject: NiNode* parent
constexpr uintptr_t kVtNiNodeAttachChild = 0xDC;         // NiNode vtbl: thiscall void (NiNode*, NiAVObject* child, bool firstFree); takes the child from its old parent
constexpr uintptr_t kActorWeaponBoneMoved = 0x007092C0;  // thiscall void (Actor*): what the engine runs after moving the bone
// Firing: what the FireWeapon command (0x0052F2B0) and an actor's attack "Hit" key (0x0071F05F, for
// animation types 3..12) run. Projectile, muzzle flash; for an actor, aimed down its projectile node.
constexpr uintptr_t kWeaponFire = 0x004BE1A0;            // thiscall void (TESObjectWEAP*, TESObjectREFR* shooter)
constexpr uintptr_t kVtActorProjectileNode = 0x20C;      // TESObjectREFR vtbl: thiscall NiNode* (ref), where its gun fires from (Fire 0x004BE309)
constexpr uintptr_t kInTaskThread = 0x00724400;          // bool (): FireWeapon queues the shot instead when true
constexpr uintptr_t kWeaponAnimType = 0xF4;              // TESObjectWEAP: u8 animation type (0 h2h, 1/2 melee, 3..9 guns, 10..12 thrown and mines)
// Aiming up and down: HighProcess keeps the weapon slot's and the two after it's sequences (the
// group's Up and Down variants, sequence types 5 and 6) and weights them by the actor's pitch
// (rotX: up below 0) in vtbl+0x424 (0x007553C0), from its update (0x0075B7D1).
constexpr uintptr_t kHighProcAimSeqs = 0x1C4;            // BSAnimGroupSequence*[3]: weapon slot, up, down
constexpr uintptr_t kVtHighProcAimBlend = 0x424;
constexpr uintptr_t kHighProcAimBlend = 0x007553C0;      // thiscall void (HighProcess*, Actor*)
constexpr uintptr_t kVtIsDead = 0x22C;   // Actor vtbl: thiscall bool (Actor*, bool dyingOnly)
constexpr uintptr_t kVtModAV = 0x3A8;    // Actor vtbl: thiscall void (Actor*, uint32_t av, float delta, Actor* attacker)
constexpr uintptr_t kActorTeammate = 0x181;  // uint8_t: SetPlayerTeammate (RE: GetPlayerTeammate eval 0x005135E0)
constexpr uintptr_t kActorLifeState = 0xFC;  // uint32_t: 0 alive, 1 dying, 2 dead, 3 unconscious, 5 restrained, 6 essential down
constexpr uintptr_t kRefLoadedData = 0x5C;   // TESObjectREFR: loaded-state data, +0x14 its 3D root (RE: ResurrectActor 0x00531AA0)
constexpr uint32_t kAvLimbFirst = 0x19;      // PerceptionCondition .. BrainCondition (0x1F)
// AnimData::ApplySequence: every animation an actor starts goes through these four calls.
constexpr uintptr_t kAnimApplySeq = 0x0045F400;  // thiscall void* (AnimData*, BSAnimGroupSequence*, u16 animId, i32)
constexpr uintptr_t kAnimApplySeqCalls[4] = {0x0045FC92, 0x0045FD16, 0x00460B69, 0x00460B89};
constexpr uintptr_t kAnimDataActor = 0x04;       // AnimData: Actor*
constexpr uint32_t kSeqTypeWeapon = 4;
// TES: the exterior cells around the player (uGridsToLoad x uGridsToLoad).
constexpr uintptr_t kTES = 0x0107A0D8;           // TES**
constexpr uintptr_t kTesGridCells = 0x08;        // GridCellArray*
constexpr uintptr_t kGridSize = 0x0C;            // uint32_t
constexpr uintptr_t kGridCellsArray = 0x10;      // TESObjectCELL*[size * size] (RE: GridCellArray::GetCell 0x0047B220)

// RTTI type descriptors.
constexpr uintptr_t kTD_TESForm = 0x00F46078;
constexpr uintptr_t kTD_TESObjectREFR = 0x00F47AA8;
constexpr uintptr_t kTD_Actor = 0x00F47AC4;

// Form IDs from Fallout3.esm.
constexpr uint32_t kPlayerFactionId = 0x0001B2A4;
constexpr uint32_t kCapsFormId = 0x0000000F;

// Form type IDs (FOSE GameForms.h).
constexpr uint8_t kFormType_Activator = 0x15;
constexpr uint8_t kFormType_Terminal = 0x17;
constexpr uint8_t kFormType_Container = 0x1B;
constexpr uint8_t kFormType_Armor = 0x18;
constexpr uint8_t kFormType_Book = 0x19;
constexpr uint8_t kFormType_Clothing = 0x1A;
constexpr uint8_t kFormType_Door = 0x1C;
constexpr uint8_t kFormType_Ingredient = 0x1D;  // 0x1E is LIGH (the engine's type table at 0x00F4A74C)
constexpr uint8_t kFormType_Misc = 0x1F;
constexpr uint8_t kFormType_MoveableStatic = 0x22;
constexpr uint8_t kFormType_Key = 0x2E;
constexpr uint8_t kFormType_Note = 0x31;
constexpr uint8_t kFormType_Weapon = 0x28;
constexpr uint8_t kFormType_Ammo = 0x29;
constexpr uint8_t kFormType_NPC = 0x2A;
constexpr uint8_t kFormType_Creature = 0x2B;
constexpr uint8_t kFormType_LeveledCreature = 0x2C;
constexpr uint8_t kFormType_LeveledNpc = 0x2D;
constexpr uint8_t kFormType_Alchemy = 0x2F;
constexpr uint8_t kFormType_Quest = 0x47;

// ExtraData types (FOSE GameExtraData.h).
constexpr uint8_t kExtraWorn = 0x16;
constexpr uint8_t kExtraWornLeft = 0x17;
constexpr uint8_t kExtraLeveledCreature = 0x2E;

// Layouts (RE-NOTES & FOSE).
constexpr uintptr_t kFormTypeID = 0x04;
constexpr uintptr_t kFormFlags = 0x08;
constexpr uintptr_t kFormRefId = 0x0C;
constexpr uintptr_t kRefBaseForm = 0x1C;
constexpr uintptr_t kRefRot = 0x20;
constexpr uintptr_t kRefPos = 0x2C;
constexpr uintptr_t kRefScale = 0x38;
constexpr uintptr_t kRefParentCell = 0x3C;
constexpr uintptr_t kRefExtraList = 0x40;
constexpr uintptr_t kActorProcess = 0x60;
constexpr uintptr_t kActorAvOwner = 0x9C;      // ActorValueOwner subobject: vtbl[0] int max(av), vtbl[3] float current(av)
constexpr uintptr_t kActorInCombat = 0xF8;     // uint8_t, what IsInCombat reads
constexpr uintptr_t kActorForceSneak = 0x119;
constexpr uintptr_t kProcWeaponEntry = 0x114;  // MiddleHighProcess: weapon's inventory entry (form at +0x08)
constexpr uintptr_t kProcWeaponOut = 0x135;    // MiddleHighProcess: set by SetWeaponOut (0x007526F0)
constexpr uintptr_t kActorMover = 0x184;
constexpr uintptr_t kActorMoverFlags = 0x3C;
constexpr uintptr_t kPlayerWorldFov = 0x5D0;            // float world FOV in degrees (fDefaultWorldFOV / zoom)
constexpr uintptr_t kPlayerDisabledControls = 0x5DC;    // uint8_t bitmask: 0x01=Move, 0x02=Look, 0x04=Pipboy, 0x08=Fight, 0x10=POV, 0x20=Rollover, 0x40=Sneak
constexpr uint8_t kDisableMovementBit = 0x01u;
constexpr uintptr_t kCellObjectList = 0xAC;
constexpr uintptr_t kCellWorldSpace = 0xC0;
constexpr uintptr_t kWorldPersistentCell = 0x34;  // TESWorldSpace: TESObjectCELL* of the whole world's persistent refs (RE 0x005013B0)

// TESNPC offsets (FOSE GameForms.h + RE TESNPC::SaveForm).
constexpr uintptr_t kNpcBaseFlags = 0x34;
constexpr uint32_t kNpcFlagEssential = 0x2;  // in kNpcBaseFlags (TESActorBaseData), what SetEssential sets (0x00528EA0)
constexpr uintptr_t kNpcServicesFlags = 0x9C;  // TESAIForm (+0x90) + 0x0C (BarterMenu service categories)
constexpr uintptr_t kNpcFullNameStr = 0xD4;
constexpr uintptr_t kNpcRace = 0x110;
constexpr uintptr_t kNpcFaceGenBase = 0x134;  // 3 structs of 0x18 bytes (FGGS, FGGA, FGTS)
constexpr uintptr_t kNpcHair = 0x198;
constexpr uintptr_t kNpcHairLength = 0x19C;
constexpr uintptr_t kNpcEyes = 0x1A0;
constexpr uintptr_t kNpcHairColor = 0x1B8;
constexpr uintptr_t kNpcHeadParts = 0x1BC;
constexpr uintptr_t kNpcHeight = 0x1D4;
constexpr uintptr_t kNpcWeight = 0x1D8;

// TESQuest / BGSQuestObjective offsets.
constexpr uintptr_t kQuestFlags = 0x3C;         // bit 0 = running, bit 1 = completed
constexpr uintptr_t kQuestCurrentStage = 0x60;  // uint8_t currentStage (RE: TESQuest::SetStage 0x0055CA09)
constexpr uintptr_t kObjectiveStatus = 0x20;    // bit 0 = displayed, bit 1 = completed

// Menu type IDs (FOSE GameMenus.h).
constexpr uint32_t kMenuMin = 0x03E9;
constexpr uint32_t kMenuInventory = 0x03EA;
constexpr uint32_t kMenuStats = 0x03EB;
constexpr uint32_t kMenuLoading = 0x03EF;
constexpr uint32_t kMenuStart = 0x03F5;
constexpr uint32_t kMenuMap = 0x03FF;
constexpr uintptr_t kStartMenuFlags = 0x1A0;  // bit 0x01: 0 = Main Menu, 1 = In-Game Pause Menu (RE: 0x006ED713, 0x006F3A10)

// DialogMenu / HUD / Renderer / SceneGraph offsets.
constexpr uintptr_t kDialogStage = 0x28;
constexpr uintptr_t kDialogSpeaker = 0x80;
constexpr uintptr_t kIfaceMenuMode = 0x0C;
constexpr uintptr_t kIfaceCursorPixelX = 0x38;
constexpr uintptr_t kIfaceCursorPixelY = 0x40;
constexpr uintptr_t kIfaceMenuRoot = 0x9C;
constexpr uintptr_t kIfacePipboyMgr = 0x174;
constexpr uintptr_t kIfacePipboyState = 0x4BC;   // uint32_t: 0=closed, 3=open, 4=closing (RE: 0x0061E080)
constexpr uintptr_t kPipboyIsOpen = 0x28;
constexpr uintptr_t kNiWorldRotate = 0x68;     // NiMatrix3, row-major: column i is the node's i axis
constexpr uintptr_t kNiWorldTranslate = 0x8C;
constexpr uintptr_t kNiObjectName = 0x08;      // NiObjectNET: const char* (NiFixedString)
constexpr uintptr_t kNiNodeChildren = 0xA0;    // NiNode: NiAVObject** (NiNode::GetObjectByName 0x0082E3B0)
constexpr uintptr_t kNiNodeChildCount = 0xA6;  // NiNode: u16
constexpr uintptr_t kHudTileHitPoints = 0x118;
constexpr uint32_t kTileX = 0x0FA1;
constexpr uint32_t kTileY = 0x0FA2;
constexpr uint32_t kTileVisible = 0x0FA3;
constexpr uint32_t kTileHeight = 0x0FB0;
constexpr uint32_t kTileWidth = 0x0FB1;
constexpr uintptr_t kRendererD3D9Device = 0x288;
constexpr uintptr_t kSceneGraphCamera = 0xAC;
constexpr uintptr_t kNiCamWorldToCam = 0x9C;   // float[4][4] row-major view*proj matrix
constexpr uintptr_t kNiCamFrustumTop = 0xE4;   // float frustum top = 0.75 * tan(curFov / 2)

constexpr uint32_t kFlagDeleted = 0x20;
constexpr uint32_t kFlagQuestItem = 0x400;
constexpr uint32_t kFlagDisabled = 0x800;
constexpr uint32_t kFlagDontSave = 0x4000;
constexpr uint32_t kAvHealth = 0x10;

constexpr float kRadToDeg = 57.2957795f;
constexpr float kDegToRad = 0.0174532925f;

using QueueUIMessageFn = bool(__cdecl*)(const char* msg, uint32_t emotion, const char* ddsPath, const char* soundName, float seconds);
using ShowMessageBoxFn = bool(__cdecl*)(const char* body, int unk1, const char* title, void(__cdecl* cb)(), int unk2, int flags, ...);
using GetMsgBoxResultFn = int8_t(__cdecl*)();
using OpenBarterMenuFn = void(__cdecl*)(void* vendorRef, int barterDiscount);
using GetFormFullNameFn = const char*(__cdecl*)(void* form);
using LookupFormByIDFn = void*(__cdecl*)(uint32_t id);
using ActorRemoveItemFn = void*(__thiscall*)(void* actor, void* item, void* xData, uint32_t count, uint32_t keepOwner, uint32_t drop,
                                             void* destCont, void* dropPos, void* dropRot, uint32_t unk1, uint32_t unk2);
using ActorRestoreAVFn = void(__thiscall*)(void* actor, uint32_t avIndex, float amount);
using FormHeapAllocFn = void*(__cdecl*)(size_t size);
using CreateFormFn = void*(__cdecl*)(uint8_t typeId);
using DataHandlerAddFormFn = uint32_t(__thiscall*)(void* dh, void* form);
using CopyFromFn = void(__thiscall*)(void* dst, const void* src);
using StringSetFn = void(__thiscall*)(void* str, const char* text, int unk);
using FaceGenResizeFn = void(__thiscall*)(void* vec, size_t count, float fill);
using GetExtraContFn = void*(__thiscall*)(void* extraList);
using PlaceAtMeFn = void*(__cdecl*)(void* target, void* form, uint32_t count, uint32_t distance, uint32_t direction, float health);
using AxisFn = void(__cdecl*)(void* ref, char axis, float value);
using RefSetScaleFn = void(__thiscall*)(void* ref, float scale);
using RefUpdate3DFn = void(__thiscall*)(void* ref, uint32_t unk);
using RefGetNiNodeFn = void*(__thiscall*)(void* ref);
using FindNodeByNameFn = void*(__cdecl*)(void* rootNode, void* fixedName);
using TileGetFloatFn = float(__thiscall*)(void* tile, uint32_t traitId);
using GetTileMenuFn = void*(__cdecl*)(uint32_t menuType);
using FindTileChildFn = void*(__cdecl*)(void* parent, const char* name);
using GameHeapAllocFn = void*(__thiscall*)(void* heap, size_t size);
using TeleportReqCtorFn = void*(__thiscall*)(void* req);
using QueueTeleportFn = void(__thiscall*)(void* player, void* req);
using ClosePipboyFn = void(__thiscall*)(void* ifaceMgr, void(__cdecl* onClosed)());
using RTDynamicCastFn = void*(__cdecl*)(void* in, long vfDelta, void* srcType, void* dstType, int isReference);
using ActorBoolFn = void(__thiscall*)(void* actor, bool value);
using ActorFn = void(__thiscall*)(void* actor);
using ActorU32Fn = uint32_t(__thiscall*)(void* actor);
using ActorRetBoolFn = bool(__thiscall*)(void* actor);
using ActorAddFactionFn = void(__thiscall*)(void* actor, void* faction, int8_t rank);
using ActorAddItemFn = void(__thiscall*)(void* actor, void* item, void* extraData, uint32_t count);
using ActorEquipFn = void(__thiscall*)(void* actor, void* item, uint32_t count, void* extraData, uint32_t unk1, bool lock, uint32_t unk2);
using ActorGetAnimGroupFn = uint16_t(__thiscall*)(void* actor, uint32_t group, uint32_t a, uint32_t b, uint32_t c);
using RefGetAnimDataFn = void*(__thiscall*)(void* ref);
using AnimDataPlayFn = void(__thiscall*)(void* animData, uint32_t animId, uint32_t flags, int32_t a, int32_t b);
using ActorGetAnimActionFn = int32_t(__thiscall*)(void* actor);
using ActorSetAnimActionFn = void(__thiscall*)(void* actor, int32_t action, void* anim);
using AnimApplySeqFn = void*(__thiscall*)(void* animData, void* seq, uint32_t animId, int32_t arg);
using ProcessPtrArgFn = void(__thiscall*)(void* proc, void* arg);
using ProcessU32ArgFn = void(__thiscall*)(void* proc, uint32_t arg);
using ProcessSetWeaponOutFn = void(__thiscall*)(void* proc, void* actor, bool weaponOut);
using ActorMoverGetFlagsFn = uint32_t(__thiscall*)(void* mover);
using ExtraSetLookFn = void(__thiscall*)(void* extraList, void* target);
using DisableRefFn = void(__cdecl*)(void* ref, bool fadeOut);
using GetOpenStateFn = uint32_t(__cdecl*)(void* ref);
using RefActivateFn = bool(__thiscall*)(void* ref, void* actionRef, uint32_t a, uint32_t b, uint32_t c);
using RefSetStartAnimFn = void(__thiscall*)(void* ref, const char* sequence);
using ExtraListFn = void(__thiscall*)(void* extraList);
using CmdExecuteFn = bool(__cdecl*)(void* paramInfo, void* scriptData, void* thisObj, void* containingObj, void* scriptObj, void* eventList,
                                    double* result, uint32_t* opcodeOffsetPtr);
using QuestBoolFn = void(__thiscall*)(void* quest, bool value);
using RefPtrFn = void*(__thiscall*)(void* ref);
using LockSetLockedFn = void(__thiscall*)(void* lock, bool locked);
using RefVoidFn = void(__thiscall*)(void* ref);
using RefU32Fn = void(__thiscall*)(void* ref, uint32_t value);
using TermRefBoolFn = bool(__thiscall*)(void* terminal, void* ref);
using TermRefFn = void(__thiscall*)(void* terminal, void* ref);
using TermResetFn = void(__cdecl*)(void* ref, bool keep);
using PlayerHealthDamageFn = void(__thiscall*)(void* actor, void* attacker, float damage);
using PlayerSetControlsFn = void(__thiscall*)(void* player, uint32_t disable, uint32_t mask);
using ActorKillFn = void(__thiscall*)(void* actor, void* killer, float damage);
using ActorSetLifeStateFn = void(__thiscall*)(void* actor, uint32_t state);
using ProcGetIntFn = int32_t(__thiscall*)(void* proc);
using NpcActivateFn = bool(__thiscall*)(void* npc, void* target, void* activator, uint32_t a, uint32_t b, uint32_t c);
using RefActivationTypeFn = int32_t(__thiscall*)(void* ref);
using ExtraGetByTypeFn = void*(__thiscall*)(void* extraList, uint32_t type);
using RefSetLeveledFn = void(__thiscall*)(void* ref, void* base, void* pick);
using RefSetFormFn = void(__thiscall*)(void* ref, void* form);
using LevelActorFn = void(__thiscall*)(void* baseData, void* ref);
using LeveledRollFn = void(__thiscall*)(void* list, void* ref, void* out);
using RefSet3DFn = void(__thiscall*)(void* ref, void* node, bool b);
using QuestSetStageFn = bool(__thiscall*)(void* quest, uint16_t stage);
using QuestGetObjFn = void*(__thiscall*)(void* quest, uint32_t index);
using ObjSetStatusFn = void(__thiscall*)(void* obj, uint32_t status);
using DialogCloseFn = void(__cdecl*)();
using DamageHFFn = bool(__thiscall*)(void* actor, float health, float fatigue, void* attacker);
using ActorRetFloatFn = float(__thiscall*)(void* actor);
using AvGetIntFn = int32_t(__thiscall*)(void* avOwner, uint32_t av);
using AvGetFloatFn = float(__thiscall*)(void* avOwner, uint32_t av);
using ActorIsDeadFn = bool(__thiscall*)(void* actor, bool dyingOnly);
using ActorModAVFn = void(__thiscall*)(void* actor, uint32_t av, float delta, void* attacker);
using ProcSetFloatFn = void(__thiscall*)(void* proc, float value);

template <class T>
T at(uintptr_t base, uintptr_t offset) {
  return *reinterpret_cast<const T*>(base + offset);
}

template <class T>
T& refAt(uintptr_t base, uintptr_t offset) {
  return *reinterpret_cast<T*>(base + offset);
}

void* cast(void* obj, uintptr_t from, uintptr_t to) {
  if (!obj) return nullptr;
  return reinterpret_cast<RTDynamicCastFn>(kRTDynamicCast)(obj, 0, reinterpret_cast<void*>(from), reinterpret_cast<void*>(to), 0);
}

uint32_t idOf(uintptr_t form) { return form ? at<uint32_t>(form, kFormRefId) : 0; }

void placeOf(uintptr_t ref, uint32_t& cellId, uint32_t& worldspaceId) {
  const auto cell = at<uintptr_t>(ref, kRefParentCell);
  cellId = idOf(cell);
  worldspaceId = cell ? idOf(at<uintptr_t>(cell, kCellWorldSpace)) : 0;
}

bool extraListHasType(uintptr_t extraList, uint8_t type) {
  if (!extraList || type >= 0x60) return false;
  const uint8_t byte = at<uint8_t>(extraList, 0x08 + (type >> 3));
  return (byte & (1u << (type & 7))) != 0;
}

// Plain POD buffer for reading PlayerLook inside SEH __try (no std::vector unwinding).
struct RawLook {
  bool female = false;
  uint32_t race = 0;
  uint32_t hair = 0;
  uint32_t eyes = 0;
  uint32_t hairColor = 0;
  float hairLength = 0;
  float height = 1.0f;
  float weight = 50.0f;
  float scale = 1.0f;
  uint32_t headParts[fo3coop::kMaxLookForms] = {};
  size_t headPartCount = 0;
  float face[3][fo3coop::kMaxFaceValues] = {};
  size_t faceCount[3] = {};
  uint32_t equipped[fo3coop::kMaxLookForms] = {};
  size_t equippedCount = 0;
};

// ——— No C++ objects with destructors below: __try needs frames without unwinding. ———

bool readPlayerUnsafe(PlayerSnapshot& out) {
  const auto player = *reinterpret_cast<const uintptr_t*>(kThePlayer);
  if (player == 0) return false;
  out.refId = idOf(player);
  for (int i = 0; i < 3; ++i) {
    out.rot[i] = at<float>(player, kRefRot + 4 * i);
    out.pos[i] = at<float>(player, kRefPos + 4 * i);
  }
  placeOf(player, out.cellId, out.worldspaceId);
  void* actor = reinterpret_cast<void*>(player);
  out.moveFlags = static_cast<uint16_t>(reinterpret_cast<ActorU32Fn>(kActorGetMoveFlags)(actor) & 0xFFFFu);
  out.weaponState = reinterpret_cast<ActorRetBoolFn>(kActorIsWeaponOut)(actor) ? 1 : 0;
  return true;
}

bool readPlayerLookUnsafe(RawLook& out) {
  const auto player = *reinterpret_cast<const uintptr_t*>(kThePlayer);
  if (!player) return false;
  const auto npc = at<uintptr_t>(player, kRefBaseForm);
  if (!npc || at<uint8_t>(npc, kFormTypeID) != kFormType_NPC) return false;

  out.female = (at<uint32_t>(npc, kNpcBaseFlags) & 1u) != 0;
  out.race = idOf(at<uintptr_t>(npc, kNpcRace));
  out.hair = idOf(at<uintptr_t>(npc, kNpcHair));
  out.hairLength = at<float>(npc, kNpcHairLength);
  out.eyes = idOf(at<uintptr_t>(npc, kNpcEyes));
  out.hairColor = at<uint32_t>(npc, kNpcHairColor);
  out.height = at<float>(npc, kNpcHeight);
  out.weight = at<float>(npc, kNpcWeight);
  out.scale = at<float>(player, kRefScale);
  if (!(out.scale > 0.1f && out.scale < 5.0f)) out.scale = 1.0f;

  // Head parts (tList<BGSHeadPart> inline at +0x1BC).
  out.headPartCount = 0;
  for (uintptr_t node = npc + kNpcHeadParts; node && out.headPartCount < fo3coop::kMaxLookForms; node = at<uintptr_t>(node, 4)) {
    const auto part = at<uintptr_t>(node, 0);
    if (!part) continue;
    const uint32_t fid = idOf(part);
    if (fid) out.headParts[out.headPartCount++] = fid;
  }

  // Three FaceGen arrays: FGGS (+0x134), FGGA (+0x14C), FGTS (+0x164).
  for (int f = 0; f < 3; ++f) {
    const uintptr_t vec = npc + kNpcFaceGenBase + static_cast<uintptr_t>(f) * 0x18;
    const auto begin = at<uintptr_t>(vec, 0x04);
    const auto end = at<uintptr_t>(vec, 0x08);
    const uint32_t count = at<uint32_t>(vec, 0x10);
    const uint32_t stride = at<uint32_t>(vec, 0x14);
    out.faceCount[f] = 0;
    if (!begin || end <= begin || count == 0 || stride == 0) continue;
    const size_t avail = (end - begin) / sizeof(float);
    const size_t n = count < fo3coop::kMaxFaceValues ? count : fo3coop::kMaxFaceValues;
    for (size_t i = 0; i < n; ++i) {
      const size_t idx = i * stride;
      if (idx >= avail) break;
      out.face[f][out.faceCount[f]++] = *reinterpret_cast<const float*>(begin + idx * sizeof(float));
    }
  }

  // Equipped items via ExtraContainerChanges.
  // 0x0040AB00 returns ExtraContainerChanges::Data* directly (objList is at +0x00).
  out.equippedCount = 0;
  void* contData = reinterpret_cast<GetExtraContFn>(kGetExtraContChanges)(reinterpret_cast<void*>(player + kRefExtraList));
  if (contData) {
    const auto objList = at<uintptr_t>(reinterpret_cast<uintptr_t>(contData), 0x00);
    for (uintptr_t node = objList; node && out.equippedCount < fo3coop::kMaxLookForms; node = at<uintptr_t>(node, 4)) {
      const auto entry = at<uintptr_t>(node, 0);
      if (!entry) continue;
      const auto extendList = at<uintptr_t>(entry, 0x00);
      const auto form = at<uintptr_t>(entry, 0x08);
      if (!extendList || !form) continue;
      const uint8_t ft = at<uint8_t>(form, kFormTypeID);
      if (ft != kFormType_Armor && ft != kFormType_Clothing && ft != kFormType_Weapon) continue;
      bool worn = false;
      for (uintptr_t xn = extendList; xn; xn = at<uintptr_t>(xn, 4)) {
        const auto xList = at<uintptr_t>(xn, 0);
        if (extraListHasType(xList, kExtraWorn) || extraListHasType(xList, kExtraWornLeft)) {
          worn = true;
          break;
        }
      }
      if (!worn) continue;
      const uint32_t fid = idOf(form);
      if (fid) out.equipped[out.equippedCount++] = fid;
    }
  }
  return true;
}

void* findRefUnsafe(uint32_t refId) {
  if (refId == 0) return nullptr;
  void* form = reinterpret_cast<LookupFormByIDFn>(kLookupFormByID)(refId);
  if (!form) return nullptr;
  void* ref = cast(form, kTD_TESForm, kTD_TESObjectREFR);
  if (!ref) return nullptr;
  if (at<uint32_t>(reinterpret_cast<uintptr_t>(ref), kFormFlags) & kFlagDeleted) return nullptr;
  return ref;
}

uint32_t spawnUnsafe(uint32_t baseFormId) {
  void* player = *reinterpret_cast<void* const*>(kThePlayer);
  void* base = reinterpret_cast<LookupFormByIDFn>(kLookupFormByID)(baseFormId);
  if (!player || !base) return 0;
  void* ref = reinterpret_cast<PlaceAtMeFn>(kPlaceAtMe)(player, base, 1, 0, 0, 1.0f);
  return idOf(reinterpret_cast<uintptr_t>(ref));
}

uint32_t cloneNpcBaseUnsafe(uint32_t templateFormId) {
  void* dh = *reinterpret_cast<void* const*>(kDataHandler);
  void* src = reinterpret_cast<LookupFormByIDFn>(kLookupFormByID)(templateFormId);
  if (!dh || !src || at<uint8_t>(reinterpret_cast<uintptr_t>(src), kFormTypeID) != kFormType_NPC) return 0;
  void* clone = reinterpret_cast<CreateFormFn>(kCreateFormInstance)(kFormType_NPC);
  if (!clone) return 0;
  const auto vtbl = *reinterpret_cast<uintptr_t* const*>(clone);
  reinterpret_cast<CopyFromFn>(vtbl[0x42])(clone, src);
  reinterpret_cast<DataHandlerAddFormFn>(kDataHandlerAddForm)(dh, clone);
  // Temp clone only (not added to CreatedBaseObjectsList) + DontSave flag so it never touches saves.
  refAt<uint32_t>(reinterpret_cast<uintptr_t>(clone), kFormFlags) |= kFlagDontSave;
  // Accept all tradable item categories when opened in Fallout 3's official BarterMenu.
  refAt<uint32_t>(reinterpret_cast<uintptr_t>(clone), kNpcServicesFlags) = 0xFFFFFFFFu;
  return idOf(reinterpret_cast<uintptr_t>(clone));
}

bool applyNpcNameUnsafe(uint32_t npcFormId, const char* displayName) {
  void* form = reinterpret_cast<LookupFormByIDFn>(kLookupFormByID)(npcFormId);
  if (!form || at<uint8_t>(reinterpret_cast<uintptr_t>(form), kFormTypeID) != kFormType_NPC) return false;
  const auto npc = reinterpret_cast<uintptr_t>(form);
  reinterpret_cast<StringSetFn>(kStringSet)(reinterpret_cast<void*>(npc + kNpcFullNameStr), displayName ? displayName : "", 0);
  return true;
}

bool applyNpcAppearanceUnsafe(uint32_t npcFormId, const RawLook& look, const char* displayName) {
  void* form = reinterpret_cast<LookupFormByIDFn>(kLookupFormByID)(npcFormId);
  if (!form || at<uint8_t>(reinterpret_cast<uintptr_t>(form), kFormTypeID) != kFormType_NPC) return false;
  const auto npc = reinterpret_cast<uintptr_t>(form);
  const auto lookup = reinterpret_cast<LookupFormByIDFn>(kLookupFormByID);

  uint32_t& baseFlags = refAt<uint32_t>(npc, kNpcBaseFlags);
  if (look.female)
    baseFlags |= 1u;
  else
    baseFlags &= ~1u;

  if (look.race) {
    if (void* r = lookup(look.race)) refAt<void*>(npc, kNpcRace) = r;
  }
  if (look.hair) {
    if (void* h = lookup(look.hair)) refAt<void*>(npc, kNpcHair) = h;
  }
  if (look.eyes) {
    if (void* e = lookup(look.eyes)) refAt<void*>(npc, kNpcEyes) = e;
  }
  refAt<float>(npc, kNpcHairLength) = look.hairLength;
  refAt<uint32_t>(npc, kNpcHairColor) = look.hairColor;
  if (look.height > 0.2f && look.height < 3.0f) refAt<float>(npc, kNpcHeight) = look.height;
  refAt<float>(npc, kNpcWeight) = look.weight;

  // Head parts (tList<BGSHeadPart> inline at +0x1BC).
  refAt<void*>(npc, kNpcHeadParts) = nullptr;
  refAt<void*>(npc, kNpcHeadParts + 4) = nullptr;
  uintptr_t curNode = npc + kNpcHeadParts;
  bool first = true;
  for (size_t i = 0; i < look.headPartCount; ++i) {
    void* part = lookup(look.headParts[i]);
    if (!part) continue;
    if (first) {
      refAt<void*>(curNode, 0) = part;
      first = false;
    } else {
      auto* nextNode = static_cast<uintptr_t*>(reinterpret_cast<FormHeapAllocFn>(kFormHeapAllocate)(8));
      if (!nextNode) break;
      nextNode[0] = reinterpret_cast<uintptr_t>(part);
      nextNode[1] = 0;
      refAt<uintptr_t>(curNode, 4) = reinterpret_cast<uintptr_t>(nextNode);
      curNode = reinterpret_cast<uintptr_t>(nextNode);
    }
  }

  // Three FaceGen arrays: resize via game's own allocator, then copy values.
  for (int f = 0; f < 3; ++f) {
    if (look.faceCount[f] == 0) continue;
    const uintptr_t vec = npc + kNpcFaceGenBase + static_cast<uintptr_t>(f) * 0x18;
    const size_t n = look.faceCount[f];
    refAt<uint32_t>(vec, 0x10) = static_cast<uint32_t>(n);
    refAt<uint32_t>(vec, 0x14) = 1;
    reinterpret_cast<FaceGenResizeFn>(kFaceGenResize)(reinterpret_cast<void*>(vec), n, 0.0f);
    const auto begin = at<uintptr_t>(vec, 0x04);
    const auto end = at<uintptr_t>(vec, 0x08);
    if (begin && end >= begin + n * sizeof(float)) {
      std::memcpy(reinterpret_cast<void*>(begin), look.face[f], n * sizeof(float));
    }
  }

  if (displayName && displayName[0]) {
    reinterpret_cast<StringSetFn>(kStringSet)(reinterpret_cast<void*>(npc + kNpcFullNameStr), displayName, 0);
  }
  return true;
}

bool readRefUnsafe(void* ref, RefState& out) {
  const auto r = reinterpret_cast<uintptr_t>(ref);
  out.baseFormId = idOf(at<uintptr_t>(r, kRefBaseForm));
  for (int i = 0; i < 3; ++i) out.pos[i] = at<float>(r, kRefPos + 4 * i);
  out.rotX = at<float>(r, kRefRot);
  out.rotY = at<float>(r, kRefRot + 4);
  out.rotZ = at<float>(r, kRefRot + 8);
  out.disabled = (at<uint32_t>(r, kFormFlags) & kFlagDisabled) != 0;
  const auto loaded = at<uintptr_t>(r, kRefLoadedData);
  out.loaded = loaded && at<uintptr_t>(loaded, 0x14) != 0;
  placeOf(r, out.cellId, out.worldspaceId);
  return true;
}

size_t refNameUnsafe(void* ref, char* buf, size_t cap) {
  if (!ref || cap == 0) return 0;
  buf[0] = '\0';
  const auto base = at<uintptr_t>(reinterpret_cast<uintptr_t>(ref), kRefBaseForm);
  if (!base) return 0;
  const char* s = nullptr;
  if (at<uint8_t>(base, kFormTypeID) == kFormType_NPC) {
    s = at<const char*>(base, kNpcFullNameStr);
  }
  if (!s || !s[0]) return 0;
  size_t n = std::strlen(s);
  if (n >= cap) n = cap - 1;
  std::memcpy(buf, s, n);
  buf[n] = '\0';
  return n;
}

bool isDeadActor(void* actor);
float healthPctOfActor(void* actor);

void readLimbsOfActor(void* actor, uint8_t* out);

constexpr size_t kMaxLoadedCells = 13 * 13;

// The cells the game keeps loaded around the player: outside, every cell of the grid, not only
// the one under them; inside (or while the grid is not around us yet, mid-load), their own cell.
size_t loadedCellsUnsafe(uintptr_t* out) {
  const auto p = *reinterpret_cast<const uintptr_t*>(kThePlayer);
  if (!p) return 0;
  const auto cell = at<uintptr_t>(p, kRefParentCell);
  if (!cell) return 0;
  const auto tes = *reinterpret_cast<const uintptr_t*>(kTES);
  const auto grid = tes ? at<uintptr_t>(tes, kTesGridCells) : 0;
  if (at<uintptr_t>(cell, kCellWorldSpace) && grid) {
    const uint32_t size = at<uint32_t>(grid, kGridSize);
    const auto cells = at<uintptr_t>(grid, kGridCellsArray);
    if (cells && size > 0 && size <= 13) {
      size_t n = 0;
      bool sawOwn = false;
      for (uint32_t i = 0; i < size * size; ++i) {
        const auto c = at<uintptr_t>(cells, 4 * i);
        if (!c) continue;
        sawOwn = sawOwn || c == cell;
        out[n++] = c;
      }
      if (sawOwn) return n;
    }
  }
  out[0] = cell;
  return 1;
}

bool has3D(uintptr_t ref) {
  const auto loaded = at<uintptr_t>(ref, kRefLoadedData);
  return loaded && at<uintptr_t>(loaded, 0x14) != 0;
}

// The game's process manager (RE: Cmd_KillAllActors_Execute 0x00531A10 walks it): the actors it
// runs AI for, by process level, wherever their reference is kept.
constexpr uintptr_t kProcessManager = 0x0107C0A0;
constexpr uintptr_t kPmObjects = 0x08;  // MobileObject** (an NiTArray's data)
constexpr uintptr_t kPmBegin = 0x14;    // uint32_t[4]: first index of high, middle-high, middle-low, low
constexpr uintptr_t kPmEnd = 0x24;      // uint32_t[4]: one past the last
constexpr size_t kMaxProcessActors = 512;

// The actors last found in the process lists and in no cell list: what the cell walk alone misses.
uint32_t gOutsideCells[8];
size_t gOutsideCellsCount = 0;

bool walkable(uintptr_t r, uint32_t id) {
  if (id == 0 || id == 0x00000014u || id >= 0xFF000000u) return false;
  return (at<uint32_t>(r, kFormFlags) & (kFlagDeleted | kFlagDisabled)) == 0;
}

// Calls fn(ref, id) for every reference around the player that is not deleted, not disabled, not
// the player and not made at run time, until fn returns false. First the actors the game runs AI
// for near the player (high and middle-high process), wherever their reference is kept; then, once
// each, every cell's references: outside, every cell of the grid plus the worldspace's persistent
// cell, which holds the persistent references of the whole world (patrolling eyebots, travelling
// NPCs, load doors): of those, only the ones with their 3D, which are the ones around us.
template <class Fn>
void forEachLoadedRef(Fn&& fn) {
  uintptr_t cells[kMaxLoadedCells + 1];
  size_t count = loadedCellsUnsafe(cells);
  if (count == 0) return;

  uint32_t actors[kMaxProcessActors];
  bool inCells[kMaxProcessActors] = {};
  size_t actorCount = 0;
  if (const auto objects = at<uintptr_t>(kProcessManager, kPmObjects)) {
    for (uintptr_t level = 0; level < 2; ++level) {
      const uint32_t begin = at<uint32_t>(kProcessManager, kPmBegin + 4 * level);
      const uint32_t end = at<uint32_t>(kProcessManager, kPmEnd + 4 * level);
      if (end <= begin || end - begin > 4096) continue;
      for (uint32_t i = begin; i < end && actorCount < kMaxProcessActors; ++i) {
        const auto r = at<uintptr_t>(objects, 4 * i);
        if (!r || !cast(reinterpret_cast<void*>(r), kTD_TESObjectREFR, kTD_Actor)) continue;
        const uint32_t id = at<uint32_t>(r, kFormRefId);
        if (!walkable(r, id) || std::find(actors, actors + actorCount, id) != actors + actorCount) continue;
        actors[actorCount++] = id;
        if (!fn(r, id)) return;
      }
    }
  }
  std::sort(actors, actors + actorCount);  // looked up for every reference of every cell below

  const auto ws = at<uintptr_t>(cells[0], kCellWorldSpace);
  const auto persistent = ws ? at<uintptr_t>(ws, kWorldPersistentCell) : 0;
  if (persistent && std::find(cells, cells + count, persistent) == cells + count) cells[count++] = persistent;
  for (size_t c = 0; c < count; ++c) {
    const bool onlyWith3D = cells[c] == persistent;
    size_t visited = 0;
    for (uintptr_t node = cells[c] + kCellObjectList; node && visited < 65536; node = at<uintptr_t>(node, 4)) {
      ++visited;
      const auto r = at<uintptr_t>(node, 0);
      if (!r) continue;
      const uint32_t id = at<uint32_t>(r, kFormRefId);
      if (!walkable(r, id)) continue;
      if (const auto it = std::lower_bound(actors, actors + actorCount, id); it != actors + actorCount && *it == id) {
        inCells[it - actors] = true;  // visited already
        continue;
      }
      if (onlyWith3D && !has3D(r)) continue;
      if (!fn(r, id)) return;
    }
  }

  gOutsideCellsCount = 0;
  for (size_t i = 0; i < actorCount && gOutsideCellsCount < std::size(gOutsideCells); ++i)
    if (!inCells[i]) gOutsideCells[gOutsideCellsCount++] = actors[i];
}

// The living and dead actors around the player.
size_t readCellNpcsUnsafe(fo3coop::NpcPose* out, size_t cap) {
  size_t n = 0;
  forEachLoadedRef([&](uintptr_t r, uint32_t id) {
    void* actor = cast(reinterpret_cast<void*>(r), kTD_TESObjectREFR, kTD_Actor);
    if (!actor) return true;
    fo3coop::NpcPose& dst = out[n++];
    dst = fo3coop::NpcPose{};
    dst.refId = id;
    for (int i = 0; i < 3; ++i) dst.pos[i] = at<float>(r, kRefPos + 4 * i);
    dst.rotX = at<float>(r, kRefRot);
    dst.rotZ = at<float>(r, kRefRot + 8);
    dst.moveFlags = static_cast<uint16_t>(reinterpret_cast<ActorU32Fn>(kActorGetMoveFlags)(actor) & 0xFFFFu);
    dst.weaponState = reinterpret_cast<ActorRetBoolFn>(kActorIsWeaponOut)(actor) ? 1u : 0u;
    const bool dead = isDeadActor(actor);
    dst.flags = static_cast<uint8_t>((dead ? fo3coop::npcflag::kDead : 0u) |
                                     (at<uint8_t>(reinterpret_cast<uintptr_t>(actor), kActorInCombat) ? fo3coop::npcflag::kInCombat : 0u));
    if (dead) {
      dst.health = 0;
    } else {
      const float pct = healthPctOfActor(actor);
      const float scaled = pct < 0.0f ? static_cast<float>(fo3coop::kFullHealth) : pct * static_cast<float>(fo3coop::kFullHealth) + 0.5f;
      dst.health = static_cast<uint16_t>(scaled < 1.0f ? 1.0f : (scaled > 65535.0f ? 65535.0f : scaled));  // 0 only when dead
      readLimbsOfActor(actor, dst.limbs);
    }
    dst.killer = fo3coop::kNoSlot;
    return n < cap;
  });
  return n;
}

// The dead actors around the player: only their ids, so it is cheap enough to run several times a
// second.
size_t readCellDeadUnsafe(uint32_t* out, size_t cap) {
  size_t n = 0;
  forEachLoadedRef([&](uintptr_t r, uint32_t id) {
    const auto base = at<uintptr_t>(r, kRefBaseForm);
    if (!base) return true;
    // NPC_, CREA, and the leveled LVLC / LVLN, in case a placed actor keeps its leveled base.
    const uint8_t type = at<uint8_t>(base, kFormTypeID);
    if (type < kFormType_NPC || type > kFormType_LeveledNpc) return true;
    void* actor = cast(reinterpret_cast<void*>(r), kTD_TESObjectREFR, kTD_Actor);
    if (actor && isDeadActor(actor)) out[n++] = id;
    return n < cap;
  });
  return n;
}

// The doors around the player, and the activators that open like one.
size_t readCellDoorsUnsafe(DoorReading* out, size_t cap) {
  size_t n = 0;
  forEachLoadedRef([&](uintptr_t r, uint32_t id) {
    const auto base = at<uintptr_t>(r, kRefBaseForm);
    if (!base) return true;
    const uint8_t type = at<uint8_t>(base, kFormTypeID);
    if (type != kFormType_Door && type != kFormType_Activator) return true;
    // An activator only ever leaves 3 (closed) when its model has Open and Close animations.
    const uint32_t state = reinterpret_cast<GetOpenStateFn>(kGetOpenState)(reinterpret_cast<void*>(r));
    if (state == 0 || state > 4) return true;
    out[n++] = DoorReading{id, static_cast<uint8_t>(state)};
    return n < cap;
  });
  return n;
}

// 1 locked, 0 unlocked, -1 no lock: GetLocked's reading, without its broken-lock and lockout cases
// (a forced lock is still locked).
int lockStateOf(uintptr_t r) {
  const auto base = at<uintptr_t>(r, kRefBaseForm);
  if (!base) return -1;
  const uint8_t type = at<uint8_t>(base, kFormTypeID);
  if (type != kFormType_Door && type != kFormType_Container && type != kFormType_Terminal) return -1;
  if (const auto lock = reinterpret_cast<uintptr_t>(reinterpret_cast<RefPtrFn>(kRefGetLockData)(reinterpret_cast<void*>(r))))
    return (at<uint8_t>(lock, kLockFlags) & 1) ? 1 : 0;
  if (type != kFormType_Terminal) return -1;
  return reinterpret_cast<TermRefBoolFn>(kTermIsUnlocked)(reinterpret_cast<void*>(base), reinterpret_cast<void*>(r)) ? 0 : 1;
}

size_t readCellLocksUnsafe(LockReading* out, size_t cap) {
  size_t n = 0;
  forEachLoadedRef([&](uintptr_t r, uint32_t id) {
    const int state = lockStateOf(r);
    if (state < 0) return true;
    out[n++] = LockReading{id, state == 1};
    return n < cap;
  });
  return n;
}

int lockStateUnsafe(void* ref) { return lockStateOf(reinterpret_cast<uintptr_t>(ref)); }

// Cmd_UnLock_Execute (0x00527FB0) without its "as owner" argument.
bool unlockRefUnsafe(void* ref) {
  const auto r = reinterpret_cast<uintptr_t>(ref);
  const auto base = at<uintptr_t>(r, kRefBaseForm);
  if (!base) return false;
  if (void* lock = reinterpret_cast<RefPtrFn>(kRefGetLockData)(ref)) {
    reinterpret_cast<LockSetLockedFn>(kLockSetLocked)(lock, false);
    reinterpret_cast<RefVoidFn>(kRefLockChanged)(ref);
    auto** vtbl = *reinterpret_cast<void***>(ref);
    reinterpret_cast<RefU32Fn>(vtbl[kVtRefUpdateChanged / 4])(ref, 1);
    return true;
  }
  if (at<uint8_t>(base, kFormTypeID) != kFormType_Terminal) return false;
  reinterpret_cast<TermRefFn>(kTermUnlock)(reinterpret_cast<void*>(base), ref);
  reinterpret_cast<TermResetFn>(kTermResetTries)(ref, false);
  return true;
}

bool isActorBaseType(uint8_t t) { return t == kFormType_NPC || t == kFormType_Creature; }

// The ExtraLeveledCreature of a leveled actor, or 0: +0x0C its own base (an NPC_ or CREA whose
// template is a leveled list), +0x10 what the list gave it. Its base is a temporary copy of the
// former with the latter as template.
uintptr_t leveledExtraOf(uintptr_t r) {
  const uintptr_t xList = r + kRefExtraList;
  if (!extraListHasType(xList, kExtraLeveledCreature)) return 0;
  return reinterpret_cast<uintptr_t>(reinterpret_cast<ExtraGetByTypeFn>(kExtraGetByType)(reinterpret_cast<void*>(xList), kExtraLeveledCreature));
}

uint32_t leveledPickOf(uintptr_t r) {
  const auto base = at<uintptr_t>(r, kRefBaseForm);
  if (!base || !isActorBaseType(at<uint8_t>(base, kFormTypeID))) return 0;
  const auto x = leveledExtraOf(r);
  if (!x) return 0;
  const auto pick = at<uintptr_t>(x, kExtraLeveledPick);
  return pick && isActorBaseType(at<uint8_t>(pick, kFormTypeID)) ? idOf(pick) : 0;
}

size_t readCellLeveledUnsafe(LeveledReading* out, size_t cap) {
  size_t n = 0;
  forEachLoadedRef([&](uintptr_t r, uint32_t id) {
    const uint32_t pick = leveledPickOf(r);
    if (pick) out[n++] = LeveledReading{id, pick};
    return n < cap;
  });
  return n;
}

uint32_t leveledPickUnsafe(void* ref) { return leveledPickOf(reinterpret_cast<uintptr_t>(ref)); }

// Disable or Enable at once, under the lock the game's queue holds while it runs them.
void enableNow(void* ref, bool enable) {
  auto* cs = reinterpret_cast<CRITICAL_SECTION*>(kEnableQueueLock);
  EnterCriticalSection(cs);
  __try {
    reinterpret_cast<RefVoidFn>(enable ? kRefEnableNow : kRefDisableNow)(ref);
  } __finally {
    LeaveCriticalSection(cs);
  }
}

// A cell reset's leveling (0x004D6C2F..0x004D6C74), for an actor in the world: it leaves the world
// first (what Disable does, at once rather than queued) and comes back after (Enable), so its 3D,
// AI and inventory are built anew from the new base. The old temporary base is kept, not deleted
// as the cell reset does: an actor that was in the world may still be pointed at from elsewhere.
bool relevelActorUnsafe(void* ref, bool* outOfWorld) {
  const auto r = reinterpret_cast<uintptr_t>(ref);
  if (at<uint32_t>(r, kFormFlags) & (kFlagDisabled | kFlagDeleted)) return false;
  const auto temp = at<uintptr_t>(r, kRefBaseForm);
  const auto x = leveledExtraOf(r);
  if (!temp || !x) return false;
  const auto base = at<uintptr_t>(x, kExtraLeveledBase);
  if (!base || base == temp || !isActorBaseType(at<uint8_t>(base, kFormTypeID))) return false;
  const auto tmpl = at<uintptr_t>(base + kActorBaseData, kActorBaseTemplate);
  if (!tmpl) return false;
  const uint8_t tt = at<uint8_t>(tmpl, kFormTypeID);
  if (tt != kFormType_LeveledCreature && tt != kFormType_LeveledNpc) return false;

  *outOfWorld = true;
  enableNow(ref, false);
  auto** vtbl = *reinterpret_cast<void***>(ref);
  reinterpret_cast<RefSet3DFn>(vtbl[kVtRefSet3D / 4])(ref, nullptr, false);
  reinterpret_cast<RefSetFormFn>(kRefSetBaseForm)(ref, reinterpret_cast<void*>(base));
  reinterpret_cast<RefSetLeveledFn>(kRefSetLeveledCreature)(ref, nullptr, nullptr);
  reinterpret_cast<LevelActorFn>(kLevelActor)(reinterpret_cast<void*>(base + kActorBaseData), ref);
  enableNow(ref, true);
  *outOfWorld = false;
  return at<uintptr_t>(r, kRefBaseForm) != base && leveledExtraOf(r) != 0;
}

// Loose objects that the physics moves: the things a player picks up, and the moveable statics
// (tires, carts, barrels, cones). Statics never move, and actors are not props.
bool isPropType(uint8_t t) {
  return t == kFormType_MoveableStatic || t == kFormType_Misc || t == kFormType_Weapon || t == kFormType_Armor ||
         t == kFormType_Clothing || t == kFormType_Book || t == kFormType_Ammo || t == kFormType_Alchemy ||
         t == kFormType_Ingredient || t == kFormType_Key || t == kFormType_Note;
}

bool readRefHeadPosUnsafe(void* ref, float* outPos);

bool isActorRefType(uint8_t t) { return t >= kFormType_NPC && t <= kFormType_LeveledNpc; }

// A corpse with its 3D, read like a prop: its body is where its head bone is drawn, since the
// ragdoll moves the body however far the reference stays behind. False for the living, and for a
// body without a head bone.
bool readCorpseUnsafe(uintptr_t r, uint32_t id, PropReading& p) {
  void* actor = cast(reinterpret_cast<void*>(r), kTD_TESObjectREFR, kTD_Actor);
  if (!actor || !isDeadActor(actor)) return false;
  float body[3];
  if (!readRefHeadPosUnsafe(reinterpret_cast<void*>(r), body)) return false;
  p = PropReading{};
  p.refId = id;
  placeOf(r, p.cellId, p.worldspaceId);
  for (int i = 0; i < 3; ++i) {
    p.pos[i] = at<float>(r, kRefPos + 4 * i);
    p.rot[i] = at<float>(r, kRefRot + 4 * i);
    p.nodePos[i] = body[i];
  }
  p.hasNodePos = true;
  p.corpse = true;
  return true;
}

// One prop with its 3D: where its reference says it is, and where its 3D is drawn.
void readPropUnsafe(uintptr_t r, uint32_t id, PropReading& p) {
  p = PropReading{};
  p.refId = id;
  placeOf(r, p.cellId, p.worldspaceId);
  for (int i = 0; i < 3; ++i) {
    p.pos[i] = at<float>(r, kRefPos + 4 * i);
    p.rot[i] = at<float>(r, kRefRot + 4 * i);
  }
  const auto node = at<uintptr_t>(at<uintptr_t>(r, kRefLoadedData), 0x14);
  p.hasNodePos = true;
  for (int i = 0; i < 3; ++i) {
    p.nodePos[i] = at<float>(node, kNiWorldTranslate + 4 * i);
    if (!std::isfinite(p.nodePos[i])) p.hasNodePos = false;
  }
}

// The props around the player that have their 3D (no 3D, no physics), and the corpses (0.2.7).
size_t readCellPropsUnsafe(PropReading* out, size_t cap) {
  size_t n = 0;
  forEachLoadedRef([&](uintptr_t r, uint32_t id) {
    const auto base = at<uintptr_t>(r, kRefBaseForm);
    if (!base || !has3D(r)) return true;
    const uint8_t type = at<uint8_t>(base, kFormTypeID);
    if (isPropType(type))
      readPropUnsafe(r, id, out[n++]);
    else if (isActorRefType(type) && readCorpseUnsafe(r, id, out[n]))
      ++n;
    return n < cap;
  });
  return n;
}

// A living actor is no prop: false until it is a corpse.
bool readPropOneUnsafe(void* ref, PropReading& out) {
  const auto r = reinterpret_cast<uintptr_t>(ref);
  if ((at<uint32_t>(r, kFormFlags) & kFlagDisabled) || !has3D(r)) return false;
  if (cast(ref, kTD_TESObjectREFR, kTD_Actor)) return readCorpseUnsafe(r, idOf(r), out);
  readPropUnsafe(r, idOf(r), out);
  return true;
}

// SetPos and SetAngle on every axis that is off: each moves the 3D and its physics body (SetPosAxis
// 0x00522910 hands the node to 0x008DA3B0).
bool placeRefUnsafe(void* ref, const float* pos, const float* rot) {
  const auto r = reinterpret_cast<uintptr_t>(ref);
  const auto setPos = reinterpret_cast<AxisFn>(kSetPosAxis);
  const auto setAngle = reinterpret_cast<AxisFn>(kSetAngleAxis);
  static const char kAxes[3] = {'X', 'Y', 'Z'};
  // The reference's position can lag behind where the physics has its 3D: an axis is off when
  // either one is.
  const auto loaded = at<uintptr_t>(r, kRefLoadedData);
  const auto node = loaded ? at<uintptr_t>(loaded, 0x14) : 0;
  for (int i = 0; i < 3; ++i) {
    bool off = std::fabs(at<float>(r, kRefPos + 4 * i) - pos[i]) > 0.05f;
    if (node) {
      const float drawn = at<float>(node, kNiWorldTranslate + 4 * i);
      off = off || (std::isfinite(drawn) && std::fabs(drawn - pos[i]) > 0.05f);
    }
    if (off) setPos(ref, kAxes[i], pos[i]);
  }
  for (int i = 0; i < 3; ++i) {
    float delta = at<float>(r, kRefRot + 4 * i) - rot[i];
    while (delta > 3.14159265f) delta -= 6.28318531f;
    while (delta < -3.14159265f) delta += 6.28318531f;
    if (std::fabs(delta) > 0.002f) setAngle(ref, kAxes[i], rot[i] * kRadToDeg);
  }
  return true;
}

uint8_t doorOpenStateUnsafe(void* ref) {
  const uint32_t state = reinterpret_cast<GetOpenStateFn>(kGetOpenState)(ref);
  return state <= 4 ? static_cast<uint8_t>(state) : 0;
}

// Cmd_SetOpenState_Execute (0x0052A0F0) without the script argument: activate it with no action
// ref when it rests or moves the other way, then have it load in that pose.
bool setDoorOpenUnsafe(void* ref, bool open) {
  const uint32_t state = reinterpret_cast<GetOpenStateFn>(kGetOpenState)(ref);
  if (state == 0) return false;
  if (open ? state > 2 : state < 3) reinterpret_cast<RefActivateFn>(kRefActivate)(ref, nullptr, 0, 0, 1);
  reinterpret_cast<RefSetStartAnimFn>(kRefSetStartAnim)(ref, reinterpret_cast<const char*>(open ? kStrOpen : kStrClose));
  reinterpret_cast<ExtraListFn>(kExtraClearAnimNote)(reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(ref) + kRefExtraList));
  return true;
}

bool moveRefUnsafe(void* ref, const float* pos, float yaw, float pitch) {
  const auto r = reinterpret_cast<uintptr_t>(ref);
  const auto setPos = reinterpret_cast<AxisFn>(kSetPosAxis);
  const auto setAngle = reinterpret_cast<AxisFn>(kSetAngleAxis);
  static const char kAxes[3] = {'X', 'Y', 'Z'};
  for (int i = 0; i < 3; ++i)
    if (std::fabs(at<float>(r, kRefPos + 4 * i) - pos[i]) > 0.05f) setPos(ref, kAxes[i], pos[i]);

  float deltaZ = at<float>(r, kRefRot + 8) - yaw;
  while (deltaZ > 3.14159265f) deltaZ -= 6.28318531f;
  while (deltaZ < -3.14159265f) deltaZ += 6.28318531f;
  if (std::fabs(deltaZ) > 0.002f) setAngle(ref, 'Z', yaw * kRadToDeg);

  // Clamp pitch so the actor's head/aim pitch stays natural (root matrix ignores pitch on Actors).
  float clampedPitch = pitch;
  if (clampedPitch > 1.2f) clampedPitch = 1.2f;
  if (clampedPitch < -1.2f) clampedPitch = -1.2f;
  if (std::fabs(at<float>(r, kRefRot) - clampedPitch) > 0.01f) setAngle(ref, 'X', clampedPitch * kRadToDeg);
  return true;
}

bool setRefScaleUnsafe(void* ref, float scale) {
  if (!(scale > 0.1f && scale < 5.0f)) return false;
  const auto r = reinterpret_cast<uintptr_t>(ref);
  if (std::fabs(at<float>(r, kRefScale) - scale) < 0.005f) return true;
  reinterpret_cast<RefSetScaleFn>(kRefSetScale)(ref, scale);
  const auto vtbl = *reinterpret_cast<uintptr_t* const*>(ref);
  reinterpret_cast<RefUpdate3DFn>(vtbl[0xC8 / 4])(ref, 1);
  return true;
}

bool freezeUnsafe(void* ref) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  if (!actor) return false;
  reinterpret_cast<ActorBoolFn>(kActorSetRestrained)(actor, true);
  reinterpret_cast<ActorFn>(kActorStopMoving)(actor);
  // Solid and hittable, so enemies fight the remote player; the hit filter turns hits into messages.
  reinterpret_cast<ActorBoolFn>(kActorSetGhost)(actor, false);
  reinterpret_cast<ActorBoolFn>(kActorSetTeammate)(actor, true);
  if (void* fac = reinterpret_cast<LookupFormByIDFn>(kLookupFormByID)(kPlayerFactionId)) {
    reinterpret_cast<ActorAddFactionFn>(kActorAddToFaction)(actor, fac, 0);
  }
  return true;
}

bool unpreparePuppetUnsafe(void* ref) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  if (!actor) return false;
  reinterpret_cast<ActorBoolFn>(kActorSetTeammate)(actor, false);
  return true;
}

bool removeUnsafe(void* ref) {
  const auto r = reinterpret_cast<uintptr_t>(ref);
  if (!(at<uint32_t>(r, kFormFlags) & kFlagDisabled)) reinterpret_cast<DisableRefFn>(kDisableRef)(ref, false);
  double result = 0;
  reinterpret_cast<CmdExecuteFn>(kCmdMarkForDelete)(nullptr, nullptr, ref, nullptr, nullptr, nullptr, &result, nullptr);
  return true;
}

uint32_t refItemCountUnsafe(void* ref, uint32_t formId);
bool removeActorItemUnsafe(void* ref, uint32_t formId, uint32_t count);

// A puppet equips at once. Actor::EquipItem queues the change on a high process until the model
// loads, and a puppet's queue can hold it for minutes: the old weapon stays in its hands, or the
// queued equip lands after our draw and puts the weapon away again.
bool equipItemUnsafe(void* ref, uint32_t itemFormId) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  void* item = reinterpret_cast<LookupFormByIDFn>(kLookupFormByID)(itemFormId);
  if (!actor || !item) return false;
  if (refItemCountUnsafe(actor, itemFormId) == 0) {
    const auto vtbl = *reinterpret_cast<uintptr_t* const*>(actor);
    reinterpret_cast<ActorAddItemFn>(vtbl[0x190 / 4])(actor, item, nullptr, 1);
  }
  reinterpret_cast<ActorEquipFn>(kActorEquipItemNow)(actor, item, 1, nullptr, 1, true, 1);
  return true;
}

// Unequips at once too, and a weapon leaves the puppet's inventory: one weapon on it, the one the
// player holds, so the engine has nothing else to put in its hands.
bool unequipItemUnsafe(void* ref, uint32_t itemFormId) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  void* item = reinterpret_cast<LookupFormByIDFn>(kLookupFormByID)(itemFormId);
  if (!actor || !item) return false;
  reinterpret_cast<ActorEquipFn>(kActorUnequipItemNow)(actor, item, 1, nullptr, 1, false, 1);
  if (at<uint8_t>(reinterpret_cast<uintptr_t>(item), kFormTypeID) == kFormType_Weapon) {
    const uint32_t count = refItemCountUnsafe(actor, itemFormId);
    if (count) removeActorItemUnsafe(actor, itemFormId, count);
  }
  return true;
}

// The weapon the high process holds (its own copy of the entry, proc+0x114) can outlive the item:
// taken off mid-holster, the unequip left it in the hands, and once the item had left the inventory
// no later equip replaced it (2026-12-08: a 10mm stayed after its player took the BB gun). Gives the
// item back for a moment, so the engine can take it off, then takes it away again.
bool dropHeldWeaponUnsafe(void* ref, uint32_t itemFormId) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  void* item = reinterpret_cast<LookupFormByIDFn>(kLookupFormByID)(itemFormId);
  if (!actor || !item || at<uint8_t>(reinterpret_cast<uintptr_t>(item), kFormTypeID) != kFormType_Weapon) return false;
  if (refItemCountUnsafe(actor, itemFormId) == 0) {
    const auto vtbl = *reinterpret_cast<uintptr_t* const*>(actor);
    reinterpret_cast<ActorAddItemFn>(vtbl[0x190 / 4])(actor, item, nullptr, 1);
  }
  reinterpret_cast<ActorEquipFn>(kActorUnequipItemNow)(actor, item, 1, nullptr, 1, false, 1);
  const uint32_t count = refItemCountUnsafe(actor, itemFormId);
  if (count) removeActorItemUnsafe(actor, itemFormId, count);
  return true;
}

// Takes an item out of the inventory without unequipping it first.
bool removeItemUnsafe(void* ref, uint32_t itemFormId) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  if (!actor) return false;
  const uint32_t count = refItemCountUnsafe(actor, itemFormId);
  if (count) removeActorItemUnsafe(actor, itemFormId, count);
  return true;
}

bool actorWeaponOutUnsafe(void* ref) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  return actor && reinterpret_cast<ActorRetBoolFn>(kActorIsWeaponOut)(actor);
}

bool setSneakUnsafe(void* ref, bool sneak) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  if (!actor) return false;
  refAt<uint8_t>(reinterpret_cast<uintptr_t>(actor), kActorForceSneak) = sneak ? 1 : 0;
  return true;
}

bool setAlertUnsafe(void* ref, bool weaponOut) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  if (!actor) return false;
  reinterpret_cast<ActorBoolFn>(kActorSetAlert)(actor, weaponOut);
  const auto proc = at<uintptr_t>(reinterpret_cast<uintptr_t>(actor), kActorProcess);
  if (proc) {
    const auto vtbl = *reinterpret_cast<uintptr_t* const*>(proc);
    reinterpret_cast<ProcessSetWeaponOutFn>(vtbl[0x454 / 4])(reinterpret_cast<void*>(proc), actor, weaponOut);
  }
  return true;
}

void* actorMoverOfUnsafe(void* ref) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  if (!actor) return nullptr;
  return at<void*>(reinterpret_cast<uintptr_t>(actor), kActorMover);
}

void writeActorMoverFlagsUnsafe(void* mover, uint32_t flags) {
  if (!mover) return;
  refAt<uint32_t>(reinterpret_cast<uintptr_t>(mover), kActorMoverFlags) = flags;
}

uint32_t readHudColorUnsafe() { return *reinterpret_cast<const uint32_t*>(kHudColorData); }
uint32_t readPipboyColorUnsafe() { return *reinterpret_cast<const uint32_t*>(kPipboyColorData); }

bool readRefHeadPosUnsafe(void* ref, float* outPos) {
  if (!ref || !outPos) return false;
  void* headName = *reinterpret_cast<void* const*>(kBip01HeadStr);
  if (!headName) return false;
  const auto vtbl = *reinterpret_cast<uintptr_t* const*>(ref);
  void* root = reinterpret_cast<RefGetNiNodeFn>(vtbl[0x1D0 / 4])(ref);
  if (!root) return false;
  void* head = reinterpret_cast<FindNodeByNameFn>(kFindNodeByName)(root, headName);
  if (!head) return false;
  const auto h = reinterpret_cast<uintptr_t>(head);
  const float x = at<float>(h, kNiWorldTranslate);
  const float y = at<float>(h, kNiWorldTranslate + 4);
  const float z = at<float>(h, kNiWorldTranslate + 8);
  if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) return false;
  if (std::fabs(x) < 0.001f && std::fabs(y) < 0.001f && std::fabs(z) < 0.001f) return false;
  outPos[0] = x;
  outPos[1] = y;
  outPos[2] = z;
  return true;
}

bool setActorRestrainedUnsafe(void* ref, bool restrained) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  if (!actor) return false;
  reinterpret_cast<ActorBoolFn>(kActorSetRestrained)(actor, restrained);
  return true;
}

// ——— Combat ———

void* animSequenceForUnsafe(void* ref, uint32_t groupId);

bool isDeadActor(void* actor) {
  const auto vtbl = *reinterpret_cast<uintptr_t* const*>(actor);
  return reinterpret_cast<ActorIsDeadFn>(vtbl[kVtIsDead / 4])(actor, true);
}

float healthPctOfActor(void* actor) {
  const float pct = reinterpret_cast<ActorRetFloatFn>(kActorHealthPct)(actor);
  if (!std::isfinite(pct)) return -1.0f;
  return pct < 0.0f ? 0.0f : (pct > 1.0f ? 1.0f : pct);
}

bool readHealthPoints(void* actor, float& cur, float& max) {
  void* av = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(actor) + kActorAvOwner);
  const auto avVt = *reinterpret_cast<uintptr_t* const*>(av);
  const int32_t m = reinterpret_cast<AvGetIntFn>(avVt[0])(av, kAvHealth);
  cur = reinterpret_cast<AvGetFloatFn>(avVt[3])(av, kAvHealth);
  max = static_cast<float>(m);
  return m > 0 && std::isfinite(cur);
}

bool applyHitUnsafe(void* ref, float health, float fatigue, void* attackerRef) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  if (!actor) return false;
  void* attacker = attackerRef ? cast(attackerRef, kTD_TESObjectREFR, kTD_Actor) : nullptr;
  // The game's own function, not the vtable slot: our hit filter must not see it again.
  return reinterpret_cast<DamageHFFn>(kActorDamageHF)(actor, health, fatigue, attacker);
}

float actorHealthPctUnsafe(void* ref) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  if (!actor) return -1.0f;
  return isDeadActor(actor) ? 0.0f : healthPctOfActor(actor);
}

float playerHealthPctUnsafe() {
  void* player = *reinterpret_cast<void* const*>(kThePlayer);
  if (!player) return -1.0f;
  return isDeadActor(player) ? 0.0f : healthPctOfActor(player);
}

bool setActorHealthPctUnsafe(void* ref, float pct) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  if (!actor || isDeadActor(actor)) return false;
  float cur = 0, max = 0;
  if (!readHealthPoints(actor, cur, max)) return false;
  float target = pct * max;
  if (target < 1.0f) target = 1.0f;
  if (target > max) target = max;
  const float delta = target - cur;
  if (std::fabs(delta) < 0.5f) return true;
  if (delta > 0.0f) {
    reinterpret_cast<ActorRestoreAVFn>(kActorRestoreAV)(actor, kAvHealth, delta);
  } else {
    const auto vtbl = *reinterpret_cast<uintptr_t* const*>(actor);
    reinterpret_cast<ActorModAVFn>(vtbl[kVtModAV / 4])(actor, kAvHealth, delta, nullptr);
  }
  return true;
}

bool readAvFraction(void* actor, uint32_t av, float& cur, float& max) {
  void* owner = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(actor) + kActorAvOwner);
  const auto avVt = *reinterpret_cast<uintptr_t* const*>(owner);
  max = static_cast<float>(reinterpret_cast<AvGetIntFn>(avVt[0])(owner, av));
  cur = reinterpret_cast<AvGetFloatFn>(avVt[3])(owner, av);
  return max > 0.0f && std::isfinite(cur);
}

void readLimbsOfActor(void* actor, uint8_t* out) {
  for (uint32_t i = 0; i < fo3coop::kLimbCount; ++i) {
    float cur = 0, max = 0;
    if (!readAvFraction(actor, kAvLimbFirst + i, cur, max)) {
      out[i] = 255;  // a creature without this limb
      continue;
    }
    const float f = cur / max;
    out[i] = static_cast<uint8_t>(f <= 0.0f ? 0.0f : (f >= 1.0f ? 255.0f : f * 255.0f + 0.5f));
  }
}

bool readLimbsUnsafe(void* ref, float* pct) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  if (!actor) return false;
  for (uint32_t i = 0; i < fo3coop::kLimbCount; ++i) {
    float cur = 0, max = 0;
    pct[i] = readAvFraction(actor, kAvLimbFirst + i, cur, max) ? (std::max)(0.0f, (std::min)(1.0f, cur / max)) : 1.0f;
  }
  return true;
}

// Moves an actor value to a fraction of its max the way the game does: RestoreActorValue up,
// ModActorValue (the damage modifier) down, so crippling and its effects follow on their own.
bool setAvFraction(void* actor, uint32_t av, float pct, float floorPoints, void* attacker) {
  float cur = 0, max = 0;
  if (!readAvFraction(actor, av, cur, max)) return false;
  float target = pct * max;
  if (target < floorPoints) target = floorPoints;
  if (target > max) target = max;
  const float delta = target - cur;
  if (std::fabs(delta) < 0.5f) return true;
  if (delta > 0.0f) {
    reinterpret_cast<ActorRestoreAVFn>(kActorRestoreAV)(actor, av, delta);
  } else {
    const auto vtbl = *reinterpret_cast<uintptr_t* const*>(actor);
    reinterpret_cast<ActorModAVFn>(vtbl[kVtModAV / 4])(actor, av, delta, attacker);
  }
  return true;
}

bool setLimbPctUnsafe(void* ref, uint32_t limb, float pct) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  if (!actor || isDeadActor(actor)) return false;
  return setAvFraction(actor, kAvLimbFirst + limb, pct, 0.0f, nullptr);
}

bool damageLimbUnsafe(void* ref, uint32_t limb, float fraction, void* attackerRef) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  if (!actor || isDeadActor(actor)) return false;
  void* attacker = attackerRef ? cast(attackerRef, kTD_TESObjectREFR, kTD_Actor) : nullptr;
  float cur = 0, max = 0;
  if (!readAvFraction(actor, kAvLimbFirst + limb, cur, max)) return false;
  const auto vtbl = *reinterpret_cast<uintptr_t* const*>(actor);
  reinterpret_cast<ActorModAVFn>(vtbl[kVtModAV / 4])(actor, kAvLimbFirst + limb, -fraction * max, attacker);
  return true;
}

bool actorHealthPointsUnsafe(void* ref, float& cur, float& max) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  if (!actor || isDeadActor(actor)) return false;
  return readHealthPoints(actor, cur, max);
}

bool restoreActorUnsafe(void* ref) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  if (!actor || isDeadActor(actor)) return false;
  setAvFraction(actor, kAvHealth, 1.0f, 1.0f, nullptr);
  for (uint32_t i = 0; i < fo3coop::kLimbCount; ++i) setAvFraction(actor, kAvLimbFirst + i, 1.0f, 0.0f, nullptr);
  return true;
}

bool isPlayerTeammateUnsafe(void* ref) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  return actor && at<uint8_t>(reinterpret_cast<uintptr_t>(actor), kActorTeammate) != 0;
}

bool isActorDeadUnsafe(void* ref) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  return actor && isDeadActor(actor);
}

bool killActorUnsafe(void* ref, void* killerRef) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  if (!actor) return false;
  if (isDeadActor(actor)) return true;
  void* killer = killerRef ? cast(killerRef, kTD_TESObjectREFR, kTD_Actor) : nullptr;
  float cur = 0, max = 0;
  if (!readHealthPoints(actor, cur, max)) cur = 0;
  // ModActorValue below zero: the same path a killing blow takes (Actor::OnHealthDamage kills and
  // credits the attacker), safe from the main thread whatever state the actor is in.
  const auto vtbl = *reinterpret_cast<uintptr_t* const*>(actor);
  reinterpret_cast<ActorModAVFn>(vtbl[kVtModAV / 4])(actor, kAvHealth, -(cur + max + 100.0f), killer);
  return isDeadActor(actor);
}

// ——— Downed players ———

uint32_t lifeStateUnsafe(void* ref) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  return actor ? at<uint32_t>(reinterpret_cast<uintptr_t>(actor), kActorLifeState) : kNoLifeState;
}

// The controls a player who is down loses: moving, looking around, fighting (VATS too), the
// Pip-Boy, activating.
constexpr uint8_t kDownedControls = 0x01 | 0x02 | 0x04 | 0x08 | 0x20;
uint8_t gHeldControls = 0;  // the ones we turned off (main thread)

bool holdPlayerControlsUnsafe(bool on) {
  void* player = *reinterpret_cast<void* const*>(kThePlayer);
  if (!player) return false;
  const uint8_t off = at<uint8_t>(reinterpret_cast<uintptr_t>(player), kPlayerDisabledControls);
  if (on) {
    // Only what is still on: a control a script turned off stays the script's to turn on.
    const uint8_t add = static_cast<uint8_t>(kDownedControls & ~off);
    if (add) reinterpret_cast<PlayerSetControlsFn>(kPlayerSetControls)(player, 1, add);
    gHeldControls = static_cast<uint8_t>(gHeldControls | add);
  } else if (gHeldControls) {
    reinterpret_cast<PlayerSetControlsFn>(kPlayerSetControls)(player, 0, gHeldControls);
    gHeldControls = 0;
  }
  return true;
}

// The player's controls turned off by anyone but us (a script, a scene).
uint8_t controlsOffByOthers(uintptr_t player) {
  return static_cast<uint8_t>(at<uint8_t>(player, kPlayerDisabledControls) & ~gHeldControls);
}

// The down timer and the knocked state live on HighProcess; any other process class has other
// functions in those vtable slots, so the slot must hold the known function.
void* highProcessWith(void* actor, uintptr_t slot, uintptr_t fn) {
  const auto proc = at<uintptr_t>(reinterpret_cast<uintptr_t>(actor), kActorProcess);
  if (!proc) return nullptr;
  const auto vtbl = *reinterpret_cast<const uintptr_t* const*>(proc);
  return vtbl && vtbl[slot / 4] == fn ? reinterpret_cast<void*>(proc) : nullptr;
}

bool setDownTimeOf(void* actor, float seconds) {
  void* proc = highProcessWith(actor, 0xE8, kProcSetDownTimeFn);
  if (!proc) return false;
  reinterpret_cast<ProcSetFloatFn>(kProcSetDownTimeFn)(proc, seconds);
  return true;
}

// Long enough never to run out while the player is down; set again every frame anyway.
constexpr float kPuppetDownSeconds = 3600.0f;

// A puppet falls the way an essential NPC does when a blow would kill it: its base (the puppet's own
// clone, never a game NPC's) made essential, Kill leaves it down (life state 6), and the game knocks
// it over and keeps it on the ground while its down timer runs. Kill does nothing of the kind to a
// restrained actor (5), so the puppet is freed first.
uint32_t holdPuppetDownUnsafe(void* ref, bool knock) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  if (!actor) return kNoLifeState;
  const auto a = reinterpret_cast<uintptr_t>(actor);
  if (at<uint32_t>(a, kActorLifeState) != kLifeEssentialDown && knock) {
    const auto base = at<uintptr_t>(a, kRefBaseForm);
    if (!base || !(at<uint32_t>(base, kFormFlags) & kFlagDontSave)) return kNoLifeState;  // not our clone
    refAt<uint32_t>(base, kNpcBaseFlags) |= kNpcFlagEssential;
    if (at<uint32_t>(a, kActorLifeState) == kLifeRestrained) reinterpret_cast<ActorBoolFn>(kActorSetRestrained)(actor, false);
    reinterpret_cast<ActorKillFn>(kActorKill)(actor, nullptr, 0.0f);
  }
  if (at<uint32_t>(a, kActorLifeState) == kLifeEssentialDown) setDownTimeOf(actor, kPuppetDownSeconds);
  return at<uint32_t>(a, kActorLifeState);
}

// Up: the down timer run out, so the game's next update gets the puppet up (life state 0, health
// above 0, and from the ground with the get-up animation). With `now`, what that update does, for
// a puppet it would not get up (the timer only runs while the actor is knocked over).
bool raisePuppetUnsafe(void* ref, bool now) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  if (!actor || at<uint32_t>(reinterpret_cast<uintptr_t>(actor), kActorLifeState) != kLifeEssentialDown) return false;
  setDownTimeOf(actor, 0.0f);
  if (now) {
    reinterpret_cast<ActorSetLifeStateFn>(kActorSetLifeState)(actor, kLifeAlive);
    reinterpret_cast<ActorFn>(kActorHealthFloor)(actor);
  }
  return true;
}

// HighProcess+0x13C: 0 normal, 1 explode, 2 explode lead-in, 3 knocked out, 4 knock-out lead-in,
// 5 get-up queued, 6 getting up. -1 without a high process.
int knockStateUnsafe(void* ref) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  if (!actor) return -1;
  void* proc = highProcessWith(actor, 0x408, kProcKnockStateFn);
  return proc ? reinterpret_cast<ProcGetIntFn>(kProcKnockStateFn)(proc) : -1;
}

// Its base no longer essential: a puppet that is up is restrained again (freezeActor).
bool unessentialPuppetUnsafe(void* ref) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  if (!actor) return false;
  const auto base = at<uintptr_t>(reinterpret_cast<uintptr_t>(actor), kRefBaseForm);
  if (!base || !(at<uint32_t>(base, kFormFlags) & kFlagDontSave)) return false;
  refAt<uint32_t>(base, kNpcBaseFlags) &= ~kNpcFlagEssential;
  return true;
}

uint32_t actorWeaponInHandUnsafe(void* ref) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  if (!actor) return 0;
  const auto proc = at<uintptr_t>(reinterpret_cast<uintptr_t>(actor), kActorProcess);
  const auto entry = proc ? at<uintptr_t>(proc, kProcWeaponEntry) : 0;
  return entry ? idOf(at<uintptr_t>(entry, 0x08)) : 0;
}

bool isWeaponFormUnsafe(uint32_t formId) {
  const auto form = reinterpret_cast<uintptr_t>(reinterpret_cast<LookupFormByIDFn>(kLookupFormByID)(formId));
  return form && at<uint8_t>(form, kFormTypeID) == kFormType_Weapon;
}

// The models hanging from the skeleton's "Weapon" node (it has no children of its own in
// skeleton.nif): -1 without 3D or node, else how many, the first one's name in `name`.
int weaponModelsUnsafe(void* ref, char* name, size_t cap) {
  if (cap) name[0] = 0;
  void* nodeName = *reinterpret_cast<void* const*>(kWeaponNodeStr);
  if (!ref || !nodeName) return -1;
  const auto vtbl = *reinterpret_cast<uintptr_t* const*>(ref);
  void* root = reinterpret_cast<RefGetNiNodeFn>(vtbl[0x1D0 / 4])(ref);
  if (!root) return -1;
  const auto node = reinterpret_cast<uintptr_t>(reinterpret_cast<FindNodeByNameFn>(kFindNodeByName)(root, nodeName));
  if (!node) return -1;
  const auto children = at<uintptr_t>(node, kNiNodeChildren);
  const uint16_t count = at<uint16_t>(node, kNiNodeChildCount);
  int found = 0;
  for (uint16_t i = 0; children && i < count && i < 64; ++i) {
    const auto child = at<uintptr_t>(children, 4u * i);
    if (!child) continue;
    if (found++ == 0 && cap) {
      const char* childName = at<const char*>(child, kNiObjectName);
      std::snprintf(name, cap, "%s", childName ? childName : "");
    }
  }
  return found;
}

int weaponSlotUnsafe(void* ref, uint16_t& animId);
uint16_t animIdForUnsafe(void* ref, uint32_t groupId);
size_t weaponBoneParentUnsafe(void* ref, char* name, size_t cap);

size_t weaponDiagUnsafe(void* ref, char* buf, size_t cap) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  if (!actor || cap == 0) return 0;
  const auto a = reinterpret_cast<uintptr_t>(actor);
  const auto proc = at<uintptr_t>(a, kActorProcess);
  const bool weaponOut = reinterpret_cast<ActorRetBoolFn>(kActorIsWeaponOut)(actor);
  int n = 0;
  if (!proc) {
    n = std::snprintf(buf, cap, "no process, weaponOut=%d", weaponOut ? 1 : 0);
  } else {
    const auto entry = at<uintptr_t>(proc, kProcWeaponEntry);
    const uint32_t weapon = entry ? idOf(at<uintptr_t>(entry, 0x08)) : 0;
    char model[64];
    const int models = weaponModelsUnsafe(ref, model, sizeof model);
    uint16_t slotId = 0xFFFF;
    const int slotState = weaponSlotUnsafe(ref, slotId);
    char bone[48];
    weaponBoneParentUnsafe(ref, bone, sizeof bone);
    n = std::snprintf(buf, cap,
                      "process vtbl %08X, weapon entry %08X (form %08X), process weaponOut=%u, actor weaponOut=%d, "
                      "weapon node %d model(s)%s%s under %s, weapon slot %04X state %d, aim %04X, reload %04X",
                      at<uint32_t>(proc, 0), static_cast<uint32_t>(entry), weapon, at<uint8_t>(proc, kProcWeaponOut), weaponOut ? 1 : 0,
                      models, models > 0 ? ": " : "", model, bone[0] ? bone : "?", slotId, slotState,
                      animIdForUnsafe(ref, anim::kAim), animIdForUnsafe(ref, anim::kReloadA));
  }
  return n > 0 ? (static_cast<size_t>(n) < cap ? static_cast<size_t>(n) : cap - 1) : 0;
}

bool readMenuCursorUnsafe(float& xFrac, float& yFrac) {
  const auto iface = *reinterpret_cast<const uintptr_t*>(kInterfaceManager);
  if (!iface) return false;
  const int sw = *reinterpret_cast<const int*>(kScreenWidth);
  const int sh = *reinterpret_cast<const int*>(kScreenHeight);
  if (sw < 100 || sh < 100) return false;
  const float px = at<float>(iface, kIfaceCursorPixelX);
  const float py = at<float>(iface, kIfaceCursorPixelY);
  if (!std::isfinite(px) || !std::isfinite(py)) return false;
  xFrac = px / static_cast<float>(sw);
  yFrac = py / static_cast<float>(sh);
  return true;
}

// As AnimData::ApplySequence (0x0045F4A1) picks the slot: the type at +0x08, with 0x14 (death)
// in slot 1 and 0x15 in slot 4. (Up to 0.2.2 this read +0x04, a flag that is 1 for most attacks and
// 0 otherwise, so a draw handed the idle's sequence to the equip action.)
// How AnimData::PlayAnim (0x00461690) starts the group (the table's +0x0C): 0..2 (idles, movement,
// aims, reloads, jams, firing loops) only with flags 1 (at once) or 0 (next, queued at +0x9C); any
// other flags do nothing. 3..9 (draws, holsters, attacks) start at once whatever the flags.
uint32_t animPlayKind(uint32_t groupId) { return groupId < kAnimGroupCount ? at<uint32_t>(kAnimGroupTable, groupId * 0x24 + 0x0C) : 0; }

uint32_t animSequenceType(uint32_t groupId) {
  if (groupId >= kAnimGroupCount) return 0;
  const uint32_t type = at<uint32_t>(kAnimGroupTable, groupId * 0x24 + 8);
  if (type == 0x14) return 1;
  if (type == 0x15) return 4;
  return type < 8 ? type : 0;
}

// What the weapon slot (type 4: aim, draw, holster, attacks, reloads) plays: -1 nothing, else the
// sequence's state; `animId` the anim it plays (group in the low byte).
int weaponSlotUnsafe(void* ref, uint16_t& animId) {
  animId = 0xFFFF;
  if (!cast(ref, kTD_TESObjectREFR, kTD_Actor)) return -1;
  const auto vtbl = *reinterpret_cast<uintptr_t* const*>(ref);
  const auto animData = reinterpret_cast<uintptr_t>(reinterpret_cast<RefGetAnimDataFn>(vtbl[0x1E4 / 4])(ref));
  if (!animData) return -1;
  const auto seq = at<uintptr_t>(animData, kAnimDataSequences + 4 * 4);
  if (!seq) return -1;
  animId = at<uint16_t>(animData, kAnimDataAnimIds + 2 * 4);
  return static_cast<int>(at<uint32_t>(seq, kSequenceState));
}

void* weaponBoneUnsafe(void* ref) {
  void* nodeName = *reinterpret_cast<void* const*>(kWeaponNodeStr);
  if (!ref || !nodeName) return nullptr;
  const auto vtbl = *reinterpret_cast<uintptr_t* const*>(ref);
  void* root = reinterpret_cast<RefGetNiNodeFn>(vtbl[0x1D0 / 4])(ref);
  return root ? reinterpret_cast<FindNodeByNameFn>(kFindNodeByName)(root, nodeName) : nullptr;
}

size_t weaponBoneParentUnsafe(void* ref, char* name, size_t cap) {
  if (cap == 0) return 0;
  name[0] = 0;
  const auto bone = reinterpret_cast<uintptr_t>(weaponBoneUnsafe(ref));
  const auto parent = bone ? at<uintptr_t>(bone, kNiAVParent) : 0;
  const char* parentName = parent ? at<const char*>(parent, kNiObjectName) : nullptr;
  const int n = std::snprintf(name, cap, "%s", parentName ? parentName : "");
  return n > 0 ? (static_cast<size_t>(n) < cap ? static_cast<size_t>(n) : cap - 1) : 0;
}

// The draw or holster the weapon slot plays: the bone it puts the weapon on and when (its "Attach" or
// "Detach" key, seconds in; 0 without one).
bool weaponSlotBoneMoveUnsafe(void* ref, char* bone, size_t cap, float& atSec) {
  atSec = 0.0f;
  if (cap) bone[0] = 0;
  if (!cast(ref, kTD_TESObjectREFR, kTD_Actor) || cap == 0) return false;
  const auto vtbl = *reinterpret_cast<uintptr_t* const*>(ref);
  const auto animData = reinterpret_cast<uintptr_t>(reinterpret_cast<RefGetAnimDataFn>(vtbl[0x1E4 / 4])(ref));
  if (!animData) return false;
  const uint32_t group = at<uint16_t>(animData, kAnimDataAnimIds + 2 * kSeqTypeWeapon) & 0xFFu;
  if (group != anim::kEquip && group != anim::kUnequip && group != anim::kHolster) return false;
  const auto seq = at<uintptr_t>(animData, kAnimDataSequences + 4 * kSeqTypeWeapon);
  const auto animGroup = seq ? at<uintptr_t>(seq, kSequenceAnimGroup) : 0;
  const char* name = animGroup ? at<const char*>(animGroup, kAnimGroupParentBone) : nullptr;
  if (!name || !name[0]) return false;
  std::snprintf(bone, cap, "%s", name);
  const auto keys = at<uintptr_t>(seq, kSequenceTextKeys);
  const uint32_t count = keys ? at<uint32_t>(keys, 0x0C) : 0;
  const auto array = keys ? at<uintptr_t>(keys, 0x10) : 0;
  for (uint32_t i = 0; array && i < count && i < 64; ++i) {
    const char* text = at<const char*>(array, 8 * i + 4);
    const float time = at<float>(array, 8 * i);
    if (text && (_stricmp(text, "Attach") == 0 || _stricmp(text, "Detach") == 0) && time >= 0.0f && time < 10.0f) {
      atSec = time;
      break;
    }
  }
  return true;
}

bool moveWeaponBoneUnsafe(void* ref, const char* boneName) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  if (!actor || !boneName || !boneName[0]) return false;
  const auto vtbl = *reinterpret_cast<uintptr_t* const*>(ref);
  void* root = reinterpret_cast<RefGetNiNodeFn>(vtbl[0x1D0 / 4])(ref);
  void* bone = weaponBoneUnsafe(ref);
  if (!root || !bone) return false;
  using FindByCStrFn = void*(__cdecl*)(void* root, const char* name, bool);
  void* parent = reinterpret_cast<FindByCStrFn>(kFindNodeByCStr)(root, boneName, true);
  if (!parent || parent == bone) return false;
  if (at<void*>(reinterpret_cast<uintptr_t>(bone), kNiAVParent) == parent) return true;
  using AttachChildFn = void(__thiscall*)(void* node, void* child, bool firstFree);
  const auto nodeVtbl = *reinterpret_cast<uintptr_t* const*>(parent);
  reinterpret_cast<AttachChildFn>(nodeVtbl[kVtNiNodeAttachChild / 4])(parent, bone, true);
  reinterpret_cast<void(__thiscall*)(void*)>(kActorWeaponBoneMoved)(actor);
  return at<void*>(reinterpret_cast<uintptr_t>(bone), kNiAVParent) == parent;
}

int sequenceStateOf(uintptr_t seq) { return seq ? static_cast<int>(at<uint32_t>(seq, kSequenceState)) : -1; }

// The state of what the group's slot plays (-1 nothing) and its group (0xFF nothing).
int animSlotStateUnsafe(void* ref, uint32_t slot, uint8_t& group) {
  group = 0xFF;
  if (slot > 7 || !cast(ref, kTD_TESObjectREFR, kTD_Actor)) return -1;
  const auto vtbl = *reinterpret_cast<uintptr_t* const*>(ref);
  const auto animData = reinterpret_cast<uintptr_t>(reinterpret_cast<RefGetAnimDataFn>(vtbl[0x1E4 / 4])(ref));
  if (!animData) return -1;
  const auto seq = at<uintptr_t>(animData, kAnimDataSequences + 4 * slot);
  if (!seq) return -1;
  group = static_cast<uint8_t>(at<uint16_t>(animData, kAnimDataAnimIds + 2 * slot) & 0xFFu);
  return sequenceStateOf(seq);
}

// Plays the group's Up and Down variants (the next two groups, sequence types 5 and 6), as aiming and
// firing up or down blend them in. No anim action: they only shape the weapon slot's pose.
int playAimVariantsUnsafe(void* ref, uint32_t groupId) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  if (!actor || groupId + 2 >= kAnimGroupCount) return 0;
  if (animSequenceType(groupId) != kSeqTypeWeapon || animSequenceType(groupId + 1) != 5 || animSequenceType(groupId + 2) != 6) return 0;
  const auto vtbl = *reinterpret_cast<uintptr_t* const*>(ref);
  void* animData = reinterpret_cast<RefGetAnimDataFn>(vtbl[0x1E4 / 4])(ref);
  if (!animData) return 0;
  int played = 0;
  for (uint32_t g = groupId + 1; g <= groupId + 2; ++g) {
    const uint16_t animId = reinterpret_cast<ActorGetAnimGroupFn>(kActorGetAnimGroup)(actor, g, 0, 0, 0);
    if (animId == 0xFF || (animId & 0xFFu) != g) continue;
    reinterpret_cast<AnimDataPlayFn>(kAnimDataPlayAnim)(animData, animId, 1, -1, -1);
    ++played;
  }
  return played;
}

// What the high process's update does last: hand it the weapon slot and its Up and Down variants,
// then weight them by the pitch.
bool updateAimBlendUnsafe(void* ref) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  if (!actor) return false;
  const auto proc = at<uintptr_t>(reinterpret_cast<uintptr_t>(actor), kActorProcess);
  if (!proc) return false;
  const auto procVtbl = *reinterpret_cast<uintptr_t* const*>(proc);
  if (procVtbl[kVtHighProcAimBlend / 4] != kHighProcAimBlend) return false;  // not a high process
  const auto vtbl = *reinterpret_cast<uintptr_t* const*>(ref);
  const auto animData = reinterpret_cast<uintptr_t>(reinterpret_cast<RefGetAnimDataFn>(vtbl[0x1E4 / 4])(ref));
  if (!animData) return false;
  for (uint32_t i = 0; i < 3; ++i)
    refAt<uintptr_t>(proc, kHighProcAimSeqs + 4 * i) = at<uintptr_t>(animData, kAnimDataSequences + 4 * (kSeqTypeWeapon + i));
  reinterpret_cast<void(__thiscall*)(void*, void*)>(kHighProcAimBlend)(reinterpret_cast<void*>(proc), actor);
  return true;
}

// Fires the weapon in the actor's hands once, as its attack's "Hit" key does: guns only (no melee,
// no grenades or mines). 1 fired, 0 not a gun, -1 not now.
//
// Aimed (RE, Fire 0x004BE1A0): an actor's shot leaves from its projectile node (the actor's virtual
// at +0x20C, 0x004BE309) and flies the way that node's world rotation points (0x008236D0 at
// 0x004BE447: heading atan2(m01, m11), pitch -asin(m21), its Y axis), so the pose decides it, and
// a puppet's pose follows the player's aim only roughly. For the shot the node points along the
// player's look instead (the angles the player's own first-person shot takes, 0x004BE414); the
// animation sets it again on the next update, and it is put back at once anyway.
int fireWeaponUnsafe(void* ref, float pitch, float heading) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  if (!actor) return -1;
  const auto proc = at<uintptr_t>(reinterpret_cast<uintptr_t>(actor), kActorProcess);
  const auto entry = proc ? at<uintptr_t>(proc, kProcWeaponEntry) : 0;
  const auto weapon = entry ? at<uintptr_t>(entry, 0x08) : 0;
  if (!weapon || at<uint8_t>(weapon, 4) != 0x28) return 0;
  const uint8_t type = at<uint8_t>(weapon, kWeaponAnimType);
  if (type < 3 || type > 9) return 0;
  if (reinterpret_cast<bool(__cdecl*)()>(kInTaskThread)()) return -1;
  const auto vtbl = *reinterpret_cast<uintptr_t* const*>(ref);
  const auto node = reinterpret_cast<uintptr_t>(reinterpret_cast<void*(__thiscall*)(void*)>(vtbl[kVtActorProjectileNode / 4])(ref));
  float saved[9];
  const bool aimed = node != 0 && std::isfinite(pitch) && std::isfinite(heading);
  if (aimed) {
    auto* m = reinterpret_cast<float*>(node + kNiWorldRotate);
    std::memcpy(saved, m, sizeof(saved));
    const float sh = std::sin(heading), ch = std::cos(heading), sp = std::sin(pitch), cp = std::cos(pitch);
    // Columns: X to the right, Y the way it fires, Z up (X cross Y).
    const float aim[9] = {ch, sh * cp, sh * sp,   //
                          -sh, ch * cp, ch * sp,  //
                          0.0f, -sp, cp};
    std::memcpy(m, aim, sizeof(aim));
  }
  reinterpret_cast<void(__thiscall*)(void*, void*)>(kWeaponFire)(reinterpret_cast<void*>(weapon), ref);
  if (aimed) std::memcpy(reinterpret_cast<float*>(node + kNiWorldRotate), saved, sizeof(saved));
  return 1;
}

// How long the weapon slot's sequence runs, in seconds (end key minus begin key over its frequency),
// 0 when it plays nothing.
float weaponSlotSecondsUnsafe(void* ref) {
  if (!cast(ref, kTD_TESObjectREFR, kTD_Actor)) return 0.0f;
  const auto vtbl = *reinterpret_cast<uintptr_t* const*>(ref);
  const auto animData = reinterpret_cast<uintptr_t>(reinterpret_cast<RefGetAnimDataFn>(vtbl[0x1E4 / 4])(ref));
  const auto seq = animData ? at<uintptr_t>(animData, kAnimDataSequences + 4 * kSeqTypeWeapon) : 0;
  if (!seq) return 0.0f;
  const float freq = at<float>(seq, 0x28);
  const float span = at<float>(seq, 0x30) - at<float>(seq, 0x2C);
  if (!(span > 0.0f && span < 30.0f)) return 0.0f;
  return freq > 0.05f && freq < 20.0f ? span / freq : span;
}

// The anim the engine would play for the group now (the variant follows the weapon), 0xFFFF none.
uint16_t animIdForUnsafe(void* ref, uint32_t groupId) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  if (!actor) return 0xFFFF;
  const auto vtbl = *reinterpret_cast<uintptr_t* const*>(ref);
  if (!reinterpret_cast<RefGetAnimDataFn>(vtbl[0x1E4 / 4])(ref)) return 0xFFFF;
  return reinterpret_cast<ActorGetAnimGroupFn>(kActorGetAnimGroup)(actor, groupId, 0, 0, 0);
}

void* animSequenceForUnsafe(void* ref, uint32_t groupId) {
  if (!cast(ref, kTD_TESObjectREFR, kTD_Actor)) return nullptr;
  const auto vtbl = *reinterpret_cast<uintptr_t* const*>(ref);
  void* animData = reinterpret_cast<RefGetAnimDataFn>(vtbl[0x1E4 / 4])(ref);
  if (!animData) return nullptr;
  return at<void*>(reinterpret_cast<uintptr_t>(animData), kAnimDataSequences + 4 * animSequenceType(groupId));
}

bool animVariantStaleUnsafe(void* ref, uint32_t groupId, uint16_t& playing, uint16_t& wanted) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  if (!actor) return false;
  const auto vtbl = *reinterpret_cast<uintptr_t* const*>(ref);
  void* animData = reinterpret_cast<RefGetAnimDataFn>(vtbl[0x1E4 / 4])(ref);
  if (!animData) return false;
  wanted = reinterpret_cast<ActorGetAnimGroupFn>(kActorGetAnimGroup)(actor, groupId, 0, 0, 0);
  playing = at<uint16_t>(reinterpret_cast<uintptr_t>(animData), kAnimDataAnimIds + 2 * animSequenceType(groupId));
  if (wanted == 0xFF || (wanted & 0xFFu) != groupId || (playing & 0xFFu) != groupId) return false;  // not ours to judge
  return playing != wanted;
}

bool playAnimGroupUnsafe(void* ref, uint32_t groupId, uint32_t flags) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  if (!actor) return false;
  const auto vtbl = *reinterpret_cast<uintptr_t* const*>(ref);
  void* animData = reinterpret_cast<RefGetAnimDataFn>(vtbl[0x1E4 / 4])(ref);
  if (!animData) return false;
  const uint16_t animId = reinterpret_cast<ActorGetAnimGroupFn>(kActorGetAnimGroup)(actor, groupId, 0, 0, 0);
  if (animId == 0xFF) return false;
  // Kinds 0..2 (idle, movement, aims, reloads, jams, talking) ignore flags == 2 inside
  // AnimData::PlayAnim (0x00461690 -> 0x46170B): start them at once with flags = 1.
  if (flags == 2 && animPlayKind(groupId) <= 2) flags = 1;
  reinterpret_cast<AnimDataPlayFn>(kAnimDataPlayAnim)(animData, animId, flags, -1, -1);
  if (groupId == anim::kEquip || groupId == anim::kUnequip) {
    // Drawing or holstering: the weapon sequence, under the engine's own equip/unequip action.
    void* weaponAnim = at<void*>(reinterpret_cast<uintptr_t>(animData), kAnimDataSequences + 4 * animSequenceType(groupId));
    reinterpret_cast<ActorSetAnimActionFn>(kActorSetAnimAction)(actor, groupId == anim::kEquip ? 0 : 1, weaponAnim);
  } else if (groupId != 0) {
    // The scripted-animation action on the sequence just started: movement (0xE4) for walking,
    // the weapon's (0xF0) for firing or reloading.
    void* curAnim = at<void*>(reinterpret_cast<uintptr_t>(animData), kAnimDataSequences + 4 * animSequenceType(groupId));
    reinterpret_cast<ActorSetAnimActionFn>(kActorSetAnimAction)(actor, 0x0E, curAnim);
  } else {
    if (reinterpret_cast<ActorGetAnimActionFn>(kActorGetAnimAction)(actor) == 0x0E) {
      reinterpret_cast<ActorSetAnimActionFn>(kActorSetAnimAction)(actor, -1, nullptr);
    }
  }
  return true;
}

bool actorLookAtUnsafe(void* ref, void* targetRef) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  if (!actor || !targetRef) return false;
  const auto proc = at<uintptr_t>(reinterpret_cast<uintptr_t>(actor), kActorProcess);
  if (!proc) return false;
  const auto vtbl = *reinterpret_cast<uintptr_t* const*>(proc);
  reinterpret_cast<ProcessPtrArgFn>(vtbl[0x624 / 4])(reinterpret_cast<void*>(proc), targetRef);
  reinterpret_cast<ExtraSetLookFn>(kExtraSetLookTarget)(reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(actor) + kRefExtraList), targetRef);
  return true;
}

bool actorStopLookUnsafe(void* ref) {
  void* actor = cast(ref, kTD_TESObjectREFR, kTD_Actor);
  if (!actor) return false;
  reinterpret_cast<ExtraSetLookFn>(kExtraSetLookTarget)(reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(actor) + kRefExtraList), nullptr);
  const auto proc = at<uintptr_t>(reinterpret_cast<uintptr_t>(actor), kActorProcess);
  if (!proc) return true;
  const auto vtbl = *reinterpret_cast<uintptr_t* const*>(proc);
  reinterpret_cast<ProcessU32ArgFn>(vtbl[0x640 / 4])(reinterpret_cast<void*>(proc), 1);
  reinterpret_cast<ActorFn>(kActorClearLook)(actor);
  reinterpret_cast<ProcessU32ArgFn>(vtbl[0x794 / 4])(reinterpret_cast<void*>(proc), 0);
  return true;
}

size_t refsInPlayerCellUnsafe(uint32_t baseFormId, uint32_t* refIds, size_t capacity) {
  const auto player = *reinterpret_cast<const uintptr_t*>(kThePlayer);
  if (!player) return 0;
  const auto cell = at<uintptr_t>(player, kRefParentCell);
  if (!cell) return 0;
  size_t found = 0;
  for (uintptr_t node = cell + kCellObjectList; node; node = at<uintptr_t>(node, 4)) {
    const auto ref = at<uintptr_t>(node, 0);
    if (!ref) continue;
    if (idOf(at<uintptr_t>(ref, kRefBaseForm)) != baseFormId) continue;
    if (found < capacity) refIds[found] = idOf(ref);
    ++found;
  }
  return found;
}

bool worldToScreenUnsafe(const float* worldPos, float& normX, float& normY) {
  const auto sg = *reinterpret_cast<const uintptr_t*>(kWorldSceneGraph);
  if (!sg) return false;
  const auto cam = at<uintptr_t>(sg, kSceneGraphCamera);
  if (!cam) return false;

  const auto* m = reinterpret_cast<const float*>(cam + kNiCamWorldToCam);
  const float x = worldPos[0];
  const float y = worldPos[1];
  const float z = worldPos[2];

  const float w = m[12] * x + m[13] * y + m[14] * z + m[15];
  if (!(w > 1e-4f)) return false;

  float ndcX = (m[0] * x + m[1] * y + m[2] * z + m[3]) / w;
  float ndcY = (m[4] * x + m[5] * y + m[6] * z + m[7]) / w;

  // Main::DrawFirstPersonGeometry (0x006E6A40 -> 0x006E71BD) leaves g_worldSceneGraph->camera
  // set to PlayerCharacter::f1stPersonFOV (+0x5D4, default 55 deg) right before Do_EndFrame.
  // SceneGraph::SetCameraFOV (0x00AAEAF0) sets frustum.top = 0.75 * tan(fov / 2) and scales both
  // X and Y frustum bounds linearly with tan(fov / 2), so rescaling NDC by curTop / worldTop
  // recovers the exact 3D world projection without touching game camera state.
  if (*reinterpret_cast<const uint32_t*>(kVatsCameraMode) != 4u) {
    const auto player = *reinterpret_cast<const uintptr_t*>(kThePlayer);
    if (player) {
      const float worldFov = at<float>(player, kPlayerWorldFov);
      const float curTop = at<float>(cam, kNiCamFrustumTop);
      if (worldFov >= 15.0f && worldFov <= 150.0f && curTop > 0.05f && curTop < 10.0f) {
        const float worldTop = 0.75f * std::tan(worldFov * 0.5f * kDegToRad);
        if (worldTop > 0.05f) {
          const float fovScale = curTop / worldTop;
          ndcX *= fovScale;
          ndcY *= fovScale;
        }
      }
    }
  }

  if (!std::isfinite(ndcX) || !std::isfinite(ndcY)) return false;
  if (ndcX < -1.0f || ndcX > 1.0f || ndcY < -1.0f || ndcY > 1.0f) return false;
  normX = 0.5f + 0.5f * ndcX;
  normY = 0.5f + 0.5f * ndcY;
  return true;
}

void* getD3D9DeviceUnsafe() {
  const auto renderer = *reinterpret_cast<const uintptr_t*>(kNiRenderer);
  if (!renderer) return nullptr;
  return at<void*>(renderer, kRendererD3D9Device);
}

bool readHudCompassRectUnsafe(float& xFrac, float& yFrac, float& wFrac, float& hFrac) {
  if (*reinterpret_cast<const uintptr_t*>(kDialogMenu) != 0) return false;
  const auto iface = *reinterpret_cast<const uintptr_t*>(kInterfaceManager);
  const auto hud = *reinterpret_cast<const uintptr_t*>(kHudMainMenu);
  if (!iface || !hud) return false;
  void* root = at<void*>(iface, kIfaceMenuRoot);
  void* hp = at<void*>(hud, kHudTileHitPoints);
  if (!root || !hp) return false;
  const auto getF = reinterpret_cast<TileGetFloatFn>(kTileGetFloat);
  if (getF(hp, kTileVisible) <= 0.0f) return false;
  const float hudW = getF(root, kTileWidth);
  const float hudH = getF(root, kTileHeight);
  if (!(hudW > 100.0f && hudH > 100.0f)) return false;
  const float hpX = getF(hp, kTileX);
  const float hpY = getF(hp, kTileY);
  // HUDTemplates.xml: compass_window sits inside HitPoints at x=20, y=65, w=345, h=64.
  xFrac = (hpX + 20.0f) / hudW;
  yFrac = (hpY + 65.0f) / hudH;
  wFrac = 345.0f / hudW;
  hFrac = 64.0f / hudH;
  return true;
}

bool menuVisibleUnsafe(uint32_t menuType) {
  if (menuType < kMenuMin || menuType - kMenuMin >= 0x3C) return false;
  return reinterpret_cast<const uint8_t*>(kMenuVisArray)[menuType - kMenuMin] != 0;
}

bool isPipBoyOpenUnsafe() {
  const auto iface = *reinterpret_cast<const uintptr_t*>(kInterfaceManager);
  if (!iface) return false;
  const auto pip = at<uintptr_t>(iface, kIfacePipboyMgr);
  if (!pip || at<uint8_t>(pip, kPipboyIsOpen) == 0) return false;
  return menuVisibleUnsafe(kMenuStats) || menuVisibleUnsafe(kMenuInventory) || menuVisibleUnsafe(kMenuMap);
}

bool isAnyMenuOpenUnsafe();

UiDiagState readUiDiagUnsafe() {
  UiDiagState d;
  const auto player = *reinterpret_cast<const uintptr_t*>(kThePlayer);
  if (player) d.disabledControls = at<uint8_t>(player, kPlayerDisabledControls);
  const auto iface = *reinterpret_cast<const uintptr_t*>(kInterfaceManager);
  if (iface) {
    d.menuMode = at<uint32_t>(iface, kIfaceMenuMode);
    d.pipboyState = at<uint32_t>(iface, kIfacePipboyState);
    const auto pip = at<uintptr_t>(iface, kIfacePipboyMgr);
    if (pip) d.pipboyIsOpen = at<uint8_t>(pip, kPipboyIsOpen);
  }
  d.pipboyMenuVis = menuVisibleUnsafe(kMenuStats) || menuVisibleUnsafe(kMenuInventory) || menuVisibleUnsafe(kMenuMap);
  d.anyMenuOpen = isAnyMenuOpenUnsafe();
  return d;
}

bool isAtMainMenuUnsafe() {
  const auto sm = *reinterpret_cast<const uintptr_t*>(kStartMenu);
  return sm != 0 && (at<uint32_t>(sm, kStartMenuFlags) & 1u) == 0;
}

bool isLoadingMenuOpenUnsafe() { return menuVisibleUnsafe(kMenuLoading); }

bool readDisplayMenuRectUnsafe(float& xFrac, float& yFrac, float& wFrac, float& hFrac) {
  if (!menuVisibleUnsafe(kMenuStart)) return false;
  if (*reinterpret_cast<const uintptr_t*>(kStartMenu) == 0) return false;
  const auto iface = *reinterpret_cast<const uintptr_t*>(kInterfaceManager);
  if (!iface) return false;
  void* root = at<void*>(iface, kIfaceMenuRoot);
  void* startTile = reinterpret_cast<GetTileMenuFn>(kGetTileMenu)(kMenuStart);
  if (!root || !startTile) return false;
  const auto findChild = reinterpret_cast<FindTileChildFn>(kFindTileChild);
  const auto getF = reinterpret_cast<TileGetFloatFn>(kTileGetFloat);
  // options_brightness_gradient is unique to StartMenu -> Settings -> Display.
  void* bright = findChild(startTile, "options_brightness_gradient");
  void* opts = findChild(startTile, "options_container");
  if (!bright || !opts) return false;
  if (getF(bright, kTileVisible) <= 0.0f || getF(opts, kTileVisible) <= 0.0f) return false;
  const float hudW = getF(root, kTileWidth);
  const float hudH = getF(root, kTileHeight);
  if (!(hudW > 100.0f && hudH > 100.0f)) return false;
  xFrac = getF(opts, kTileX) / hudW;
  yFrac = getF(opts, kTileY) / hudH;
  wFrac = getF(opts, kTileWidth) / hudW;
  hFrac = getF(opts, kTileHeight) / hudH;
  return true;
}

bool teleportPlayerToUnsafe(uint32_t worldspaceId, uint32_t cellId, const float* pos, float yaw) {
  void* player = *reinterpret_cast<void* const*>(kThePlayer);
  if (!player) return false;
  if ((controlsOffByOthers(reinterpret_cast<uintptr_t>(player)) & kDisableMovementBit) != 0) return false;

  // Offset slightly behind the teammate so the two players do not overlap on arrival.
  float dstPos[3] = {
      pos[0] - std::sin(yaw) * 48.0f,
      pos[1] - std::cos(yaw) * 48.0f,
      pos[2] + 4.0f,
  };

  // Always route through PlayerCharacter::QueueTeleport (same path as vanilla MoveTo / MapMenu
  // fast travel) once the Pip-Boy has already closed cleanly — never call CloseAllMenus here.
  const auto lookup = reinterpret_cast<LookupFormByIDFn>(kLookupFormByID);
  void* wsPtr = worldspaceId ? lookup(worldspaceId) : nullptr;
  void* cellPtr = (!wsPtr && cellId) ? lookup(cellId) : nullptr;
  if (!wsPtr && !cellPtr) return false;

  void* req = reinterpret_cast<GameHeapAllocFn>(kGameHeapAlloc)(reinterpret_cast<void*>(kGameHeap), 0x34);
  if (!req) return false;
  reinterpret_cast<TeleportReqCtorFn>(kTeleportReqCtor)(req);
  const auto r = reinterpret_cast<uintptr_t>(req);
  refAt<void*>(r, 0x00) = wsPtr;
  refAt<void*>(r, 0x04) = cellPtr;
  refAt<float>(r, 0x08) = dstPos[0];
  refAt<float>(r, 0x0C) = dstPos[1];
  refAt<float>(r, 0x10) = dstPos[2];
  refAt<float>(r, 0x14) = 0.0f;
  refAt<float>(r, 0x1C) = yaw;
  refAt<uint8_t>(r, 0x20) = 1;
  refAt<void*>(r, 0x2C) = nullptr;

  reinterpret_cast<QueueTeleportFn>(kPlayerQueueTeleport)(player, req);
  return true;
}

uint16_t getQuestStageUnsafe(uint32_t questId) {
  void* q = reinterpret_cast<LookupFormByIDFn>(kLookupFormByID)(questId);
  if (!q || at<uint8_t>(reinterpret_cast<uintptr_t>(q), kFormTypeID) != kFormType_Quest) return 0;
  return at<uint8_t>(reinterpret_cast<uintptr_t>(q), kQuestCurrentStage);
}

bool setQuestRunningUnsafe(uint32_t questId, bool running) {
  void* q = reinterpret_cast<LookupFormByIDFn>(kLookupFormByID)(questId);
  if (!q || at<uint8_t>(reinterpret_cast<uintptr_t>(q), kFormTypeID) != kFormType_Quest) return false;
  const bool cur = (at<uint8_t>(reinterpret_cast<uintptr_t>(q), kQuestFlags) & 1u) != 0;
  if (cur == running) return true;
  reinterpret_cast<QuestBoolFn>(kQuestSetRunning)(q, running);
  return true;
}

bool setQuestStageUnsafe(uint32_t questId, uint16_t stage) {
  void* q = reinterpret_cast<LookupFormByIDFn>(kLookupFormByID)(questId);
  if (!q || at<uint8_t>(reinterpret_cast<uintptr_t>(q), kFormTypeID) != kFormType_Quest) return false;
  // Never re-apply a stage at or below currentStage: SetStage re-runs result scripts every call.
  if (stage <= at<uint8_t>(reinterpret_cast<uintptr_t>(q), kQuestCurrentStage)) return false;
  return reinterpret_cast<QuestSetStageFn>(kQuestSetStage)(q, stage);
}

bool setQuestCompletedUnsafe(uint32_t questId, bool completed) {
  void* q = reinterpret_cast<LookupFormByIDFn>(kLookupFormByID)(questId);
  if (!q || at<uint8_t>(reinterpret_cast<uintptr_t>(q), kFormTypeID) != kFormType_Quest) return false;
  const bool cur = (at<uint8_t>(reinterpret_cast<uintptr_t>(q), kQuestFlags) & 2u) != 0;
  if (cur == completed) return true;
  reinterpret_cast<QuestBoolFn>(kQuestSetCompleted)(q, completed);
  return true;
}

bool setQuestObjectiveUnsafe(uint32_t questId, uint32_t index, uint8_t op, bool value) {
  void* q = reinterpret_cast<LookupFormByIDFn>(kLookupFormByID)(questId);
  if (!q || at<uint8_t>(reinterpret_cast<uintptr_t>(q), kFormTypeID) != kFormType_Quest) return false;
  void* obj = reinterpret_cast<QuestGetObjFn>(kQuestGetObjective)(q, index);
  if (!obj) return false;
  const uint32_t cur = at<uint32_t>(reinterpret_cast<uintptr_t>(obj), kObjectiveStatus);
  uint32_t next = cur;
  if (op == static_cast<uint8_t>(fo3coop::QuestObjectiveOp::Displayed)) {
    next = value ? (cur | 1u) : 0u;
  } else {
    next = value ? ((cur & 1u) | 2u) : (cur & 1u);
  }
  if (next == cur) return true;
  reinterpret_cast<ObjSetStatusFn>(kObjectiveSetStatus)(obj, next);
  return true;
}

uint32_t activeDialogNpcUnsafe() {
  const auto dlg = *reinterpret_cast<const uintptr_t*>(kDialogMenu);
  if (!dlg) return 0;
  return idOf(at<uintptr_t>(dlg, kDialogSpeaker));
}

bool closeDialogMenuUnsafe() {
  const auto dlg = *reinterpret_cast<const uintptr_t*>(kDialogMenu);
  if (!dlg) return false;
  reinterpret_cast<DialogCloseFn>(kDialogMenuClose)();
  refAt<uint32_t>(dlg, kDialogStage) = 4;
  return true;
}

bool isInCutsceneUnsafe() {
  const auto player = *reinterpret_cast<const uintptr_t*>(kThePlayer);
  if (!player) return false;
  return (controlsOffByOthers(player) & kDisableMovementBit) != 0;
}

bool isAnyMenuOpenUnsafe() {
  if (*reinterpret_cast<const uintptr_t*>(kBarterMenu) != 0) return true;
  if (*reinterpret_cast<const uintptr_t*>(kDialogMenu) != 0) return true;
  if (*reinterpret_cast<const uintptr_t*>(kStartMenu) != 0) return true;
  const auto* vis = reinterpret_cast<const uint8_t*>(kMenuVisArray);
  // Check modal menus (Message=0x3E9, Inventory=0x3EA, Stats=0x3EB, Loading=0x3EF, Container=0x3F0,
  // SleepWait=0x3F4, Start=0x3F5, Map=0x3FF, Barter=0x41D). Skip HUD (0x3EC).
  static constexpr uint32_t kModalMenus[] = {0x3E9, 0x3EA, 0x3EB, 0x3EF, 0x3F0, 0x3F4, 0x3F5, 0x3FF, 0x41D};
  for (uint32_t m : kModalMenus) {
    if (m >= kMenuMin && m < kMenuMin + 0x3C && vis[m - kMenuMin] != 0) return true;
  }
  return false;
}

bool isBarterMenuOpenUnsafe() { return *reinterpret_cast<const uintptr_t*>(kBarterMenu) != 0; }

bool openBarterMenuUnsafe(void* vendorRef) {
  if (!vendorRef) return false;
  reinterpret_cast<OpenBarterMenuFn>(kOpenBarterMenu)(vendorRef, 0);
  return true;
}

bool showMessageBoxUnsafe(const char* body, const char* title, void(__cdecl* cb)(), const char* b0, const char* b1, const char* b2,
                          const char* b3, const char* b4) {
  if (!body || !b0) return false;
  const auto fn = reinterpret_cast<ShowMessageBoxFn>(kShowMessageBox);
  const char* t = title ? title : "";
  if (b4) return fn(body, 0, t, cb, 0, 0x17, b0, b1, b2, b3, b4, nullptr);
  if (b3) return fn(body, 0, t, cb, 0, 0x17, b0, b1, b2, b3, nullptr);
  if (b2) return fn(body, 0, t, cb, 0, 0x17, b0, b1, b2, nullptr);
  if (b1) return fn(body, 0, t, cb, 0, 0x17, b0, b1, nullptr);
  return fn(body, 0, t, cb, 0, 0x17, b0, nullptr);
}

int8_t getMessageBoxResultUnsafe() { return reinterpret_cast<GetMsgBoxResultFn>(kGetMsgBoxResult)(); }

size_t formNameUnsafe(uint32_t formId, char* buf, size_t cap) {
  if (!formId || !buf || cap == 0) return 0;
  buf[0] = '\0';
  void* form = reinterpret_cast<LookupFormByIDFn>(kLookupFormByID)(formId);
  if (!form) return 0;
  const char* s = reinterpret_cast<GetFormFullNameFn>(kGetFormFullName)(form);
  if (!s || !s[0]) return 0;
  size_t n = std::strlen(s);
  if (n >= cap) n = cap - 1;
  std::memcpy(buf, s, n);
  buf[n] = '\0';
  return n;
}

bool isTradableFormType(uint8_t ft) {
  return ft == kFormType_Armor || ft == kFormType_Book || ft == kFormType_Clothing || ft == kFormType_Ingredient ||
         ft == kFormType_Misc || ft == kFormType_Weapon || ft == kFormType_Ammo || ft == kFormType_Alchemy;
}

struct RawInvItem {
  uint32_t formId = 0;
  uint32_t count = 0;
};

struct RawInventory {
  RawInvItem items[256] = {};
  size_t count = 0;
  int32_t caps = 0;
};

bool readPlayerInventoryUnsafe(RawInventory& out, bool includeEquipped) {
  const auto player = *reinterpret_cast<const uintptr_t*>(kThePlayer);
  if (!player) return false;
  out.count = 0;
  out.caps = 0;
  void* contData = reinterpret_cast<GetExtraContFn>(kGetExtraContChanges)(reinterpret_cast<void*>(player + kRefExtraList));
  if (!contData) return true;
  const auto objList = at<uintptr_t>(reinterpret_cast<uintptr_t>(contData), 0x00);
  size_t visited = 0;
  for (uintptr_t node = objList; node && visited < 2048; node = at<uintptr_t>(node, 4), ++visited) {
    const auto entry = at<uintptr_t>(node, 0);
    if (!entry) continue;
    const auto extendList = at<uintptr_t>(entry, 0x00);
    const int32_t delta = at<int32_t>(entry, 0x04);
    const auto form = at<uintptr_t>(entry, 0x08);
    if (!form || delta <= 0) continue;
    const uint32_t fid = idOf(form);
    if (fid == kCapsFormId) {
      out.caps += delta;
      continue;
    }
    if (at<uint32_t>(form, kFormFlags) & kFlagQuestItem) continue;
    const uint8_t ft = at<uint8_t>(form, kFormTypeID);
    if (!isTradableFormType(ft)) continue;
    // Skip worn items when exporting tradable inventory for another player (so armor/weapons stay on).
    if (!includeEquipped && extendList) {
      bool worn = false;
      for (uintptr_t xn = extendList; xn; xn = at<uintptr_t>(xn, 4)) {
        const auto xList = at<uintptr_t>(xn, 0);
        if (extraListHasType(xList, kExtraWorn) || extraListHasType(xList, kExtraWornLeft)) {
          worn = true;
          break;
        }
      }
      if (worn) continue;
    }
    if (out.count < 256) {
      out.items[out.count++] = {fid, static_cast<uint32_t>(delta)};
    }
  }
  return true;
}

uint32_t getPlayerItemCountUnsafe(uint32_t formId) {
  return refItemCountUnsafe(*reinterpret_cast<void* const*>(kThePlayer), formId);
}

uint32_t refItemCountUnsafe(void* ref, uint32_t formId) {
  const auto r = reinterpret_cast<uintptr_t>(ref);
  if (!r || !formId) return 0;
  void* contData = reinterpret_cast<GetExtraContFn>(kGetExtraContChanges)(reinterpret_cast<void*>(r + kRefExtraList));
  if (!contData) return 0;
  const auto objList = at<uintptr_t>(reinterpret_cast<uintptr_t>(contData), 0x00);
  int32_t total = 0;
  size_t visited = 0;
  for (uintptr_t node = objList; node && visited < 2048; node = at<uintptr_t>(node, 4), ++visited) {
    const auto entry = at<uintptr_t>(node, 0);
    if (!entry) continue;
    const auto form = at<uintptr_t>(entry, 0x08);
    if (form && idOf(form) == formId) total += at<int32_t>(entry, 0x04);
  }
  return total > 0 ? static_cast<uint32_t>(total) : 0u;
}

bool addActorItemUnsafe(void* ref, uint32_t formId, uint32_t count) {
  if (!ref || !formId || count == 0) return false;
  void* item = reinterpret_cast<LookupFormByIDFn>(kLookupFormByID)(formId);
  if (!item) return false;
  const auto vtbl = *reinterpret_cast<uintptr_t* const*>(ref);
  reinterpret_cast<ActorAddItemFn>(vtbl[0x190 / 4])(ref, item, nullptr, count);
  return true;
}

bool removeActorItemUnsafe(void* ref, uint32_t formId, uint32_t count) {
  if (!ref || !formId || count == 0) return false;
  void* item = reinterpret_cast<LookupFormByIDFn>(kLookupFormByID)(formId);
  if (!item) return false;
  const auto vtbl = *reinterpret_cast<uintptr_t* const*>(ref);
  reinterpret_cast<ActorRemoveItemFn>(vtbl[0x17C / 4])(ref, item, nullptr, count, 0, 0, nullptr, nullptr, nullptr, 1, 0);
  return true;
}

bool addPlayerItemUnsafe(uint32_t formId, uint32_t count) {
  void* player = *reinterpret_cast<void* const*>(kThePlayer);
  return addActorItemUnsafe(player, formId, count);
}

bool removePlayerItemUnsafe(uint32_t formId, uint32_t count) {
  void* player = *reinterpret_cast<void* const*>(kThePlayer);
  return removeActorItemUnsafe(player, formId, count);
}

bool clearNonEquippedItemsUnsafe(void* ref) {
  if (!ref) return false;
  const auto r = reinterpret_cast<uintptr_t>(ref);
  void* contData = reinterpret_cast<GetExtraContFn>(kGetExtraContChanges)(reinterpret_cast<void*>(r + kRefExtraList));
  if (!contData) return true;
  RawInvItem toRemove[256] = {};
  size_t removeCount = 0;
  const auto objList = at<uintptr_t>(reinterpret_cast<uintptr_t>(contData), 0x00);
  size_t visited = 0;
  for (uintptr_t node = objList; node && visited < 2048; node = at<uintptr_t>(node, 4), ++visited) {
    const auto entry = at<uintptr_t>(node, 0);
    if (!entry) continue;
    const auto extendList = at<uintptr_t>(entry, 0x00);
    const int32_t delta = at<int32_t>(entry, 0x04);
    const auto form = at<uintptr_t>(entry, 0x08);
    if (!form || delta <= 0) continue;
    bool worn = false;
    for (uintptr_t xn = extendList; xn; xn = at<uintptr_t>(xn, 4)) {
      const auto xList = at<uintptr_t>(xn, 0);
      if (extraListHasType(xList, kExtraWorn) || extraListHasType(xList, kExtraWornLeft)) {
        worn = true;
        break;
      }
    }
    if (!worn && removeCount < 256) toRemove[removeCount++] = {idOf(form), static_cast<uint32_t>(delta)};
  }
  for (size_t i = 0; i < removeCount; ++i) removeActorItemUnsafe(ref, toRemove[i].formId, toRemove[i].count);
  return true;
}

bool restorePlayerHealthUnsafe(float amount) {
  void* player = *reinterpret_cast<void* const*>(kThePlayer);
  if (!player || !(amount > 0.0f)) return false;
  reinterpret_cast<ActorRestoreAVFn>(kActorRestoreAV)(player, kAvHealth, amount);
  return true;
}

#define GUARDED(expr, fallback)            \
  __try {                                  \
    return expr;                           \
  } __except (EXCEPTION_EXECUTE_HANDLER) { \
    return fallback;                       \
  }

bool readPlayerGuarded(PlayerSnapshot& out) { GUARDED(readPlayerUnsafe(out), false) }
bool readPlayerLookGuarded(RawLook& out) { GUARDED(readPlayerLookUnsafe(out), false) }
void* findRefGuarded(uint32_t id) { GUARDED(findRefUnsafe(id), nullptr) }
uint32_t spawnGuarded(uint32_t base) { GUARDED(spawnUnsafe(base), 0u) }
uint32_t cloneNpcBaseGuarded(uint32_t tmpl) { GUARDED(cloneNpcBaseUnsafe(tmpl), 0u) }
bool applyNpcNameGuarded(uint32_t id, const char* name) { GUARDED(applyNpcNameUnsafe(id, name), false) }
bool applyNpcAppearanceGuarded(uint32_t id, const RawLook& look, const char* name) { GUARDED(applyNpcAppearanceUnsafe(id, look, name), false) }
bool readRefGuarded(void* ref, RefState& out) { GUARDED(readRefUnsafe(ref, out), false) }
size_t refNameGuarded(void* ref, char* buf, size_t cap) { GUARDED(refNameUnsafe(ref, buf, cap), size_t{0}) }
bool moveRefGuarded(void* ref, const float* pos, float yaw, float pitch) { GUARDED(moveRefUnsafe(ref, pos, yaw, pitch), false) }
bool setRefScaleGuarded(void* ref, float s) { GUARDED(setRefScaleUnsafe(ref, s), false) }
bool freezeGuarded(void* ref) { GUARDED(freezeUnsafe(ref), false) }
bool unpreparePuppetGuarded(void* ref) { GUARDED(unpreparePuppetUnsafe(ref), false) }
bool removeGuarded(void* ref) { GUARDED(removeUnsafe(ref), false) }
bool equipItemGuarded(void* ref, uint32_t item) { GUARDED(equipItemUnsafe(ref, item), false) }
bool unequipItemGuarded(void* ref, uint32_t item) { GUARDED(unequipItemUnsafe(ref, item), false) }
bool dropHeldWeaponGuarded(void* ref, uint32_t item) { GUARDED(dropHeldWeaponUnsafe(ref, item), false) }
bool removeItemGuarded(void* ref, uint32_t item) { GUARDED(removeItemUnsafe(ref, item), false) }
bool setSneakGuarded(void* ref, bool s) { GUARDED(setSneakUnsafe(ref, s), false) }
bool setAlertGuarded(void* ref, bool w) { GUARDED(setAlertUnsafe(ref, w), false) }
void* actorMoverOfGuarded(void* ref) { GUARDED(actorMoverOfUnsafe(ref), nullptr) }
void writeActorMoverFlagsGuarded(void* mover, uint32_t flags) {
  __try {
    writeActorMoverFlagsUnsafe(mover, flags);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
  }
}
uint32_t readHudColorGuarded() { GUARDED(readHudColorUnsafe(), 0u) }
uint32_t readPipboyColorGuarded() { GUARDED(readPipboyColorUnsafe(), 0u) }
bool readRefHeadPosGuarded(void* ref, float* outPos) { GUARDED(readRefHeadPosUnsafe(ref, outPos), false) }
bool setActorRestrainedGuarded(void* ref, bool r) { GUARDED(setActorRestrainedUnsafe(ref, r), false) }
bool readMenuCursorGuarded(float& x, float& y) { GUARDED(readMenuCursorUnsafe(x, y), false) }
bool applyHitGuarded(void* ref, float h, float f, void* attacker) { GUARDED(applyHitUnsafe(ref, h, f, attacker), false) }
float actorHealthPctGuarded(void* ref) { GUARDED(actorHealthPctUnsafe(ref), -1.0f) }
float playerHealthPctGuarded() { GUARDED(playerHealthPctUnsafe(), -1.0f) }
bool setActorHealthPctGuarded(void* ref, float pct) { GUARDED(setActorHealthPctUnsafe(ref, pct), false) }
bool isActorDeadGuarded(void* ref) { GUARDED(isActorDeadUnsafe(ref), false) }
bool killActorGuarded(void* ref, void* killer) { GUARDED(killActorUnsafe(ref, killer), false) }
uint32_t lifeStateGuarded(void* ref) { GUARDED(lifeStateUnsafe(ref), kNoLifeState) }
bool holdPlayerControlsGuarded(bool on) { GUARDED(holdPlayerControlsUnsafe(on), false) }
uint32_t holdPuppetDownGuarded(void* ref, bool knock) { GUARDED(holdPuppetDownUnsafe(ref, knock), kNoLifeState) }
bool raisePuppetGuarded(void* ref, bool now) { GUARDED(raisePuppetUnsafe(ref, now), false) }
int knockStateGuarded(void* ref) { GUARDED(knockStateUnsafe(ref), -1) }
bool unessentialPuppetGuarded(void* ref) { GUARDED(unessentialPuppetUnsafe(ref), false) }
size_t weaponDiagGuarded(void* ref, char* buf, size_t cap) { GUARDED(weaponDiagUnsafe(ref, buf, cap), size_t{0}) }
uint32_t actorWeaponInHandGuarded(void* ref) { GUARDED(actorWeaponInHandUnsafe(ref), 0u) }
bool actorWeaponOutGuarded(void* ref) { GUARDED(actorWeaponOutUnsafe(ref), false) }
int weaponModelsGuarded(void* ref) { GUARDED(weaponModelsUnsafe(ref, nullptr, 0), -1) }
int weaponSlotGuarded(void* ref, uint16_t& animId) { GUARDED(weaponSlotUnsafe(ref, animId), -1) }
uint16_t animIdForGuarded(void* ref, uint32_t g) { GUARDED(animIdForUnsafe(ref, g), uint16_t{0xFFFF}) }
size_t weaponBoneParentGuarded(void* ref, char* name, size_t cap) { GUARDED(weaponBoneParentUnsafe(ref, name, cap), size_t{0}) }
bool weaponSlotBoneMoveGuarded(void* ref, char* bone, size_t cap, float& atSec) {
  GUARDED(weaponSlotBoneMoveUnsafe(ref, bone, cap, atSec), false)
}
bool moveWeaponBoneGuarded(void* ref, const char* bone) { GUARDED(moveWeaponBoneUnsafe(ref, bone), false) }
int animSlotStateGuarded(void* ref, uint32_t slot, uint8_t& group) { GUARDED(animSlotStateUnsafe(ref, slot, group), -1) }
int playAimVariantsGuarded(void* ref, uint32_t g) { GUARDED(playAimVariantsUnsafe(ref, g), 0) }
bool updateAimBlendGuarded(void* ref) { GUARDED(updateAimBlendUnsafe(ref), false) }
int fireWeaponGuarded(void* ref, float pitch, float heading) { GUARDED(fireWeaponUnsafe(ref, pitch, heading), -1) }
float weaponSlotSecondsGuarded(void* ref) { GUARDED(weaponSlotSecondsUnsafe(ref), 0.0f) }
bool animVariantStaleGuarded(void* ref, uint32_t g, uint16_t& playing, uint16_t& wanted) {
  GUARDED(animVariantStaleUnsafe(ref, g, playing, wanted), false)
}
bool isWeaponFormGuarded(uint32_t formId) { GUARDED(isWeaponFormUnsafe(formId), false) }
void* animSequenceForGuarded(void* ref, uint32_t g) { GUARDED(animSequenceForUnsafe(ref, g), nullptr) }
uint32_t refIdOfGuarded(void* ref) { GUARDED(ref ? at<uint32_t>(reinterpret_cast<uintptr_t>(ref), kFormRefId) : 0u, 0u) }
bool readLimbsGuarded(void* ref, float* pct) { GUARDED(readLimbsUnsafe(ref, pct), false) }
bool setLimbPctGuarded(void* ref, uint32_t limb, float pct) { GUARDED(setLimbPctUnsafe(ref, limb, pct), false) }
bool damageLimbGuarded(void* ref, uint32_t limb, float f, void* attacker) { GUARDED(damageLimbUnsafe(ref, limb, f, attacker), false) }
bool actorHealthPointsGuarded(void* ref, float& cur, float& max) { GUARDED(actorHealthPointsUnsafe(ref, cur, max), false) }
bool restoreActorGuarded(void* ref) { GUARDED(restoreActorUnsafe(ref), false) }
bool isPlayerTeammateGuarded(void* ref) { GUARDED(isPlayerTeammateUnsafe(ref), false) }

// ——— Weapon actions: who started which weapon animation ———
struct WeaponActionRec {
  uint8_t group = fo3coop::kNoWeaponAction;
  uint8_t seq = 0;
  ULONGLONG at = 0;
};
std::mutex gWeaponActionMu;
std::unordered_map<uint32_t, WeaponActionRec> gWeaponActions;
AnimApplySeqFn gAnimApplySeqNext[4] = {};

void noteWeaponActionUnsafe(void* animData, uint32_t animId) {
  const uint32_t group = animId & 0xFFu;
  if (group >= kAnimGroupCount || group == anim::kEquip || group == anim::kUnequip) return;
  if (animSequenceType(group) != kSeqTypeWeapon) return;  // fire, reload, jam, throw, aim
  const auto actor = at<uintptr_t>(reinterpret_cast<uintptr_t>(animData), kAnimDataActor);
  if (!actor) return;
  const uint32_t refId = at<uint32_t>(actor, kFormRefId);
  if (!refId) return;
  const ULONGLONG now = GetTickCount64();
  const bool aim = group == anim::kAim || group == anim::kAimIS;
  std::lock_guard<std::mutex> lock(gWeaponActionMu);
  if (gWeaponActions.size() > 4096) gWeaponActions.clear();
  WeaponActionRec& w = gWeaponActions[refId];
  // Aim is re-applied all the time and only news when it ends something; the player's first- and
  // third-person bodies start the same action within a frame or two.
  if (w.group == group && (aim || now - w.at < 120)) return;
  w.group = static_cast<uint8_t>(group);
  ++w.seq;
  w.at = now;
}

void noteWeaponActionGuarded(void* animData, uint32_t animId) {
  __try {
    noteWeaponActionUnsafe(animData, animId);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
  }
}

template <int I>
void* __fastcall onAnimApplySequence(void* animData, void* /*edx*/, void* seq, uint32_t animId, int32_t arg) {
  if (animData) noteWeaponActionGuarded(animData, animId);
  return gAnimApplySeqNext[I](animData, seq, animId, arg);
}

// ——— The hit filter hook ———
HitFilter gHitFilter = nullptr;
DamageHFFn gDamageHFNext[3] = {};

bool callHitFilterGuarded(void* victim, void* attacker, float health, float fatigue) {
  __try {
    return gHitFilter(victim, attacker, health, fatigue);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return true;  // never lose a hit to a bug of ours
  }
}

template <int I>
bool __fastcall onDamageHealthAndFatigue(void* actor, void* /*edx*/, float health, float fatigue, void* attacker) {
  if (gHitFilter && !callHitFilterGuarded(actor, attacker, health, fatigue)) return false;
  return gDamageHFNext[I](actor, health, fatigue, attacker);
}

ActorMoverGetFlagsFn gActorMoverGetFlagsNext = nullptr;
std::mutex gMoveOverrideMu;
std::unordered_map<void*, uint32_t> gMoveOverrides;

uint32_t __fastcall onActorMoverGetFlags(void* mover, void* /*edx*/) {
  {
    std::lock_guard<std::mutex> lock(gMoveOverrideMu);
    auto it = gMoveOverrides.find(mover);
    if (it != gMoveOverrides.end()) return it->second;
  }
  return gActorMoverGetFlagsNext(mover);
}

// ——— Downed players: the killing blow ———
std::atomic<bool> gDownGuard{false};  // a killing blow takes the player down
std::atomic<bool> gHeldDown{false};   // one did: the player is down
std::atomic<uint32_t> gBlowsHeld{0};
PlayerHealthDamageFn gPlayerHealthDamageNext = nullptr;

// Health back to 1 for a player alive below it: what Actor::OnHealthDamage would kill.
bool holdPlayerUpUnsafe(void* actor) {
  if (at<uint32_t>(reinterpret_cast<uintptr_t>(actor), kActorLifeState) != kLifeAlive) return false;
  float cur = 0, max = 0;
  if (!readHealthPoints(actor, cur, max) || cur >= 1.0f) return false;
  reinterpret_cast<ActorRestoreAVFn>(kActorRestoreAV)(actor, kAvHealth, 1.0f - cur);
  return true;
}

bool holdPlayerUpGuarded(void* actor) { GUARDED(holdPlayerUpUnsafe(actor), false) }

// Every health loss of the player ends here, whatever dealt it (a hit, a fall, an explosion,
// DamageActorValue), and on whichever thread applied it.
void __fastcall onPlayerHealthDamage(void* actor, void* /*edx*/, void* attacker, float damage) {
  if ((gDownGuard.load() || gHeldDown.load()) && holdPlayerUpGuarded(actor)) {
    gHeldDown.store(true);
    gBlowsHeld.fetch_add(1);
    return;
  }
  gPlayerHealthDamageNext(actor, attacker, damage);
}

// ——— Downed players: a Stimpak for a teammate who is down ———
// The puppets of the players who are down, for the hooks below (on whichever thread they run).
constexpr size_t kMaxRevivable = 8;
std::atomic<uint32_t> gRevivable[kMaxRevivable] = {};
std::atomic<uint32_t> gReviveRequest{0};
NpcActivateFn gNpcActivateNext = nullptr;
RefActivationTypeFn gHudActivationTypeNext = nullptr;

bool isRevivable(uint32_t refId) {
  if (!refId) return false;
  for (const auto& r : gRevivable)
    if (r.load() == refId) return true;
  return false;
}

// "Revive" for the HUD's prompt on a puppet that is down: the texts of the two activation types an
// NPC has (7 sTargetTypeTalk, 10 sTargetTypeCrown for an essential one, both "Talk") while the HUD
// names one, theirs again for anything else.
constexpr uint32_t kReviveTypes[2] = {7, 10};
const char kReviveVerb[] = "Revive";
const char* gVerbSaved[2] = {};
bool gVerbSwapped = false;  // main thread (the HUD)

bool setReviveVerbUnsafe(bool on) {
  if (on == gVerbSwapped) return true;
  for (int i = 0; i < 2; ++i) {
    const auto setting = *reinterpret_cast<const uintptr_t*>(kTargetTypeSettings + 4 * kReviveTypes[i]);
    if (!setting) continue;
    const char*& text = refAt<const char*>(setting, 4);
    if (on) {
      gVerbSaved[i] = text;
      text = kReviveVerb;
    } else if (text == kReviveVerb) {
      text = gVerbSaved[i];
    }
  }
  gVerbSwapped = on;
  return true;
}

bool setReviveVerbGuarded(bool on) { GUARDED(setReviveVerbUnsafe(on), false) }

void* crosshairRefUnsafe() {
  const auto hud = *reinterpret_cast<const uintptr_t*>(kHudMainMenu);
  return hud ? at<void*>(hud, kHudCrosshairRef) : nullptr;
}

void* crosshairRefGuarded() { GUARDED(crosshairRefUnsafe(), nullptr) }

int32_t __fastcall onHudActivationType(void* ref, void* /*edx*/) {
  const int32_t type = gHudActivationTypeNext(ref);
  setReviveVerbGuarded(ref && isRevivable(refIdOfGuarded(ref)));
  return type;
}

// The player activating a puppet that is down revives them instead (the game would only say they
// are unconscious): noted for the plugin, which uses the Stimpak.
bool __fastcall onNpcActivate(void* npc, void* /*edx*/, void* target, void* activator, uint32_t a, uint32_t b, uint32_t c) {
  if (target && activator && activator == *reinterpret_cast<void* const*>(kThePlayer)) {
    const uint32_t id = refIdOfGuarded(target);
    if (isRevivable(id)) {
      gReviveRequest.store(id);
      return true;
    }
  }
  return gNpcActivateNext(npc, target, activator, a, b, c);
}

// ——— Leveled actors: the picks the game's leveling gives ———
LeveledRollFn gLeveledRollNext = nullptr;
std::mutex gLeveledMu;  // the leveling may run off the main thread (a cell loading)
std::unordered_map<uint32_t, uint32_t> gLeveledPicks;  // refId -> pick
ForcedPick gForced[64];
size_t gForcedCount = 0;

uint32_t leveledPickSetFor(uint32_t refId) {
  std::lock_guard<std::mutex> lock(gLeveledMu);
  const auto it = gLeveledPicks.find(refId);
  return it == gLeveledPicks.end() ? 0u : it->second;
}

void noteForcedPick(uint32_t refId, uint32_t rolled, uint32_t pick) {
  std::lock_guard<std::mutex> lock(gLeveledMu);
  if (gForcedCount < sizeof gForced / sizeof gForced[0]) gForced[gForcedCount++] = ForcedPick{refId, rolled, pick};
}

// The game just rolled `ref`'s leveled template, and its roll is the first entry of `out` (one roll
// for an actor). With a pick set for `ref`, that entry becomes the pick, if it is the same kind of
// actor: the rest of the leveling builds the actor from it.
void forceLeveledPickUnsafe(void* ref, void* out) {
  const uint32_t refId = at<uint32_t>(reinterpret_cast<uintptr_t>(ref), kFormRefId);
  const uint32_t want = leveledPickSetFor(refId);
  if (!want) return;
  const auto entry = at<uintptr_t>(reinterpret_cast<uintptr_t>(out), kRollFirstEntry);
  if (!entry) return;
  const auto rolled = at<uintptr_t>(entry, kRollEntryForm);
  const auto form = reinterpret_cast<uintptr_t>(reinterpret_cast<LookupFormByIDFn>(kLookupFormByID)(want));
  if (!rolled || !form || form == rolled) return;
  const uint8_t type = at<uint8_t>(form, kFormTypeID);
  if (!isActorBaseType(type) || type != at<uint8_t>(rolled, kFormTypeID)) return;
  *reinterpret_cast<uintptr_t*>(entry + kRollEntryForm) = form;
  noteForcedPick(refId, idOf(rolled), want);
}

void forceLeveledPickGuarded(void* ref, void* out) {
  __try {
    forceLeveledPickUnsafe(ref, out);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
  }
}

void __fastcall onLeveledRoll(void* list, void* /*edx*/, void* ref, void* out) {
  gLeveledRollNext(list, ref, out);
  if (ref && out) forceLeveledPickGuarded(ref, out);
}

bool relevelActorGuarded(void* ref) {
  bool outOfWorld = false;
  __try {
    return relevelActorUnsafe(ref, &outOfWorld);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
  }
  // Never leave it out of the world because of us.
  if (outOfWorld) {
    __try {
      enableNow(ref, true);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
  }
  return false;
}
bool playAnimGroupGuarded(void* ref, uint32_t g, uint32_t f) { GUARDED(playAnimGroupUnsafe(ref, g, f), false) }
bool actorLookAtGuarded(void* ref, void* tgt) { GUARDED(actorLookAtUnsafe(ref, tgt), false) }
bool actorStopLookGuarded(void* ref) { GUARDED(actorStopLookUnsafe(ref), false) }
size_t refsInPlayerCellGuarded(uint32_t base, uint32_t* ids, size_t cap) { GUARDED(refsInPlayerCellUnsafe(base, ids, cap), size_t{0}) }
size_t readCellNpcsGuarded(fo3coop::NpcPose* out, size_t cap) { GUARDED(readCellNpcsUnsafe(out, cap), size_t{0}) }
size_t readCellDeadGuarded(uint32_t* out, size_t cap) { GUARDED(readCellDeadUnsafe(out, cap), size_t{0}) }
size_t readCellDoorsGuarded(DoorReading* out, size_t cap) { GUARDED(readCellDoorsUnsafe(out, cap), size_t{0}) }
uint8_t doorOpenStateGuarded(void* ref) { GUARDED(doorOpenStateUnsafe(ref), uint8_t{0}) }
bool setDoorOpenGuarded(void* ref, bool open) { GUARDED(setDoorOpenUnsafe(ref, open), false) }
size_t readCellLocksGuarded(LockReading* out, size_t cap) { GUARDED(readCellLocksUnsafe(out, cap), size_t{0}) }
int lockStateGuarded(void* ref) { GUARDED(lockStateUnsafe(ref), -1) }
bool unlockRefGuarded(void* ref) { GUARDED(unlockRefUnsafe(ref), false) }
size_t readCellLeveledGuarded(LeveledReading* out, size_t cap) { GUARDED(readCellLeveledUnsafe(out, cap), size_t{0}) }
uint32_t leveledPickGuarded(void* ref) { GUARDED(leveledPickUnsafe(ref), 0u) }
size_t readCellPropsGuarded(PropReading* out, size_t cap) { GUARDED(readCellPropsUnsafe(out, cap), size_t{0}) }
bool readPropGuarded(void* ref, PropReading& out) { GUARDED(readPropOneUnsafe(ref, out), false) }
bool placeRefGuarded(void* ref, const float* pos, const float* rot) { GUARDED(placeRefUnsafe(ref, pos, rot), false) }
bool worldToScreenGuarded(const float* pt, float& x, float& y) { GUARDED(worldToScreenUnsafe(pt, x, y), false) }
// The steps of the console's Enter key (0x0062C783..0x0062C7E4): a temporary Script on the stack,
// compiled with the console's own compiler (1, SysWindowCompileAndRun) and run.
bool runConsoleLineUnsafe(const char* line) {
  using GetConsoleFn = void** (*)(bool create);
  using ScriptFn = void(__thiscall*)(void* script);
  using SetTextFn = void(__thiscall*)(void* script, const char* text);
  using RunFn = bool(__thiscall*)(void* script, void* compiler, uint32_t kind, void* ref);
  void** console = reinterpret_cast<GetConsoleFn>(0x0062B5D0)(true);
  const auto interfaces = *reinterpret_cast<const uintptr_t*>(0x01075B24);
  if (!console || !interfaces) return false;
  alignas(8) uint8_t script[0x100] = {};
  reinterpret_cast<ScriptFn>(0x00517010)(script);  // constructor
  reinterpret_cast<ScriptFn>(0x004553B0)(script);  // temporary: no form id, never saved
  reinterpret_cast<SetTextFn>(0x00517450)(script, line);
  reinterpret_cast<RunFn>(0x00518D30)(script, *console, 1, at<void*>(interfaces, 0xF0));  // the reference clicked in the console
  reinterpret_cast<ScriptFn>(0x00519960)(script);  // destructor
  return true;
}
bool runConsoleLineGuarded(const char* line) { GUARDED(runConsoleLineUnsafe(line), false) }

bool wouldAttackPlayerUnsafe(void* ref) {
  using EvalFn = bool (*)(void* self, void* target, void* unused, double* result);
  void* me = playerRef();
  double result = 0;
  return ref && me && reinterpret_cast<EvalFn>(0x0050FF60)(ref, me, nullptr, &result) && result > 0;
}
bool wouldAttackPlayerGuarded(void* ref) { GUARDED(wouldAttackPlayerUnsafe(ref), false) }

void* getD3D9DeviceGuarded() { GUARDED(getD3D9DeviceUnsafe(), nullptr) }
bool readHudCompassRectGuarded(float& x, float& y, float& w, float& h) { GUARDED(readHudCompassRectUnsafe(x, y, w, h), false) }
bool isPipBoyOpenGuarded() { GUARDED(isPipBoyOpenUnsafe(), false) }
UiDiagState readUiDiagGuarded() { GUARDED(readUiDiagUnsafe(), UiDiagState{}) }
bool isAtMainMenuGuarded() { GUARDED(isAtMainMenuUnsafe(), false) }
bool isLoadingMenuOpenGuarded() { GUARDED(isLoadingMenuOpenUnsafe(), false) }
bool readDisplayMenuRectGuarded(float& x, float& y, float& w, float& h) { GUARDED(readDisplayMenuRectUnsafe(x, y, w, h), false) }
bool teleportPlayerToGuarded(uint32_t ws, uint32_t cell, const float* pos, float yaw) {
  GUARDED(teleportPlayerToUnsafe(ws, cell, pos, yaw), false)
}
uint16_t getQuestStageGuarded(uint32_t q) { GUARDED(getQuestStageUnsafe(q), uint16_t{0}) }
bool setQuestRunningGuarded(uint32_t q, bool r) { GUARDED(setQuestRunningUnsafe(q, r), false) }
bool setQuestStageGuarded(uint32_t q, uint16_t s) { GUARDED(setQuestStageUnsafe(q, s), false) }
bool setQuestCompletedGuarded(uint32_t q, bool c) { GUARDED(setQuestCompletedUnsafe(q, c), false) }
bool setQuestObjectiveGuarded(uint32_t q, uint32_t idx, uint8_t op, bool v) { GUARDED(setQuestObjectiveUnsafe(q, idx, op, v), false) }
uint32_t activeDialogNpcGuarded() { GUARDED(activeDialogNpcUnsafe(), 0u) }
bool closeDialogMenuGuarded() { GUARDED(closeDialogMenuUnsafe(), false) }
bool isInCutsceneGuarded() { GUARDED(isInCutsceneUnsafe(), false) }
bool isAnyMenuOpenGuarded() { GUARDED(isAnyMenuOpenUnsafe(), false) }
bool isBarterMenuOpenGuarded() { GUARDED(isBarterMenuOpenUnsafe(), false) }
bool openBarterMenuGuarded(void* ref) { GUARDED(openBarterMenuUnsafe(ref), false) }
bool showMessageBoxGuarded(const char* body, const char* title, void(__cdecl* cb)(), const char* b0, const char* b1, const char* b2,
                           const char* b3, const char* b4) {
  GUARDED(showMessageBoxUnsafe(body, title, cb, b0, b1, b2, b3, b4), false)
}
int8_t getMessageBoxResultGuarded() { GUARDED(getMessageBoxResultUnsafe(), int8_t{-1}) }
size_t formNameGuarded(uint32_t formId, char* buf, size_t cap) { GUARDED(formNameUnsafe(formId, buf, cap), size_t{0}) }
bool readPlayerInventoryGuarded(RawInventory& out, bool incEq) { GUARDED(readPlayerInventoryUnsafe(out, incEq), false) }
uint32_t getPlayerItemCountGuarded(uint32_t formId) { GUARDED(getPlayerItemCountUnsafe(formId), 0u) }
bool addActorItemGuarded(void* ref, uint32_t formId, uint32_t count) { GUARDED(addActorItemUnsafe(ref, formId, count), false) }
bool removeActorItemGuarded(void* ref, uint32_t formId, uint32_t count) { GUARDED(removeActorItemUnsafe(ref, formId, count), false) }
bool addPlayerItemGuarded(uint32_t formId, uint32_t count) { GUARDED(addPlayerItemUnsafe(formId, count), false) }
bool removePlayerItemGuarded(uint32_t formId, uint32_t count) { GUARDED(removePlayerItemUnsafe(formId, count), false) }
bool clearNonEquippedItemsGuarded(void* ref) { GUARDED(clearNonEquippedItemsUnsafe(ref), false) }
bool restorePlayerHealthGuarded(float amount) { GUARDED(restorePlayerHealthUnsafe(amount), false) }

// ——— Fast travel ———
// Same flow as the vanilla map: MapMenu's MessageBox callback (0x0065E180) hands
// InterfaceManager::ClosePipboy a function (0x0065D2C0) that queues the teleport. The engine
// calls it from iface+0x4C0 once the arm is down (0x006228AA / 0x00622A26), so the teleport
// never races the Pip-Boy's own close.
struct TravelTarget {
  uint32_t ws = 0;
  uint32_t cell = 0;
  float pos[3] = {0, 0, 0};
  float yaw = 0;
};
TravelTarget gTravel;
bool gTravelArmed = false;
int gTravelResult = 0;  // 1 teleport queued, -1 refused

void __cdecl onPipboyClosedForTravel() {
  if (!gTravelArmed) return;  // cancelled while the Pip-Boy was lowering
  gTravelArmed = false;
  gTravelResult = teleportPlayerToGuarded(gTravel.ws, gTravel.cell, gTravel.pos, gTravel.yaw) ? 1 : -1;
}

int beginFastTravelUnsafe() {
  const auto iface = *reinterpret_cast<const uintptr_t*>(kInterfaceManager);
  if (!iface) return -1;
  // ClosePipboy stores the callback only while open (3) and runs it at once while closed (0);
  // mid-animation it ignores the call, so the caller retries on a later frame.
  const uint32_t state = at<uint32_t>(iface, kIfacePipboyState);
  if (state != 0 && state != 3) return 0;
  gTravelArmed = true;
  gTravelResult = 0;
  reinterpret_cast<ClosePipboyFn>(kIfaceClosePipboy)(reinterpret_cast<void*>(iface), &onPipboyClosedForTravel);
  return 1;
}

int beginFastTravelGuarded() {
  __try {
    return beginFastTravelUnsafe();
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    gTravelArmed = false;
    return -1;
  }
}

void notifyGuarded(const char* text, float seconds) {
  __try {
    reinterpret_cast<QueueUIMessageFn>(kQueueUIMessage)(text, 0, nullptr, nullptr, seconds);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
  }
}

}  // namespace

bool readPlayer(PlayerSnapshot& out) { return readPlayerGuarded(out); }

bool readPlayerLook(fo3coop::PlayerLook& out) {
  RawLook raw;
  if (!readPlayerLookGuarded(raw)) return false;
  out.female = raw.female;
  out.race = raw.race;
  out.hair = raw.hair;
  out.eyes = raw.eyes;
  out.hairColor = raw.hairColor;
  out.hairLength = raw.hairLength;
  out.height = raw.height;
  out.weight = raw.weight;
  out.scale = raw.scale;
  out.headParts.assign(raw.headParts, raw.headParts + raw.headPartCount);
  out.faceGeometry.assign(raw.face[0], raw.face[0] + raw.faceCount[0]);
  out.faceAsymmetry.assign(raw.face[1], raw.face[1] + raw.faceCount[1]);
  out.faceTexture.assign(raw.face[2], raw.face[2] + raw.faceCount[2]);
  out.equipped.assign(raw.equipped, raw.equipped + raw.equippedCount);
  std::sort(out.equipped.begin(), out.equipped.end());
  out.equipped.erase(std::unique(out.equipped.begin(), out.equipped.end()), out.equipped.end());
  return true;
}

void notify(const char* text, float seconds) { notifyGuarded(text, seconds); }
void* findRef(uint32_t refId) { return findRefGuarded(refId); }
uint32_t spawnAtPlayer(uint32_t baseFormId) { return spawnGuarded(baseFormId); }
uint32_t cloneNpcBase(uint32_t templateFormId) { return cloneNpcBaseGuarded(templateFormId); }

bool applyNpcAppearance(uint32_t npcFormId, const fo3coop::PlayerLook& look, const char* displayName) {
  RawLook raw;
  raw.female = look.female;
  raw.race = look.race;
  raw.hair = look.hair;
  raw.eyes = look.eyes;
  raw.hairColor = look.hairColor;
  raw.hairLength = look.hairLength;
  raw.height = look.height;
  raw.weight = look.weight;
  raw.headPartCount = (std::min)(look.headParts.size(), fo3coop::kMaxLookForms);
  for (size_t i = 0; i < raw.headPartCount; ++i) raw.headParts[i] = look.headParts[i];
  const std::vector<float>* faces[3] = {&look.faceGeometry, &look.faceAsymmetry, &look.faceTexture};
  for (int f = 0; f < 3; ++f) {
    raw.faceCount[f] = (std::min)(faces[f]->size(), fo3coop::kMaxFaceValues);
    for (size_t i = 0; i < raw.faceCount[f]; ++i) raw.face[f][i] = (*faces[f])[i];
  }
  return applyNpcAppearanceGuarded(npcFormId, raw, displayName);
}

bool applyNpcName(uint32_t npcFormId, const char* displayName) { return applyNpcNameGuarded(npcFormId, displayName); }
bool readRef(void* ref, RefState& out) { return ref && readRefGuarded(ref, out); }

std::string refName(void* ref) {
  char buf[128] = {};
  const size_t n = ref ? refNameGuarded(ref, buf, sizeof buf) : 0;
  return std::string(buf, n);
}

std::string formName(uint32_t formId) {
  char buf[128] = {};
  const size_t n = formId ? formNameGuarded(formId, buf, sizeof buf) : 0;
  return std::string(buf, n);
}

bool readRefHeadPos(void* ref, float outPos[3]) { return ref && outPos && readRefHeadPosGuarded(ref, outPos); }
bool setActorRestrained(void* ref, bool restrained) { return ref && setActorRestrainedGuarded(ref, restrained); }
bool moveRef(void* ref, const float pos[3], float yaw, float pitch) { return ref && moveRefGuarded(ref, pos, yaw, pitch); }
bool setRefScale(void* ref, float scale) { return ref && setRefScaleGuarded(ref, scale); }
bool freezeActor(void* ref) { return ref && freezeGuarded(ref); }
bool unpreparePuppet(void* ref) { return ref && unpreparePuppetGuarded(ref); }
bool removeRef(void* ref) { return ref && removeGuarded(ref); }
bool equipActorItem(void* ref, uint32_t itemFormId) { return ref && itemFormId && equipItemGuarded(ref, itemFormId); }
bool unequipActorItem(void* ref, uint32_t itemFormId) { return ref && itemFormId && unequipItemGuarded(ref, itemFormId); }
bool dropHeldWeapon(void* ref, uint32_t itemFormId) { return ref && itemFormId && dropHeldWeaponGuarded(ref, itemFormId); }
bool removeActorItem(void* ref, uint32_t itemFormId) { return ref && itemFormId && removeItemGuarded(ref, itemFormId); }
bool installAnimHooks() {
  if (gActorMoverGetFlagsNext) return true;
  gActorMoverGetFlagsNext = reinterpret_cast<ActorMoverGetFlagsFn>(
      patch::hookVtable(kActorMoverGetFlagsSlot, reinterpret_cast<void*>(&onActorMoverGetFlags), kActorMoverGetFlagsFn, "actor-mover-flags"));
  return gActorMoverGetFlagsNext != nullptr;
}

void setPuppetMoveOverride(void* ref, uint32_t moveFlags) {
  if (!ref) return;
  void* mover = actorMoverOfGuarded(ref);
  if (!mover) return;
  writeActorMoverFlagsGuarded(mover, moveFlags);
  std::lock_guard<std::mutex> lock(gMoveOverrideMu);
  gMoveOverrides[mover] = moveFlags;
}

void clearPuppetMoveOverride(void* ref) {
  if (!ref) return;
  void* mover = actorMoverOfGuarded(ref);
  if (!mover) return;
  std::lock_guard<std::mutex> lock(gMoveOverrideMu);
  gMoveOverrides.erase(mover);
}

void clearAllPuppetMoveOverrides() {
  std::lock_guard<std::mutex> lock(gMoveOverrideMu);
  gMoveOverrides.clear();
}

void readHudColorRgb(uint8_t& r, uint8_t& g, uint8_t& b) {
  const uint32_t rgba = readHudColorGuarded();
  const uint8_t rr = static_cast<uint8_t>((rgba >> 24) & 0xFFu);
  const uint8_t gg = static_cast<uint8_t>((rgba >> 16) & 0xFFu);
  const uint8_t bb = static_cast<uint8_t>((rgba >> 8) & 0xFFu);
  if (rr == 0 && gg == 0 && bb == 0) {
    // Classic Fallout 3 HUD Green fallback.
    r = 26;
    g = 255;
    b = 128;
  } else {
    r = rr;
    g = gg;
    b = bb;
  }
}

void readPipboyColorRgb(uint8_t& r, uint8_t& g, uint8_t& b) {
  const uint32_t rgba = readPipboyColorGuarded();
  const uint8_t rr = static_cast<uint8_t>((rgba >> 24) & 0xFFu);
  const uint8_t gg = static_cast<uint8_t>((rgba >> 16) & 0xFFu);
  const uint8_t bb = static_cast<uint8_t>((rgba >> 8) & 0xFFu);
  if (rr == 0 && gg == 0 && bb == 0) {
    readHudColorRgb(r, g, b);
  } else {
    r = rr;
    g = gg;
    b = bb;
  }
}

bool readMenuCursor(float& xFrac, float& yFrac) { return readMenuCursorGuarded(xFrac, yFrac); }

bool setActorSneak(void* ref, bool sneak) { return ref && setSneakGuarded(ref, sneak); }
bool setActorAlert(void* ref, bool weaponOut) { return ref && setAlertGuarded(ref, weaponOut); }
bool playAnimGroup(void* ref, uint32_t groupId, uint32_t flags) { return ref && playAnimGroupGuarded(ref, groupId, flags); }
bool actorLookAt(void* ref, void* targetRef) { return ref && targetRef && actorLookAtGuarded(ref, targetRef); }
bool actorStopLook(void* ref) { return ref && actorStopLookGuarded(ref); }
size_t refsInPlayerCell(uint32_t baseFormId, uint32_t* refIds, size_t capacity) { return refsInPlayerCellGuarded(baseFormId, refIds, capacity); }
size_t readCellDead(uint32_t* refIds, size_t maxCount) { return refIds && maxCount ? readCellDeadGuarded(refIds, maxCount) : 0; }
size_t readCellDoors(DoorReading* out, size_t maxCount) { return out && maxCount ? readCellDoorsGuarded(out, maxCount) : 0; }
uint8_t doorOpenState(void* ref) { return ref ? doorOpenStateGuarded(ref) : uint8_t{0}; }
bool setDoorOpen(void* ref, bool open) { return ref && setDoorOpenGuarded(ref, open); }
size_t readCellLocks(LockReading* out, size_t maxCount) { return out && maxCount ? readCellLocksGuarded(out, maxCount) : 0; }
int lockState(void* ref) { return ref ? lockStateGuarded(ref) : -1; }
bool unlockRef(void* ref) { return ref && unlockRefGuarded(ref); }

size_t readCellLeveled(LeveledReading* out, size_t maxCount) { return out && maxCount ? readCellLeveledGuarded(out, maxCount) : 0; }
uint32_t leveledPick(void* ref) { return ref ? leveledPickGuarded(ref) : 0; }
void setLeveledPick(uint32_t refId, uint32_t pick) {
  std::lock_guard<std::mutex> lock(gLeveledMu);
  if (pick)
    gLeveledPicks[refId] = pick;
  else
    gLeveledPicks.erase(refId);
}
void clearLeveledPicks() {
  std::lock_guard<std::mutex> lock(gLeveledMu);
  gLeveledPicks.clear();
  gForcedCount = 0;
}
size_t takeForcedPicks(ForcedPick* out, size_t maxCount) {
  std::lock_guard<std::mutex> lock(gLeveledMu);
  const size_t n = (std::min)(gForcedCount, maxCount);
  for (size_t i = 0; i < n; ++i) out[i] = gForced[i];
  gForcedCount = 0;
  return n;
}
bool relevelActor(void* ref) { return ref && relevelActorGuarded(ref); }
bool installLeveledHook() {
  if (!gLeveledRollNext)
    gLeveledRollNext = reinterpret_cast<LeveledRollFn>(
        patch::hookCall(kLevelActorRollCall, reinterpret_cast<void*>(&onLeveledRoll), kLeveledListRoll, "leveled-roll"));
  return gLeveledRollNext != nullptr;
}
size_t readCellProps(PropReading* out, size_t maxCount) { return out && maxCount ? readCellPropsGuarded(out, maxCount) : 0; }
bool readProp(void* ref, PropReading& out) { return ref && readPropGuarded(ref, out); }
bool placeRef(void* ref, const float pos[3], const float rot[3]) { return ref && pos && rot && placeRefGuarded(ref, pos, rot); }

size_t readCellNpcs(const float playerPos[3], fo3coop::NpcPose* out, size_t maxCount) {
  if (!out || maxCount == 0) return 0;
  static fo3coop::NpcPose buf[256];  // main thread only; too big for the stack
  const size_t found = readCellNpcsGuarded(buf, 256);
  if (found == 0) return 0;
  if (playerPos) {
    auto distSq = [playerPos](const fo3coop::NpcPose& a) {
      const float dx = a.pos[0] - playerPos[0];
      const float dy = a.pos[1] - playerPos[1];
      const float dz = a.pos[2] - playerPos[2];
      return dx * dx + dy * dy + dz * dz;
    };
    std::sort(buf, buf + found, [&](const fo3coop::NpcPose& a, const fo3coop::NpcPose& b) {
      const bool deadA = (a.flags & fo3coop::npcflag::kDead) != 0;
      const bool deadB = (b.flags & fo3coop::npcflag::kDead) != 0;
      if (deadA != deadB) return !deadA;  // the living first: they matter, the dead only once
      return distSq(a) < distSq(b);
    });
  }
  const size_t n = (std::min)(found, maxCount);
  for (size_t i = 0; i < n; ++i) out[i] = buf[i];
  return n;
}
uint32_t actorWeaponInHand(void* ref) { return ref ? actorWeaponInHandGuarded(ref) : 0u; }
bool actorWeaponOut(void* ref) { return ref && actorWeaponOutGuarded(ref); }
int weaponModels(void* ref) { return ref ? weaponModelsGuarded(ref) : -1; }
int weaponSlot(void* ref, uint16_t& animId) {
  animId = 0xFFFF;
  return ref ? weaponSlotGuarded(ref, animId) : -1;
}
uint16_t animIdFor(void* ref, uint32_t groupId) { return ref ? animIdForGuarded(ref, groupId) : uint16_t{0xFFFF}; }
std::string weaponBoneParent(void* ref) {
  char buf[64] = {};
  const size_t n = ref ? weaponBoneParentGuarded(ref, buf, sizeof buf) : 0;
  return std::string(buf, n);
}
bool weaponSlotBoneMove(void* ref, std::string& bone, float& atSec) {
  char buf[64] = {};
  atSec = 0.0f;
  const bool ok = ref && weaponSlotBoneMoveGuarded(ref, buf, sizeof buf, atSec);
  bone = ok ? std::string(buf) : std::string();
  return ok;
}
bool moveWeaponBone(void* ref, const std::string& bone) { return ref && !bone.empty() && moveWeaponBoneGuarded(ref, bone.c_str()); }
int animSlotState(void* ref, uint32_t slot, uint8_t& group) {
  group = 0xFF;
  return ref ? animSlotStateGuarded(ref, slot, group) : -1;
}
uint32_t animSlotOf(uint32_t groupId) { return animSequenceType(groupId); }
int playAimVariants(void* ref, uint32_t groupId) { return ref ? playAimVariantsGuarded(ref, groupId) : 0; }
bool updateAimBlend(void* ref) { return ref && updateAimBlendGuarded(ref); }
int fireWeapon(void* ref, float pitch, float heading) { return ref ? fireWeaponGuarded(ref, pitch, heading) : -1; }
float weaponSlotSeconds(void* ref) { return ref ? weaponSlotSecondsGuarded(ref) : 0.0f; }
bool animVariantStale(void* ref, uint32_t groupId, uint16_t& playing, uint16_t& wanted) {
  playing = wanted = 0;
  return ref && animVariantStaleGuarded(ref, groupId, playing, wanted);
}
bool isWeaponForm(uint32_t formId) { return formId && isWeaponFormGuarded(formId); }

std::string weaponDiag(void* ref) {
  char buf[384] = {};
  const size_t n = ref ? weaponDiagGuarded(ref, buf, sizeof buf) : 0;
  return std::string(buf, n);
}

void* animSequenceFor(void* ref, uint32_t groupId) { return ref ? animSequenceForGuarded(ref, groupId) : nullptr; }

bool installCombatHooks(HitFilter filter) {
  gHitFilter = filter;
  static void* const kHooks[3] = {reinterpret_cast<void*>(&onDamageHealthAndFatigue<0>), reinterpret_cast<void*>(&onDamageHealthAndFatigue<1>),
                                  reinterpret_cast<void*>(&onDamageHealthAndFatigue<2>)};
  static const char* const kNames[3] = {"hit-character", "hit-player", "hit-creature"};
  bool ok = true;
  for (int i = 0; i < 3; ++i) {
    if (gDamageHFNext[i]) continue;
    gDamageHFNext[i] = reinterpret_cast<DamageHFFn>(patch::hookVtable(kDamageHFSlots[i], kHooks[i], kActorDamageHF, kNames[i]));
    ok = ok && gDamageHFNext[i] != nullptr;
  }
  return ok;
}

bool installWeaponActionHooks() {
  static void* const kHooks[4] = {reinterpret_cast<void*>(&onAnimApplySequence<0>), reinterpret_cast<void*>(&onAnimApplySequence<1>),
                                  reinterpret_cast<void*>(&onAnimApplySequence<2>), reinterpret_cast<void*>(&onAnimApplySequence<3>)};
  static const char* const kNames[4] = {"anim-apply-1", "anim-apply-2", "anim-apply-3", "anim-apply-4"};
  bool ok = true;
  for (int i = 0; i < 4; ++i) {
    if (gAnimApplySeqNext[i]) continue;
    gAnimApplySeqNext[i] = reinterpret_cast<AnimApplySeqFn>(patch::hookCall(kAnimApplySeqCalls[i], kHooks[i], kAnimApplySeq, kNames[i]));
    ok = ok && gAnimApplySeqNext[i] != nullptr;
  }
  return ok;
}

WeaponAction lastWeaponAction(uint32_t refId) {
  std::lock_guard<std::mutex> lock(gWeaponActionMu);
  const auto it = gWeaponActions.find(refId);
  if (it == gWeaponActions.end()) return {};
  return WeaponAction{it->second.group, it->second.seq};
}

void forgetWeaponActions() {
  std::lock_guard<std::mutex> lock(gWeaponActionMu);
  gWeaponActions.clear();
}

bool readLimbs(void* ref, float pct[fo3coop::kLimbCount]) { return ref && readLimbsGuarded(ref, pct); }
bool setLimbPct(void* ref, uint32_t limb, float pct) {
  return ref && limb < fo3coop::kLimbCount && std::isfinite(pct) && setLimbPctGuarded(ref, limb, pct);
}
bool damageLimb(void* ref, uint32_t limb, float fraction, void* attackerRef) {
  return ref && limb < fo3coop::kLimbCount && std::isfinite(fraction) && fraction > 0.0f && damageLimbGuarded(ref, limb, fraction, attackerRef);
}
bool actorHealthPoints(void* ref, float& cur, float& max) { return ref && actorHealthPointsGuarded(ref, cur, max); }
bool restoreActor(void* ref) { return ref && restoreActorGuarded(ref); }
bool isPlayerTeammate(void* ref) { return ref && isPlayerTeammateGuarded(ref); }

uint32_t refIdOf(void* ref) { return refIdOfGuarded(ref); }
void* playerRef() { return *reinterpret_cast<void* const*>(kThePlayer); }
bool applyHit(void* victimRef, float health, float fatigue, void* attackerRef) {
  return victimRef && std::isfinite(health) && std::isfinite(fatigue) && applyHitGuarded(victimRef, health, fatigue, attackerRef);
}
float actorHealthPct(void* ref) { return ref ? actorHealthPctGuarded(ref) : -1.0f; }
float playerHealthPct() { return playerHealthPctGuarded(); }
bool setActorHealthPct(void* ref, float pct) { return ref && std::isfinite(pct) && setActorHealthPctGuarded(ref, pct); }
bool isActorDead(void* ref) { return ref && isActorDeadGuarded(ref); }
bool killActor(void* ref, void* killerRef) { return ref && killActorGuarded(ref, killerRef); }
size_t actorsOutsideCells(uint32_t* out, size_t cap) {
  const size_t n = (std::min)(cap, gOutsideCellsCount);
  std::copy(gOutsideCells, gOutsideCells + n, out);
  return n;
}
uint32_t lifeState(void* ref) { return ref ? lifeStateGuarded(ref) : kNoLifeState; }
void setDownGuard(bool on) { gDownGuard.store(on); }
bool playerHeldDown() { return gHeldDown.load(); }
uint32_t blowsHeld() { return gBlowsHeld.load(); }
void releasePlayerDown() {
  gHeldDown.store(false);
  gBlowsHeld.store(0);
}
bool holdPlayerControls(bool on) { return holdPlayerControlsGuarded(on); }
void forgetHeldControls() { gHeldControls = 0; }
uint8_t playerControlsOff() {
  const auto player = *reinterpret_cast<const uintptr_t*>(kThePlayer);
  return player ? at<uint8_t>(player, kPlayerDisabledControls) : 0;
}
bool installDownedHook() {
  if (!gPlayerHealthDamageNext)
    gPlayerHealthDamageNext = reinterpret_cast<PlayerHealthDamageFn>(
        patch::hookVtable(kPlayerHealthDamageSlot, reinterpret_cast<void*>(&onPlayerHealthDamage), kPlayerHealthDamage, "player-health-damage"));
  return gPlayerHealthDamageNext != nullptr;
}
uint32_t holdPuppetDown(void* ref, bool knock) { return ref ? holdPuppetDownGuarded(ref, knock) : kNoLifeState; }
bool raisePuppet(void* ref, bool now) { return ref && raisePuppetGuarded(ref, now); }
int knockState(void* ref) { return ref ? knockStateGuarded(ref) : -1; }
bool unessentialPuppet(void* ref) { return ref && unessentialPuppetGuarded(ref); }
bool installReviveHooks() {
  if (!gNpcActivateNext)
    gNpcActivateNext = reinterpret_cast<NpcActivateFn>(
        patch::hookVtable(kNpcActivateSlot, reinterpret_cast<void*>(&onNpcActivate), kNpcActivate, "npc-activate"));
  if (!gHudActivationTypeNext)
    gHudActivationTypeNext = reinterpret_cast<RefActivationTypeFn>(
        patch::hookCall(kHudActivationTypeCall, reinterpret_cast<void*>(&onHudActivationType), kRefActivationType, "hud-activation-type"));
  return gNpcActivateNext && gHudActivationTypeNext;
}
void setRevivable(const std::vector<uint32_t>& refIds) {
  for (size_t i = 0; i < kMaxRevivable; ++i) gRevivable[i].store(i < refIds.size() ? refIds[i] : 0u);
  // Nothing revivable under the crosshair any more: the HUD's texts are the game's again.
  void* under = crosshairRefGuarded();
  if (!under || !isRevivable(refIdOfGuarded(under))) setReviveVerbGuarded(false);
}
uint32_t takeReviveRequest() { return gReviveRequest.exchange(0); }

bool worldToScreen(const float worldPos[3], float& normX, float& normY) { return worldToScreenGuarded(worldPos, normX, normY); }
bool runConsoleLine(const char* line) { return runConsoleLineGuarded(line); }
bool wouldAttackPlayer(uint32_t refId) { return wouldAttackPlayerGuarded(findRef(refId)); }
void* getD3D9Device() { return getD3D9DeviceGuarded(); }
bool readHudCompassRect(float& xFrac, float& yFrac, float& wFrac, float& hFrac) { return readHudCompassRectGuarded(xFrac, yFrac, wFrac, hFrac); }
bool isPipBoyOpen() { return isPipBoyOpenGuarded(); }
UiDiagState readUiDiag() { return readUiDiagGuarded(); }
bool isAtMainMenu() { return isAtMainMenuGuarded(); }
bool isLoadingMenuOpen() { return isLoadingMenuOpenGuarded(); }
bool isInCutscene() { return isInCutsceneGuarded(); }
bool isAnyMenuOpen() { return isAnyMenuOpenGuarded(); }
bool isBarterMenuOpen() { return isBarterMenuOpenGuarded(); }
bool openBarterMenu(void* vendorRef) { return vendorRef && openBarterMenuGuarded(vendorRef); }
bool showMessageBox(const char* body, const char* title, void(__cdecl* callback)(), const char* b0, const char* b1, const char* b2,
                    const char* b3, const char* b4) {
  return showMessageBoxGuarded(body, title, callback, b0, b1, b2, b3, b4);
}
int8_t getMessageBoxResult() { return getMessageBoxResultGuarded(); }
bool readPlayerInventory(std::vector<fo3coop::TradeItem>& outItems, int32_t& outCaps, bool includeEquipped) {
  RawInventory raw;
  if (!readPlayerInventoryGuarded(raw, includeEquipped)) return false;
  outCaps = raw.caps;
  outItems.clear();
  outItems.reserve(raw.count);
  for (size_t i = 0; i < raw.count; ++i) {
    // Merge duplicate entries for the same formId.
    bool merged = false;
    for (auto& existing : outItems) {
      if (existing.formId == raw.items[i].formId) {
        existing.count += raw.items[i].count;
        merged = true;
        break;
      }
    }
    if (!merged) outItems.push_back({raw.items[i].formId, raw.items[i].count});
  }
  return true;
}
uint32_t getPlayerItemCount(uint32_t formId) { return getPlayerItemCountGuarded(formId); }
bool addActorItem(void* ref, uint32_t formId, uint32_t count) { return addActorItemGuarded(ref, formId, count); }
bool removeActorItem(void* ref, uint32_t formId, uint32_t count) { return removeActorItemGuarded(ref, formId, count); }
bool addPlayerItem(uint32_t formId, uint32_t count) { return addPlayerItemGuarded(formId, count); }
bool removePlayerItem(uint32_t formId, uint32_t count) { return removePlayerItemGuarded(formId, count); }
bool clearNonEquippedItems(void* ref) { return clearNonEquippedItemsGuarded(ref); }
bool restorePlayerHealth(float amount) { return restorePlayerHealthGuarded(amount); }
bool readDisplayMenuRect(float& xFrac, float& yFrac, float& wFrac, float& hFrac) {
  return readDisplayMenuRectGuarded(xFrac, yFrac, wFrac, hFrac);
}
bool teleportPlayerTo(uint32_t worldspaceId, uint32_t cellId, const float pos[3], float yaw) {
  return teleportPlayerToGuarded(worldspaceId, cellId, pos, yaw);
}

void updateFastTravelTarget(uint32_t worldspaceId, uint32_t cellId, const float pos[3], float yaw) {
  gTravel.ws = worldspaceId;
  gTravel.cell = cellId;
  for (int i = 0; i < 3; ++i) gTravel.pos[i] = pos[i];
  gTravel.yaw = yaw;
}

int beginFastTravel(uint32_t worldspaceId, uint32_t cellId, const float pos[3], float yaw) {
  if (gTravelArmed) return 1;
  updateFastTravelTarget(worldspaceId, cellId, pos, yaw);
  return beginFastTravelGuarded();
}

int takeFastTravelResult() {
  const int r = gTravelResult;
  gTravelResult = 0;
  return r;
}

void cancelFastTravel() {
  gTravelArmed = false;
  gTravelResult = 0;
}
uint16_t getQuestStage(uint32_t questId) { return questId ? getQuestStageGuarded(questId) : 0u; }
bool setQuestRunning(uint32_t questId, bool running) { return questId && setQuestRunningGuarded(questId, running); }
bool setQuestStage(uint32_t questId, uint16_t stage) { return questId && setQuestStageGuarded(questId, stage); }
bool setQuestCompleted(uint32_t questId, bool completed) { return questId && setQuestCompletedGuarded(questId, completed); }
bool setQuestObjective(uint32_t questId, uint32_t index, fo3coop::QuestObjectiveOp op, bool value) {
  return questId && setQuestObjectiveGuarded(questId, index, static_cast<uint8_t>(op), value);
}
uint32_t activeDialogNpc() { return activeDialogNpcGuarded(); }
bool closeDialogMenu() { return closeDialogMenuGuarded(); }

// ——— Clock, sky and VATS (0.2.7) ———

namespace {

// RE (docs/RE-NOTES.md, "Clock, sky and VATS"): 0x006E2840 fills it with LookupFormByID(0x35..0x3A).
constexpr uintptr_t kTimeGlobals = 0x01079F68;
constexpr uintptr_t kTimeHour = 0x0C;        // TESGlobal* GameHour
constexpr uintptr_t kTimeDaysPassed = 0x10;  // TESGlobal* GameDaysPassed
constexpr uintptr_t kTimeScale = 0x14;       // TESGlobal* TimeScale
constexpr uintptr_t kGlobalValue = 0x24;     // TESGlobal: float
// thiscall void (TimeGlobals*, float realSeconds), ret 4: the clock's own update, which rolls the
// day, month and year over and moves GameDaysPassed along.
constexpr uintptr_t kTimeAdvance = 0x006E28B0;
constexpr uintptr_t kSkyGet = 0x0043C230;          // cdecl Sky* ()
constexpr uintptr_t kSkyCurrentWeather = 0x10;     // TESWeather*
constexpr uintptr_t kSkyOverrideWeather = 0x1C;    // TESWeather*: what SetWeather w 1 sets, ReleaseWeatherOverride clears
constexpr uintptr_t kSkyForceWeather = 0x0057DD70;  // thiscall void (Sky*, TESWeather*, bool override), ret 8: ForceWeather
constexpr uintptr_t kSkyHurryTransition = 0x0057ACD0;  // thiscall void (Sky*, bool), ret 4: what SetWeather calls after
constexpr uint8_t kFormType_Weather = 0x35;
// The only call of the VATS entry (cdecl bool (): true when VATS opened), from the player's VATS
// key handling. False plays "UIVATSEnterFail".
constexpr uintptr_t kVatsEnterCall = 0x0078A2EC;
constexpr uintptr_t kVatsTryEnter = 0x00693AA0;

using TimeAdvanceFn = void(__thiscall*)(void* timeGlobals, float seconds);
using SkyGetFn = void*(__cdecl*)();
using SkyForceWeatherFn = void(__thiscall*)(void* sky, void* weather, bool override);
using SkyBoolFn = void(__thiscall*)(void* sky, bool on);
using VatsTryEnterFn = bool(__cdecl*)();

VatsTryEnterFn gVatsTryEnterNext = nullptr;
std::atomic<bool> gVatsBlocked{false};
std::atomic<bool> gVatsRefused{false};

bool __cdecl onVatsTryEnter() {
  if (gVatsBlocked.load()) {
    gVatsRefused.store(true);
    return false;
  }
  return gVatsTryEnterNext();
}

float* globalValue(uintptr_t slot) {
  const auto g = at<uintptr_t>(kTimeGlobals, slot);
  return g ? &refAt<float>(g, kGlobalValue) : nullptr;
}

bool readClockUnsafe(Clock& out) {
  const float* hour = globalValue(kTimeHour);
  const float* days = globalValue(kTimeDaysPassed);
  const float* scale = globalValue(kTimeScale);
  if (!hour || !days || !scale || !std::isfinite(*hour) || !std::isfinite(*days) || !std::isfinite(*scale)) return false;
  out.hour = *hour;
  out.daysPassed = *days;
  out.timeScale = *scale;
  return true;
}

bool advanceClockUnsafe(float hours) {
  const float* scale = globalValue(kTimeScale);
  if (!scale || !(*scale > 0.001f) || !globalValue(kTimeHour) || !globalValue(kTimeDaysPassed)) return false;
  reinterpret_cast<TimeAdvanceFn>(kTimeAdvance)(reinterpret_cast<void*>(kTimeGlobals), hours * 3600.0f / *scale);
  return true;
}

// Back within the day; across midnight the date stays a day ahead (only the hour shows).
bool rewindClockUnsafe(float hours) {
  float* hour = globalValue(kTimeHour);
  float* days = globalValue(kTimeDaysPassed);
  if (!hour || !days) return false;
  float h = *hour - hours;
  while (h < 0.0f) h += 24.0f;
  *hour = h;
  if (*days > hours / 24.0f) *days -= hours / 24.0f;
  return true;
}

bool setTimeScaleUnsafe(float scale) {
  float* v = globalValue(kTimeScale);
  if (!v) return false;
  *v = scale;
  return true;
}

uintptr_t skyUnsafe() { return reinterpret_cast<uintptr_t>(reinterpret_cast<SkyGetFn>(kSkyGet)()); }

void* weatherForm(uint32_t id) {
  void* form = reinterpret_cast<LookupFormByIDFn>(kLookupFormByID)(id);
  return form && at<uint8_t>(reinterpret_cast<uintptr_t>(form), kFormTypeID) == kFormType_Weather ? form : nullptr;
}

uint32_t currentWeatherUnsafe() {
  const auto sky = skyUnsafe();
  return sky ? idOf(at<uintptr_t>(sky, kSkyCurrentWeather)) : 0;
}

bool forceWeatherUnsafe(uint32_t id) {
  const auto sky = skyUnsafe();
  void* w = weatherForm(id);
  if (!sky || !w) return false;
  reinterpret_cast<SkyForceWeatherFn>(kSkyForceWeather)(reinterpret_cast<void*>(sky), w, true);
  return true;
}

bool overrideWeatherUnsafe(uint32_t id) {
  const auto sky = skyUnsafe();
  void* w = weatherForm(id);
  if (!sky || !w) return false;
  refAt<void*>(sky, kSkyOverrideWeather) = w;
  reinterpret_cast<SkyBoolFn>(kSkyHurryTransition)(reinterpret_cast<void*>(sky), true);
  return true;
}

bool releaseWeatherUnsafe(uint32_t id) {
  const auto sky = skyUnsafe();
  if (!sky || !id || idOf(at<uintptr_t>(sky, kSkyOverrideWeather)) != id) return false;
  refAt<void*>(sky, kSkyOverrideWeather) = nullptr;
  return true;
}

bool readClockGuarded(Clock& out) { GUARDED(readClockUnsafe(out), false) }
bool advanceClockGuarded(float hours) { GUARDED(advanceClockUnsafe(hours), false) }
bool rewindClockGuarded(float hours) { GUARDED(rewindClockUnsafe(hours), false) }
bool setTimeScaleGuarded(float scale) { GUARDED(setTimeScaleUnsafe(scale), false) }
uint32_t currentWeatherGuarded() { GUARDED(currentWeatherUnsafe(), 0u) }
bool forceWeatherGuarded(uint32_t id) { GUARDED(forceWeatherUnsafe(id), false) }
bool overrideWeatherGuarded(uint32_t id) { GUARDED(overrideWeatherUnsafe(id), false) }
bool releaseWeatherGuarded(uint32_t id) { GUARDED(releaseWeatherUnsafe(id), false) }

}  // namespace

bool readClock(Clock& out) { return readClockGuarded(out); }
bool advanceClock(float hours) { return std::isfinite(hours) && hours > 0.0f && hours < 48.0f && advanceClockGuarded(hours); }
bool rewindClock(float hours) { return std::isfinite(hours) && hours > 0.0f && hours < 24.0f && rewindClockGuarded(hours); }
bool setTimeScale(float scale) { return std::isfinite(scale) && scale >= 0.0f && scale <= 10000.0f && setTimeScaleGuarded(scale); }
uint32_t currentWeather() { return currentWeatherGuarded(); }
bool forceWeather(uint32_t weatherId) { return weatherId && forceWeatherGuarded(weatherId); }
bool overrideWeather(uint32_t weatherId) { return weatherId && overrideWeatherGuarded(weatherId); }
bool releaseWeather(uint32_t weatherId) { return weatherId && releaseWeatherGuarded(weatherId); }

bool installVatsHook() {
  if (!gVatsTryEnterNext)
    gVatsTryEnterNext =
        reinterpret_cast<VatsTryEnterFn>(patch::hookCall(kVatsEnterCall, reinterpret_cast<void*>(&onVatsTryEnter), kVatsTryEnter, "vats-enter"));
  return gVatsTryEnterNext != nullptr;
}
void setVatsBlocked(bool on) { gVatsBlocked.store(on); }
bool takeVatsRefused() { return gVatsRefused.exchange(false); }

}  // namespace game
