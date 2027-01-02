#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "fo3coop/bytes.h"
#include "fo3coop/compat.h"
#include "fo3coop/prop_sync.h"
#include "fo3coop/version.h"

/*
 * Protocol v1 — the wire layouts. Meaning and rules live in docs/ARCHITECTURE.md §8.
 *
 * Every message is [u8 type][fields...], little-endian. Each struct below knows its type, its
 * channel, and how to write/read its fields; encode()/decode() add and check the type byte and
 * refuse trailing bytes. The sender's slot is never trusted from a payload: the server fills it
 * in from the connection.
 */

namespace fo3coop {

enum class Channel : uint8_t { Control = 0, World = 1, State = 2 };
inline constexpr uint8_t kChannelCount = 3;

enum class Msg : uint8_t {
  Hello = 1,
  Welcome = 2,
  Reject = 3,
  PlayerJoined = 4,
  PlayerLeft = 5,
  SessionState = 6,
  HostStatus = 7,

  SnapshotRequest = 10,
  SnapshotBegin = 11,
  SnapshotChunk = 12,
  SnapshotEnd = 13,
  SnapshotAbort = 14,
  Loaded = 15,
  CatchUpDone = 16,

  EventPropose = 20,
  EventCommit = 21,
  ContainerOpen = 22,
  ContainerGrant = 23,
  ContainerClose = 24,
  CellPresence = 25,
  CellOwner = 26,

  PlayerState = 30,
  PlayerLook = 31,
  Talk = 32,
  NpcSync = 33,
  Party = 34,

