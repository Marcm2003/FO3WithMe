# FO3 Co-op — Architecture

This document is the source of truth. If the code disagrees with it, one of them is a bug: fix
the code, or change this document first and then the code.

## 1. What we are building

Online co-op for **Fallout 3 Game of the Year Edition (Steam)**, for a small group of friends
(2–4 players, designed for up to 8). No Fallout: New Vegas, no Tale of Two Wastelands. Sessions
run standalone over LAN, port-forwarding, or UDP mesh VPNs (such as Tailscale or WireGuard).

The bar is "no weird bugs". In practice that means four things, and every design decision below
serves one of them:

1. **One authority per piece of state.** For anything shared (a door, a quest stage, an NPC, a
   container) exactly one machine decides; everyone else applies what it decided. No two
   machines ever "both" do something and hope they agree.
2. **Same inputs.** Nobody joins with a different game build, script extender, plugin list or
   plugin file. The server refuses the join and says exactly what differs. The one exception is
   the six official masters: each game language ships its own copies (Fallout 3 keeps its text
   inside them) with the same records and FormIDs, so they only have to be present, in order.
3. **Joining starts from identical state.** A guest does not bring their own world: they load
   a fresh copy of the host's world and then replay what happened since. Every join (and every
   rejoin) resets drift to zero.
4. **Drift is detected and repaired, not hoped away.** Shared state is hashed and compared on a
   timer; when a guest disagrees with the authority, the authority's full state for that piece
   overwrites it, and the incident is logged so the root cause gets fixed.

### Non-goals (v1)

Free-for-all PvP (players can hurt each other only when both turned PvP on in Pip-Boy → DATA →
Online), public servers, more than 8 players, arbitrary mod lists (v1 = vanilla + the five DLCs,
later an explicit approved list), VATS slow motion, synchronized cinematic camera sequences,
saving or loading by guests, and dropping in before the host has left Vault 101.

## 2. Platform base

| Layer | Choice | Why |
|---|---|---|
| Game | Fallout 3 GOTY, Steam or GOG | What the group owns. |
| Executable | **1.7.0.3**, produced from Steam's 1.7.0.4 or GOG's 1.7.0.3 by the *Fallout Anniversary Patcher* (Nexus 24913) | Steam's October 2021 update (1.7.0.4, GFWL removed, rebuilt with VS2019) broke every script extender. The patcher turns it back into 1.7.0.3 without GFWL and makes it load FOSE by itself. Its GOG delta (a few hundred bytes) gives the very same file, so the session's exe check lets Steam and GOG players play together. FOSE's own site points to it. |
| Script extender | **FOSE 1.3 beta 2** (`fose_1_7.dll`) | Supports only 1.7.0.3, includes the NVSE-style messaging interface (load/save/new-game/exit events). Installed from its official site — its readme asks mods not to bundle it. |
| Our code in the game | `fo3coop_fose.dll`, a FOSE plugin in `Data\FOSE\Plugins` | Loaded by FOSE; **completely inert unless a session started it** (no `FO3COOP_ROLE` in the environment = solo play is untouched). |
| Language | C++20, MSVC, **Win32 (x86)** | `Fallout3.exe` is 32-bit and its classes are C++ with `thiscall` methods and vtables. Server and tools share the same code and build (one toolchain, one protocol implementation). |
| Transport | **ENet 1.3.18** over UDP | Reliable-ordered and unreliable-sequenced channels, fragmentation, RTT, tiny. MTU capped at 1200 so UDP relays and VPN tunnels never split our datagrams twice. |

Addresses for 1.7.0.3 come from FOSE's sources (`PlayerCharacter** 0x0107A104`,
`QueueUIMessage 0x0061B850`, `LookupFormByID 0x00455190`, …) and from our own reverse
engineering, logged with evidence in [RE-NOTES.md](RE-NOTES.md). The plugin refuses to load on
any other runtime.

## 3. Processes

```
 HOST PC                                                    GUEST PC
 ───────                                                    ────────
 fo3coop.exe host                                           fo3coop.exe join --server <host>:7850
   │ starts                                                   │ starts
   ├──► fo3coop-server.exe :7850  ◄─────── UDP ──────────►    │
   │        ▲  (authoritative session)                        │
   │        │ 127.0.0.1:7850                                  ▼
   └──► Fallout3.exe + FOSE                                 Fallout3.exe + FOSE + fo3coop_fose.dll
        + fo3coop_fose.dll
```

- **`fo3coop.exe` (launcher)** — standalone CLI launcher (also supports external launcher
  integration via environment variables). `doctor` checks an install and repairs what is missing;
  `host` starts the server and the game; `join` starts the game pointed at a host address. It
  passes session parameters through environment variables and kills the server when the host's
  game exits.
- **`fo3coop-server.exe`** — runs on the host's PC, next to the host's game. It owns the session:
  who is in, compatibility, ordering of world events, cell ownership, container locks, snapshot
  transfer and the guests' character records. It never touches game memory, so it is fully
  testable headless.
- **`fo3coop_fose.dll`** — the game side. Reads and writes game state on the game's main thread;
  networking runs on its own thread and talks to the game thread through queues only.

The host's own game is just another client with the `host` role (it is the *world authority*,
see §5). There is one code path for every client, so a bug cannot hide in a host-only branch.

### External launcher contract

External launchers or scripts can drive `fo3coop.exe` without CLI arguments by setting:

| Variable | Meaning |
|---|---|
| `FO3COOP_NET` | `host` or `client` |
| `FO3COOP_NET_PORT` | host: UDP port the server listens on; client: local/bridge UDP port |
| `FO3COOP_PLAYER_ID` | stable player id — keys the character record |
| `FO3COOP_PLAYER_NAME` | display name shown in-game |

The launcher forwards these to the plugin as `FO3COOP_ROLE` (`host`/`guest`),
`FO3COOP_SERVER` (`host:port`), `FO3COOP_HOST_TOKEN` (random, host only), and
`FO3COOP_EVENTS` (path of `fo3coop-events.jsonl`). Session events are emitted as one JSON object
per line: `{"event":"joining","player":2,"name":"Pau"}`.

## 4. Session lifecycle

```
guest:  Connecting ─► Handshake ─► Waiting ─► Transfer ─► Loading ─► CatchUp ─► Live
                          │ reject (compat, full, bad token, version)
                          ▼
                       Rejected (message shown, game stays at main menu)
```

1. **Handshake.** Every client sends `Hello`: protocol version, mod build, role, player id/name,
   host token (host only) and its **compatibility profile**: CRC32 + size of `Fallout3.exe`,
   FOSE version, and the ordered plugin list with CRC32 + size of every plugin file. The host's
   profile is the reference. A guest whose profile differs is rejected with the exact
   difference ("Mod.esp differs from the host's", "you have no Zeta.esm"). Official masters that
   differ only in their bytes (another language, a cleaned copy) pass (`compatDiff`).