  CharacterRecord = 35,
  Interact = 36,
  Combat = 37,
  PropMotion = 38,
  WorldClock = 39,
};

enum class Role : uint8_t { Guest = 0, Host = 1 };

enum class RejectReason : uint8_t {
  ProtocolMismatch = 1,
  Incompatible = 2,
  Full = 3,
  BadHostToken = 4,
  HostAlreadyPresent = 5,
  AlreadyConnected = 6,
  Malformed = 7,
};

// Where a client is in the session (ARCHITECTURE §4).
enum class Phase : uint8_t {
  Handshake = 0,
  Waiting = 1,   // connected; the host is not in a world guests can join yet
  Transfer = 2,  // receiving the host's world snapshot
  Loading = 3,   // snapshot received; the game is loading it
  CatchUp = 4,   // replaying events newer than the snapshot
  Live = 5,
  Ended = 6,     // the session is over (host left); go back to the main menu
};

// World event kinds. Payload layouts are owned by the game side; the server only orders them.
// Every kind is an idempotent "X is now Y" assignment (ARCHITECTURE §5).
enum class EventKind : uint16_t {
  Test = 0,  // bots and tests
  QuestStage = 1,
  DoorOpen = 2,
  Lock = 3,  // unlocked for good (LockEvent)
  RefEnabled = 4,
  Container = 5,
  RefCreated = 6,
  ActorDead = 7,
  Global = 8,
  QuestStart = 9,
  QuestComplete = 10,
  QuestObjective = 11,
  PropRest = 12,
  LeveledPick = 13,  // the host's pick of a leveled actor (LeveledPickEvent)
};
inline constexpr uint16_t kMaxEventKind = static_cast<uint16_t>(EventKind::LeveledPick);

// Compact payloads for quest events (carried inside EventPropose/EventCommit).
struct QuestStageEvent {
  uint32_t questId = 0;
  uint16_t stage = 0;
  std::vector<uint8_t> encode() const {
    ByteWriter w;
    w.u32(questId);
    w.u16(stage);
    return w.take();
  }
  static bool decode(const std::vector<uint8_t>& v, QuestStageEvent& out) {
    ByteReader r(v);
    return r.u32(out.questId) && r.u16(out.stage) && r.done();
  }
};

struct QuestIdEvent {
  uint32_t questId = 0;
  std::vector<uint8_t> encode() const {
    ByteWriter w;
    w.u32(questId);
    return w.take();
  }
  static bool decode(const std::vector<uint8_t>& v, QuestIdEvent& out) {
    ByteReader r(v);
    return r.u32(out.questId) && r.done();
  }
};

// EventKind::ActorDead: this NPC is dead in the proposer's world, so it is dead for everyone
// (death_sync.h).
struct ActorDeadEvent {
  uint32_t refId = 0;
  uint8_t killer = 0;  // the player who landed the last hit (kNoSlot: none, or not known)
  // Where it fell in the proposer's world (protocol 13): the other worlds kill their copy there,
  // so the corpse lies in the same place for everyone.
  bool hasPlace = false;
  PropPlace place;
  std::vector<uint8_t> encode() const {
    ByteWriter w;
    w.u32(refId);
    w.u8(killer);
    w.u8(hasPlace ? 1 : 0);
    if (hasPlace) {
      w.u32(place.cell);
      w.u32(place.worldspace);
      for (float v : place.pos) w.f32(v);
      for (float v : place.rot) w.f32(v);
    }
    return w.take();
  }
  static bool decode(const std::vector<uint8_t>& v, ActorDeadEvent& out) {
    ByteReader r(v);
    uint8_t has = 0;
    if (!(r.u32(out.refId) && r.u8(out.killer) && r.u8(has)) || has > 1) return false;
    out.hasPlace = has != 0;
    out.place = PropPlace{};
    if (out.hasPlace) {
      if (!(r.u32(out.place.cell) && r.u32(out.place.worldspace))) return false;
      for (float& f : out.place.pos)
        if (!r.f32(f)) return false;  // finite only
      for (float& f : out.place.rot)
        if (!r.f32(f)) return false;
    }
    return r.done();
  }
};

// EventKind::DoorOpen: a player moved this door, and it now rests open (or closed) for everyone
// (door_sync.h).
struct DoorOpenEvent {
  uint32_t refId = 0;
  bool open = false;
  std::vector<uint8_t> encode() const {
    ByteWriter w;
    w.u32(refId);
    w.u8(open ? 1 : 0);
    return w.take();
  }
  static bool decode(const std::vector<uint8_t>& v, DoorOpenEvent& out) {
    ByteReader r(v);
    uint8_t open = 0;
    if (!(r.u32(out.refId) && r.u8(open) && r.done()) || open > 1) return false;
    out.open = open != 0;
    return true;
  }
};

// EventKind::Lock: this door, container or terminal was unlocked in the proposer's world, so it is
// unlocked for everyone (lock_sync.h). Only unlocks travel: nothing is locked again.
struct LockEvent {
  uint32_t refId = 0;
  std::vector<uint8_t> encode() const {
    ByteWriter w;
    w.u32(refId);
    return w.take();
  }
  static bool decode(const std::vector<uint8_t>& v, LockEvent& out) {
    ByteReader r(v);
    return r.u32(out.refId) && r.done();
  }
};

// EventKind::LeveledPick: the leveled actor `refId` is `pick` (the NPC_ or CREA its leveled list
// gave it) in the host's world, so in every world (leveled_sync.h).
struct LeveledPickEvent {
  uint32_t refId = 0;
  uint32_t pick = 0;
  std::vector<uint8_t> encode() const {
    ByteWriter w;
    w.u32(refId);
    w.u32(pick);
    return w.take();
  }
  static bool decode(const std::vector<uint8_t>& v, LeveledPickEvent& out) {
    ByteReader r(v);
    return r.u32(out.refId) && r.u32(out.pick) && r.done();
  }
};

// EventKind::PropRest: a loose object came to rest here after someone moved it, and lies here for
// everyone (prop_sync.h). A corpse is one too (protocol 17): its place is where its body (its head
// bone) is, not its reference, and its rotation is not applied.
struct PropRestEvent {
  uint32_t refId = 0;
  PropPlace place;
  std::vector<uint8_t> encode() const {
    ByteWriter w;
    w.u32(refId);
    w.u32(place.cell);
    w.u32(place.worldspace);
    for (float v : place.pos) w.f32(v);
    for (float v : place.rot) w.f32(v);
    return w.take();
  }
  static bool decode(const std::vector<uint8_t>& v, PropRestEvent& out) {
    ByteReader r(v);
    if (!(r.u32(out.refId) && r.u32(out.place.cell) && r.u32(out.place.worldspace))) return false;
    for (float& f : out.place.pos)
      if (!r.f32(f)) return false;  // finite only
    for (float& f : out.place.rot)
      if (!r.f32(f)) return false;
    return r.done();
  }
};

enum class QuestObjectiveOp : uint8_t {
  Displayed = 0,
  Completed = 1,
};

struct QuestObjectiveEvent {
  uint32_t questId = 0;
  uint32_t index = 0;
  QuestObjectiveOp op = QuestObjectiveOp::Displayed;
  bool value = true;
  std::vector<uint8_t> encode() const {
    ByteWriter w;
    w.u32(questId);
    w.u32(index);
    w.u8(static_cast<uint8_t>(op));
    w.boolean(value);
    return w.take();
  }
  static bool decode(const std::vector<uint8_t>& v, QuestObjectiveEvent& out) {
    ByteReader r(v);
    uint8_t op = 0;
    if (!r.u32(out.questId) || !r.u32(out.index) || !r.u8(op) || op > 1 || !r.boolean(out.value) || !r.done()) return false;
    out.op = static_cast<QuestObjectiveOp>(op);
    return true;
  }
};

inline constexpr uint8_t kNoSlot = 0;  // slots are 1..kMaxPlayers
inline constexpr size_t kMaxNameLen = 32;
inline constexpr size_t kMaxIdLen = 64;
inline constexpr size_t kMaxTokenLen = 64;
inline constexpr size_t kMaxDetailLen = 2048;
inline constexpr size_t kMaxCells = 64;

struct PlayerInfo {
  uint8_t slot = kNoSlot;
  bool isHost = false;
  std::string playerId;
  std::string name;
  void write(ByteWriter& w) const;
  bool read(ByteReader& r);
};

struct Hello {
  static constexpr Msg kType = Msg::Hello;
  uint16_t protocol = kProtocolVersion;
  std::string modVersion;
  Role role = Role::Guest;
  std::string hostToken;
  std::string playerId;
  std::string playerName;
  CompatProfile compat;
  void write(ByteWriter& w) const;
  bool read(ByteReader& r);
};

struct Welcome {
  static constexpr Msg kType = Msg::Welcome;
  uint8_t slot = kNoSlot;
  std::vector<PlayerInfo> players;  // everyone, you included
  void write(ByteWriter& w) const;
  bool read(ByteReader& r);
};

struct Reject {
  static constexpr Msg kType = Msg::Reject;
  RejectReason reason = RejectReason::Malformed;
  std::string detail;
  void write(ByteWriter& w) const;
  bool read(ByteReader& r);
};

struct PlayerJoined {
  static constexpr Msg kType = Msg::PlayerJoined;
  PlayerInfo player;
  void write(ByteWriter& w) const { player.write(w); }
  bool read(ByteReader& r) { return player.read(r); }
};

struct PlayerLeft {
  static constexpr Msg kType = Msg::PlayerLeft;
  uint8_t slot = kNoSlot;
  void write(ByteWriter& w) const { w.u8(slot); }
  bool read(ByteReader& r) { return r.u8(slot); }
};

struct SessionState {
  static constexpr Msg kType = Msg::SessionState;
  Phase phase = Phase::Waiting;
  std::string detail;
  void write(ByteWriter& w) const;
  bool read(ByteReader& r);
};

// Host → server, whenever it changes.
struct HostStatus {
  static constexpr Msg kType = Msg::HostStatus;
  bool inWorld = false;
  bool acceptsGuests = false;  // past Vault 101
  bool worldSync = false;      // guests load the host's world (M2+); false = each plays their own save
  std::string worldId;
  void write(ByteWriter& w) const;
  bool read(ByteReader& r);
  bool operator==(const HostStatus&) const = default;
};

struct SnapshotRequest {
  static constexpr Msg kType = Msg::SnapshotRequest;
  uint32_t transferId = 0;
  void write(ByteWriter& w) const { w.u32(transferId); }
  bool read(ByteReader& r) { return r.u32(transferId); }
};

struct SnapshotBegin {
  static constexpr Msg kType = Msg::SnapshotBegin;
  uint32_t transferId = 0;
  uint64_t seq = 0;  // last world event already in the snapshot
  uint32_t size = 0;
  uint32_t crc = 0;
  void write(ByteWriter& w) const;
  bool read(ByteReader& r);
};

struct SnapshotChunk {
  static constexpr Msg kType = Msg::SnapshotChunk;
  uint32_t transferId = 0;
  uint32_t offset = 0;
  std::vector<uint8_t> data;
  void write(ByteWriter& w) const;
  bool read(ByteReader& r);
};

struct SnapshotEnd {
  static constexpr Msg kType = Msg::SnapshotEnd;
  uint32_t transferId = 0;
  void write(ByteWriter& w) const { w.u32(transferId); }
  bool read(ByteReader& r) { return r.u32(transferId); }
};

struct SnapshotAbort {
  static constexpr Msg kType = Msg::SnapshotAbort;
  uint32_t transferId = 0;
  std::string reason;
  void write(ByteWriter& w) const;
  bool read(ByteReader& r);
};

struct Loaded {
  static constexpr Msg kType = Msg::Loaded;
  uint64_t seq = 0;
  void write(ByteWriter& w) const { w.u64(seq); }
  bool read(ByteReader& r) { return r.u64(seq); }
};

struct CatchUpDone {
  static constexpr Msg kType = Msg::CatchUpDone;
  uint64_t seq = 0;
  void write(ByteWriter& w) const { w.u64(seq); }
  bool read(ByteReader& r) { return r.u64(seq); }
};

struct EventPropose {
  static constexpr Msg kType = Msg::EventPropose;
  uint16_t kind = 0;
  std::vector<uint8_t> payload;
  void write(ByteWriter& w) const;
  bool read(ByteReader& r);
};

struct EventCommit {
  static constexpr Msg kType = Msg::EventCommit;
  uint64_t seq = 0;
  uint8_t origin = kNoSlot;
  uint16_t kind = 0;
  std::vector<uint8_t> payload;
  void write(ByteWriter& w) const;
  bool read(ByteReader& r);
};

struct ContainerOpen {
  static constexpr Msg kType = Msg::ContainerOpen;
  uint32_t ref = 0;
  void write(ByteWriter& w) const { w.u32(ref); }
  bool read(ByteReader& r) { return r.u32(ref); }
};

struct ContainerGrant {
  static constexpr Msg kType = Msg::ContainerGrant;
  uint32_t ref = 0;
  bool granted = false;
  uint8_t holder = kNoSlot;  // who has it (you, when granted)
  void write(ByteWriter& w) const;
  bool read(ByteReader& r);
};

struct ContainerClose {
  static constexpr Msg kType = Msg::ContainerClose;
  uint32_t ref = 0;
  void write(ByteWriter& w) const { w.u32(ref); }
  bool read(ByteReader& r) { return r.u32(ref); }
};

struct CellPresence {
  static constexpr Msg kType = Msg::CellPresence;
  bool paused = false;
  std::vector<uint32_t> cells;  // cells this client has loaded
  void write(ByteWriter& w) const;
  bool read(ByteReader& r);
};

struct CellOwner {
  static constexpr Msg kType = Msg::CellOwner;
  uint32_t cell = 0;
  uint8_t owner = kNoSlot;
  void write(ByteWriter& w) const;
  bool read(ByteReader& r);
};

// The game's actor movement flags (Actor::GetMovementFlags, RE-NOTES "Animation"), sent as-is.
namespace move {
inline constexpr uint16_t kForward = 0x0001;
inline constexpr uint16_t kBackward = 0x0002;
inline constexpr uint16_t kLeft = 0x0004;
inline constexpr uint16_t kRight = 0x0008;
inline constexpr uint16_t kWalking = 0x0100;
inline constexpr uint16_t kRunning = 0x0200;
inline constexpr uint16_t kSneaking = 0x0400;
inline constexpr uint16_t kSwimming = 0x0800;
}  // namespace move

// PlayerState::flags.
namespace pstate {
inline constexpr uint8_t kPvp = 0x01;  // this player accepts PvP damage (and deals it to others who do)
inline constexpr uint8_t kDowned = 0x02;  // down instead of dead (0.2.3): a teammate can help them up
}  // namespace pstate

// No weapon action (PlayerState / NpcPose ::weaponAction): otherwise an animation group index
// (0..182) whose sequence type is the weapon's: firing, reloading, a jam, a throw, aiming.
inline constexpr uint8_t kNoWeaponAction = 0xFF;

struct PlayerState {
  static constexpr Msg kType = Msg::PlayerState;
  uint8_t slot = kNoSlot;  // filled in by the server
  uint32_t timeMs = 0;  // the sender's clock (GetTickCount), for interpolation on the receiving side
  uint32_t worldspace = 0;
  uint32_t cell = 0;
  float pos[3] = {0, 0, 0};
  float rotX = 0;  // pitch, radians
  float rotZ = 0;  // heading, radians
  uint16_t moveFlags = 0;  // move::*
  uint8_t weaponState = 0;  // 1: weapon drawn
  uint8_t health = 0;  // 0..255 of max
  uint8_t flags = 0;   // pstate::*
  uint8_t weaponAction = kNoWeaponAction;  // the weapon animation group last started (fire, reload...)
  uint8_t weaponActionSeq = 0;             // bumps on every start, so a repeat is news too
  void write(ByteWriter& w) const;
  bool read(ByteReader& r);
};

inline constexpr size_t kMaxFaceValues = 64;   // FaceGen arrays: 50 / 30 / 50 in the vanilla races
inline constexpr size_t kMaxLookForms = 32;    // head parts, equipped items

// What a player looks like: their character's base form (race, face, hair) and what they wear.
// Sent reliably when a player goes Live and whenever it changes; the server keeps the latest one
// and hands it to players who arrive later. Form ids are load-order ids (the compat gate makes
// them the same for everyone).
struct PlayerLook {
  static constexpr Msg kType = Msg::PlayerLook;
  uint8_t slot = kNoSlot;  // filled in by the server
  bool female = false;
  uint32_t race = 0;
  uint32_t hair = 0;
  uint32_t eyes = 0;
  uint32_t hairColor = 0;  // RGBA as the game stores it
  float hairLength = 0;
  float height = 1;
  float weight = 50;
  float scale = 1;  // TESObjectREFR::scale (child/teenage/adult scaling)
  std::vector<uint32_t> headParts;
  std::vector<float> faceGeometry;   // FGGS: symmetric shape
  std::vector<float> faceAsymmetry;  // FGGA
  std::vector<float> faceTexture;    // FGTS
  std::vector<uint32_t> equipped;    // armor, clothing and the weapon in hand
  uint32_t pillColor = 0;            // 0 = auto (cyan party / amber other), else 0x00RRGGBB
  void write(ByteWriter& w) const;
  bool read(ByteReader& r);
  bool operator==(const PlayerLook&) const = default;
};

// Conversations (ARCHITECTURE §9.6). One player talks to an NPC at a time: the server holds the NPC
// for them from Begin to End, tells everyone, and answers Busy to anyone else who tries.
enum class TalkKind : uint8_t {
  Begin = 0,  // slot started talking to npc
  Line = 1,   // a line of that conversation: speaker 0 = the NPC, 1 = the player
  End = 2,    // slot stopped talking to npc (also sent by the server when they leave)
  Busy = 3,   // server → one client: npc is already talking to `slot`
};

inline constexpr size_t kMaxTalkText = 1024;

struct Talk {
  static constexpr Msg kType = Msg::Talk;
  uint8_t slot = kNoSlot;  // who talks (filled in by the server; for Busy, who holds the NPC)
  TalkKind kind = TalkKind::Begin;
  uint32_t npc = 0;        // the NPC's reference id
  uint8_t speaker = 0;     // Line only
  std::string npcName;     // Begin only, for the other players' overlay
  std::string text;        // Line only
  void write(ByteWriter& w) const;
  bool read(ByteReader& r);
};

inline constexpr size_t kMaxNpcBatch = 32;

// The seven limb conditions (actor values 0x19..0x1F: head, torso, left/right arm, left/right
// leg, brain), in that order.
inline constexpr size_t kLimbCount = 7;
inline constexpr uint8_t kNoLimb = 0xFF;

// NpcPose::flags.
namespace npcflag {
inline constexpr uint8_t kDead = 0x01;
inline constexpr uint8_t kInCombat = 0x02;
inline constexpr uint8_t kHostile = 0x04;  // in combat, and would attack the host: fair game for companions
}  // namespace npcflag

inline constexpr uint16_t kFullHealth = 0xFFFF;

struct NpcPose {
  uint32_t refId = 0;
  float pos[3] = {0, 0, 0};
  float rotX = 0;  // head/look pitch (radians)
  float rotZ = 0;  // body heading (radians)
  uint16_t moveFlags = 0;
  uint8_t weaponState = 0;
  uint8_t flags = 0;                // npcflag::*
  uint16_t health = kFullHealth;    // current health as a fraction of max (0..kFullHealth)
  uint8_t killer = kNoSlot;         // dead only: the player who landed the killing blow, if any
  uint8_t weaponAction = kNoWeaponAction;  // as PlayerState::weaponAction
  uint8_t weaponActionSeq = 0;
  uint8_t limbs[kLimbCount] = {255, 255, 255, 255, 255, 255, 255};  // each condition, 0..255 of max
};

// Host → Guests: live positions, facing, locomotion, weapon actions, health, limbs and deaths of
// the non-dynamic NPCs around the host (its cell, or every loaded cell outside), friendly and
// hostile, so everyone sees them in the same spot in the same state. Corpses from before the
// session are part of it too. Inventories are not: every player loots their own copy.
struct NpcBatch {
  static constexpr Msg kType = Msg::NpcSync;
  uint32_t timeMs = 0;
  uint32_t worldspace = 0;
  uint32_t cell = 0;
  std::vector<NpcPose> npcs;
  void write(ByteWriter& w) const;
  bool read(ByteReader& r);
};

inline constexpr size_t kMaxPropMotion = 16;

struct PropPose {
  uint32_t refId = 0;
  float pos[3] = {0, 0, 0};
  float rot[3] = {0, 0, 0};  // radians, as TESObjectREFR keeps them
};

// Any player → the others: the loose objects moving in the sender's world right now (carried,
// pushed, rolling, falling), about 20 times a second, so the others see them move instead of
// jumping once they stop. Unreliable; the PropRest event still says where each one ends up. A
// dragged corpse is one too (protocol 17), its pose its body.
struct PropMotion {
  static constexpr Msg kType = Msg::PropMotion;
  uint8_t slot = kNoSlot;  // filled in by the server
  uint32_t timeMs = 0;     // the sender's clock, as PlayerState::timeMs
  uint32_t worldspace = 0;
  uint32_t cell = 0;       // the sender's cell (interiors: where every prop listed is)
  std::vector<PropPose> props;
  void write(ByteWriter& w) const;
  bool read(ByteReader& r);
};

// Host → Guests, once a second and at once when its clock jumps: the host's clock and sky, which
// are everyone's (world_clock.h, protocol 17). Unreliable: the next one is a second away.
struct WorldClock {
  static constexpr Msg kType = Msg::WorldClock;
  float gameHour = 0;   // 0..24
  float daysPassed = 0;
  float timeScale = 30;
  uint32_t worldspace = 0;  // the host's, 0 inside
  uint32_t weather = 0;     // the host sky's weather (TESWeather id), 0 none
  void write(ByteWriter& w) const;
  bool read(ByteReader& r);
};

// Party system: players can form independent parties so each party shares quests together without
// interfering with solo players or other parties in the same session.
enum class PartyOp : uint8_t {
  Create = 0,   // client -> server: create a party led by self
  Invite = 1,   // client -> server (targetSlot); server -> target (fromSlot = leader)
  Accept = 2,   // client -> server: accept pending invite from targetSlot (leader)
  Decline = 3,  // client -> server: decline pending invite from targetSlot (leader)
  Leave = 4,    // client -> server: leave current party
  Kick = 5,     // client -> server: leader kicks targetSlot; server -> target: kicked notification
  Sync = 6,     // server -> clients: authoritative slot -> partyId map (partyId = leader slot, 0 = solo)
};

struct PartyEntry {
  uint8_t slot = kNoSlot;
  uint8_t partyId = 0;  // 0 = solo, otherwise the leader's slot
};

struct PartyMsg {
  static constexpr Msg kType = Msg::Party;
  PartyOp op = PartyOp::Sync;
  uint8_t fromSlot = kNoSlot;
  uint8_t targetSlot = kNoSlot;
  std::vector<PartyEntry> members;  // Sync only
  void write(ByteWriter& w) const;
  bool read(ByteReader& r);
};

struct CharacterRecord {
  static constexpr Msg kType = Msg::CharacterRecord;
  std::vector<uint8_t> blob;
  void write(ByteWriter& w) const { w.blob(blob); }
  bool read(ByteReader& r) { return r.blob(blob, kMaxRecordBytes); }
};

inline constexpr size_t kMaxTradeItems = 128;

enum class InteractOp : uint8_t {
  TradeRequest = 0,  // A -> B: asks to open official Barter trade
  TradeAccept = 1,   // B -> A: accepted; carries B's tradable items (giveItems) and caps
  TradeDecline = 2,  // B -> A or A -> B: declined or cancelled
  TradeOffer = 3,    // A -> B: BarterMenu result: giveItems (A->B), takeItems (B->A), caps (signed: >0 A pays B)
  TradeConfirm = 4,  // B -> A: confirmed atomic trade execution (matches tradeId)
  TradeBusy = 5,     // B -> A: target is in a cutscene or modal menu
  HealStimpak = 6,   // A -> B: A used a Stimpak on B (caps field carries HP restored)
  Emote = 7,         // A -> all/B: wave/salute animation
  Revive = 8,        // A -> B: A used a Stimpak on B, who is down: B gets up
};

struct TradeItem {
  uint32_t formId = 0;
  uint32_t count = 0;
  bool operator==(const TradeItem&) const = default;
};

struct InteractMsg {
  static constexpr Msg kType = Msg::Interact;
  InteractOp op = InteractOp::TradeRequest;
  uint8_t fromSlot = kNoSlot;    // filled in by the server
  uint8_t targetSlot = kNoSlot;  // 0 = broadcast (Emote), otherwise target slot
  uint32_t tradeId = 0;
  int32_t caps = 0;
  std::vector<TradeItem> giveItems;
  std::vector<TradeItem> takeItems;
  void write(ByteWriter& w) const;
  bool read(ByteReader& r);
};

// Combat (ARCHITECTURE §5 "Damage"): a hit is decided where it lands and applied by the victim's
// authority. The host owns the NPCs it streams; every player owns their own character. Damage is
// the raw amount the game computed for the hit, before the victim's difficulty multiplier, which
// the victim's authority applies itself.
enum class CombatOp : uint8_t {
  NpcHit = 0,     // guest → host: I hit host-synced NPC `ref`; the server sends it to the host
  PlayerHit = 1,  // → `targetSlot`: you were hit, by the host's NPC `ref` or, when ref == 0, by player fromSlot (PvP)
};

// CombatMsg::flags.
namespace hitflag {
inline constexpr uint8_t kCompanion = 0x01;  // NpcHit: dealt by the sender's companion (no kill credit)
}  // namespace hitflag

inline constexpr float kMaxHitDamage = 100000.0f;

struct CombatMsg {
  static constexpr Msg kType = Msg::Combat;
  CombatOp op = CombatOp::NpcHit;
  uint8_t fromSlot = kNoSlot;    // filled in by the server
  uint8_t targetSlot = kNoSlot;  // PlayerHit: the victim. NpcHit: ignored
  uint32_t ref = 0;              // NpcHit: the victim NPC. PlayerHit: the attacking NPC, 0 for a player
  float health = 0;              // damage to health (>= 0)
  float fatigue = 0;             // damage to fatigue (>= 0)
  uint8_t limb = kNoLimb;        // a limb that took damage too (0..kLimbCount-1)
  float limbDamage = 0;          // how much, as a fraction of that limb's max condition (0..1)
  uint8_t flags = 0;             // hitflag::*
  void write(ByteWriter& w) const;
  bool read(ByteReader& r);
};

template <class M>
std::vector<uint8_t> encode(const M& m) {
  ByteWriter w;
  w.u8(static_cast<uint8_t>(M::kType));
  m.write(w);
  return w.take();
}

template <class M>
bool decode(const uint8_t* p, size_t n, M& out) {
  ByteReader r(p, n);
  uint8_t type = 0;
  if (!r.u8(type) || type != static_cast<uint8_t>(M::kType)) return false;
  return out.read(r) && r.done();
}

template <class M>
bool decode(const std::vector<uint8_t>& v, M& out) {
  return decode(v.data(), v.size(), out);
}

inline std::optional<Msg> peekType(const uint8_t* p, size_t n) {
  if (n == 0) return std::nullopt;
  return static_cast<Msg>(p[0]);
}

// The channel each message travels on (ARCHITECTURE §8).
Channel channelOf(Msg m);
const char* nameOf(RejectReason r);
const char* nameOf(Phase p);

}  // namespace fo3coop