2. **Waiting.** Until the host is in its world (and past Vault 101), guests wait at the main menu.
3. **Transfer.** The server asks the host for a snapshot. The host saves the world to
   `Saves\FO3Coop\<world>\snapshot.fos` (plus FOSE's `.fose` cosave), tags it with the last world
   event it had applied (`seq`), and streams it in 1 KiB chunks; the server forwards to the
   guest and checks size and CRC.
4. **Loading.** The guest loads the snapshot, then **applies its own character record** on top
   of the player (the save's player is the host's character): appearance, S.P.E.C.I.A.L.,
   skills, perks, level/XP, karma, inventory and equipment, health, position. A first-time guest
   goes through character creation instead (race/face, S.P.E.C.I.A.L. book, tag skills — the
   game's own menus) and appears next to the host.
5. **Catch-up.** The guest asks for every world event after `seq` and applies them in order.
6. **Live.** From here on: puppets for the other players, world events, actor ownership, audits.

Leaving: the guest's record is saved (it is saved every 30 s anyway), the guest's game returns to
the main menu. **When the host leaves, the session ends** for everyone (their copy of the world
is no longer authoritative) — no progress is lost: the world is the host's save, the characters
are records.

## 5. Authority — who decides what

| State | Authority | Replicated as |
|---|---|---|
| Who is in the session, compat reference | server | control messages |
| World event order (`seq`) | server | `WorldEvent` stream |
| Quest stages/flags, quest script variables, globals | **host** (world authority) | events + periodic audit |
| Game time, weather, sleep/wait | host | `TimeSync` every 2 s |
| Doors, locks, enabled/disabled refs, items in the world | first valid request, ordered by the server | idempotent events |
| Which raider (or creature) a leveled actor is | host | `LeveledPick` events |
| Containers (including corpses) | server lock: one player at a time | full contents on close |
| Refs created at runtime (`PlaceAtMe`, spawns) | the client that owns the cell | `RefCreated` with a **net id** |
| NPCs and creatures in a cell (AI, movement, health, death) | **cell owner** (one client per cell) | unreliable state + reliable death |
| Followers | their leader's client, wherever they are | as above |
| A player's own character | that player's client | `PlayerState` 20 Hz + character record |
| Damage | decided by the **attacker's** authority, applied by the **victim's** authority | `Damage` events |

### Cell ownership

Each client reports which cells it has loaded and whether it is paused (menu, loading screen).
For every loaded cell the server picks one **owner**: the current owner keeps it while it is
eligible (cell still loaded, not paused); otherwise the host if eligible, otherwise the player
who joined first. Ownership never moves for any other reason (hysteresis: no ping-pong). The
owner runs AI for the cell's actors and streams their state; everyone else turns AI off for
those actors and drives them from the stream. On handoff the old owner's last full state goes
with the grant, so the new owner starts from where the actor was.

### World events are idempotent state assignments

Every replicated world change is written as *"X is now Y"*, never *"change X by Δ"*:
`QuestStage(quest, stage)`, `DoorOpen(ref, true)`, `Lock(ref)` (unlocked for good),
`RefDisabled(ref)`, `Container(ref, full contents)`, `RefCreated(netId, base, cell, pos)`,
`ActorDead(ref)`, `PropRest(ref, cell, pos, rot)`, `LeveledPick(ref, pick)`. Applying an event twice, or applying one the snapshot already contained, is
harmless. That is what makes snapshot + replay safe with events still in flight, and what makes
reconnects boring. Later events win (by `seq`).

### Replicate at the engine primitive, not at the script

Fallout 3's logic is scripts (quest scripts, object scripts, dialogue result scripts), and all of
them run on every client. We do not try to run scripts in one place. Instead we hook the small
set of **engine primitives** scripts end up calling — set a stage, enable/disable, lock/unlock,
open a door, add/remove items in a non-player container, create a ref, kill an actor — and:

- on the authority, the primitive runs and is published;
- on a non-authority client, primitives on shared state are either published as a request (the
  server orders it and everyone applies it, including the requester) or suppressed when the
  authority will produce them anyway (e.g. `PlaceAtMe` on a non-owner).

Scripts that only touch the local player (`player.AddItem` as a quest reward) run on every
client and give every player the reward — which is the co-op behavior we want.

### Audits and repair

Every few seconds the authority sends hashes of its state per domain (each running quest's
stage + flags + script variables; globals; each loaded cell's door/lock/enable states). A client
whose hash differs asks for the full state of that item and overwrites its own. Every repair is
logged with what differed — a repair is a bug report, not a fix.

## 6. Players and puppets

- **Your player is always the real `PlayerRef` on your machine.** The others are **puppets**:
  actors created at runtime from a temporary clone of the `NPC_` base (FOSE temp clones are
  never written to saves), with the remote player's race/face/hair, AI off, in the player
  faction so enemies treat them like a player.
- **Movement:** `PlayerState` at 20 Hz (cell/worldspace, position, rotation, velocity, movement
  and weapon state, health). Receivers render 100 ms in the past and interpolate between
  snapshots; beyond 4 m of error they snap. Movement and weapon flags drive the puppet's own
  animation system, so animations come from the game, not from us.
- **Equipment** is mirrored with the same base forms (load order is identical by construction).
- **Shooting:** the puppet plays the fire animation and effects; its projectiles are cosmetic.
  The shooter's client decides hits.
- **Puppets never reach a save file.** Before every save (host autosave, snapshot) puppets are
  removed; they are recreated right after. Otherwise the world would collect ghost NPCs.

## 7. Rules that change single-player behavior

| Rule | Why |
|---|---|
| Guests cannot save or load; the host cannot load during a session (loading = ending it) | The host's save is the world. |
| The server makes the host autosave every 10 min and when the session ends | Progress is safe without anyone remembering. |
| Wait/sleep: only the host; time jumps for everyone | Game time is shared. |
| VATS disabled in v1 | Its slow motion cannot be local in a shared world. Real-time VATS is a later option. |
| Death → you go down for 10 s and get up next to the nearest teammate | The death screen would load a save. |
| Opening a menu still pauses *your* game; your cells' NPCs move to another owner while you are in it | Nobody waits for your Pip-Boy. Real-time menus are a later option (M6). |
| Guests can drop in only after the host has left Vault 101 | The vault's scripted childhood is single-player by design. |
| Special sequences (Tranquility Lane, Anchorage simulation, Zeta abduction, the finale) follow a per-sequence policy | Listed and decided in ROADMAP M5. |

## 8. Network protocol

ENet, one connection per client to the server. All messages: `u8 type` + little-endian fields,
strings as `u16 length + bytes`, every field bounds-checked on read (a malformed message is
dropped and counted, never trusted, never a crash). The sender's slot always comes from the
connection, never from the payload.

| Channel | Mode | Carries |
|---|---|---|
| 0 | reliable, ordered | control: hello/welcome/reject, joins/leaves, session state |
| 1 | reliable, ordered | world events, requests/grants, snapshot chunks, damage, audits, records |
| 2 | unreliable, sequenced | player and actor state |

Message catalog and field layouts: `shared/include/fo3coop/protocol.h` (the code is the spec for
layouts; this document is the spec for meaning). Bumping anything on the wire bumps
`kProtocolVersion`, and mismatched versions are rejected at the handshake.

Bandwidth budget per client: own state 20 Hz × ~48 B ≈ 1 KB/s; owned actors 10 Hz, only those
near another player; world events are rare. Four players fighting a camp stays under 40 KB/s.

## 9. Files on disk

| What | Where |
|---|---|
| World (the host's save) | the host's normal `Saves` folder; snapshots in `Saves\FO3Coop\<world>\` |
| World id | FOSE cosave of the host's save (generated the first time that save is hosted) |
| Character records | `Documents\My Games\Fallout3\FO3Coop\worlds\<world>\players\<player>.bin` on the host, written atomically (temp + rename) |
| Logs and crash dumps | `Documents\My Games\Fallout3\FO3Coop\logs\` on every PC |
| Session events | `fo3coop-events.jsonl` next to `fo3coop.exe` |

## 10. Testing

- **Unit tests** (doctest): byte codec, every message round trip, compatibility diff, cell
  ownership rules, event log and catch-up, container locks, the server's join flow driven
  through a fake transport with a fake clock.
- **Bots:** `fo3coop-bot` is a headless client — it handshakes, answers snapshot requests with
  synthetic data, walks, emits events, takes locks. The integration test runs the real server
  over real ENet with one host bot and three guest bots and checks invariants (every guest gets
  the identical snapshot; every client sees the same event order; no container ever has two
  holders; every cell has at most one owner).
- **Fault injection:** bots can drop and delay packets to exercise retransmits and handoffs.
- **In-game checklists** per milestone (ROADMAP), run on two PCs, with the plugin's debug log.
- **Crash dumps** from both the plugin and the server, so a crash is a file, not a story.

## 11. Known risks

| Risk | Mitigation |
|---|---|
| Actor/animation/combat internals of FO3 are barely mapped (FOSE maps forms, not actors) | Reverse-engineering track with evidence in RE-NOTES; New Vegas research (same engine) as a guide; use engine functions via FOSE's command table before raw addresses. |
| The patcher or FOSE disappear | Doctor checks hashes; we document exact versions; the patcher is a one-time step per PC. |
| Script side effects we did not hook | Audits catch the divergence and repair it; each repair names the quest/ref so the hook gets added. |
| Engine instability (FO3 on Windows 11) | Recommended stability setup fixed and identical for everyone, verified by the compat profile. |
| Puppets or temp forms leaking into saves | Removed before every save; a test loads the host's save and asserts no puppet survived. |
