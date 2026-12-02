# FO3 Co-op — Roadmap

Each milestone ends playable or testable, with an acceptance checklist. A milestone is done when
every box is ticked on two real PCs (or by the automated tests, where marked 🤖). Nothing from a
later milestone starts while an earlier one has open bugs of the "weird" kind.

Rough sizes assume evenings and weekends; reverse engineering is the unknown.

---

## M0 — Spine (foundation)  ·  ~1–2 weeks

The pipe from game to game, with nothing visible yet beyond notifications.

- [x] Repo, CMake (Win32), pinned dependencies (ENet, doctest), tests in CTest
- [x] Protocol v1: codec + message catalog 🤖
- [x] Server: handshake, compatibility gate, waiting → transfer → catch-up flow, world event
      log, cell ownership, container locks, character records on disk 🤖
- [x] Bot client + integration test over real ENet 🤖
- [x] FOSE plugin skeleton: version check, inert without a session, logging, net thread,
      handshake, FOSE save/load events, main-thread tick
- [x] Launcher: `doctor`, `host`, `join`, JSONL session events
- [x] Build clean at `/W4`, 25 test cases green; server + host bot + 2 guest bots over real ENet
      (8 MB world, 0 gaps, 0 malformed) 🤖
- [x] **On a real PC:** `scripts\setup-game.ps1` (Anniversary Patcher delta + FOSE + plugin +
      load order), `fo3coop doctor` green
- [x] Plugin loads in game (FOSE loads it from the patched exe with no loader), compat profile
      identical in both instances, tick running on the thread that loaded the plugin
- [x] Fallout 3 refuses a second copy (mutex + window search): `--dev-multi` lifts it for testing
      (RE-NOTES, "Single instance"); two instances connect and are admitted
- [x] Two instances on one PC (`scripts\two-instances.ps1`): both Live after loading a save, each
      log shows the other's position (2026-12-02, same cell, rtt 1 ms)
- [ ] Same with a save that has a `.fose` cosave (exercises the `LoadGame` fix)
- [ ] Two PCs: host and guest connect through LAN / VPN; each sees "X joined" in game
- [ ] Compat gate: a guest without one DLC gets a clear rejection naming it

## M1 — Ghosts  ·  ~3–5 weeks (RE heavy)

See each other walk around the Capital Wasteland.

- [x] RE: main-loop hook (replaces the timer tick; timer kept as fallback), save hook before the
      write, actor create/delete, `SetPos`/`SetAngle`, restrain/ghost (RE-NOTES "Puppets")
- [ ] RE: cell attach/detach, movement flags → animation, equip/unequip
- [x] Puppet actor: chargen preset NPC (no script, no AI) placed at the player, restrained and
      ghosted; removed before every save, recreated on the next frame; leftovers purged after loads
- [x] `PlayerState` 20 Hz → interpolation buffer (100 ms, sender's clock, drift-tolerant) →
      puppet transform; 10 motion test cases 🤖
- [x] In game (two instances, Vault 101): both puppets spawn, follow within 0.1 units, hold still
      through a 0.5 s hitch
- [ ] Verified: no puppet in the host's save (save with a puppet present, reload, purge log)
- [x] Walk/run/sneak/strafe animations; weapon out/away; appearance, scale & equipment mirrored
- [x] Puppets follow across interiors/exteriors and worldspaces; hidden when not in your cell
- [x] 3D nametag anchored to `Bip01 Head`, native compass pill, and native Pip-Boy `DATA -> Online` tab (Party + Fast Travel)
- [ ] Checklist: walk side by side 10 min through Megaton and Springvale — no jitter, no
      floating, no T-pose, no puppet in the host's save afterwards

## M2 — One world  ·  ~4–6 weeks

Guests play in the host's world with their own persistent characters.

- [ ] World id in the host's cosave
- [ ] Snapshot: host saves on request, chunked transfer, CRC check, guest loads it
- [ ] Character record: capture (appearance, SPECIAL, skills, perks, level/XP, karma, inventory,
      equipment, health, position) and apply over the snapshot's player
- [ ] First-time guest: race/face menu, SPECIAL book, tag skills, name; spawn next to host
- [ ] Catch-up from `seq`; join while the host is fighting does not break anything
- [ ] Save/load locks (guests never save; host loading ends the session); host autosave 10 min
- [ ] Join gate: host past Vault 101 (MQ03 done)
- [ ] Checklist: guest joins, plays 30 min, leaves, rejoins → same character, same inventory,
      at the same place; host reloads the world next day → guests' records intact

## M3 — Fight together  ·  ~6–8 weeks (RE heavy)

- [ ] Cell ownership live: owner runs AI, others drive actors from the stream; handoff on unload
      and on pause carries the last full state
- [ ] Hostiles target any player (puppets in the player faction)
- [ ] Damage: attacker decides, victim applies; limb damage, crippling, knockdown
- [ ] Death of NPCs (one authority), corpse position settles for everyone
- [ ] Puppet fire animation + cosmetic projectiles; explosions and grenades
- [ ] Player downed → get up next to a teammate
- [ ] VATS disabled with a clear message
- [ ] Checklist: clear Super-Duper Mart with 3 players; nobody sees an enemy alive that another
      sees dead; no enemy ignores a guest; owner leaves mid-fight → fight continues

## M4 — Shared world interaction  ·  ~4–6 weeks

- [ ] Doors (open/close), locks and lockpicking, terminals unlocking things
- [ ] Items in the world: pick up (first request wins), drop, place
- [ ] Containers and corpses: one player at a time ("in use by Pau"), full contents on close
- [ ] Runtime-created refs with net ids (spawns, dropped items, placed mines)
- [ ] Audits for cell state + repair
- [ ] Checklist: two players loot the same room at once → no duplicated or vanished items over
      100 tries (🤖 bot soak for the server side)

## M5 — Quests  ·  ~6–10 weeks

- [ ] Stage / objective / completion replication, quest variables and globals by audit
- [ ] Dialogue: one player talks to an NPC at a time; others see the NPC busy
- [ ] Shared rewards (each player gets the quest reward) — verify on 10 main quests
- [ ] Policy per special sequence:
      - Tranquility Lane — the group enters together; guests not in the pod wait outside
      - Operation Anchorage — the simulation is entered by everyone at the pod or no one
      - Mothership Zeta — abduction pulls the whole group
      - Project Purity finale / Broken Steel continuation — host-led, guests follow
- [ ] Fast travel per player; time/weather/sleep from the host
- [ ] Checklist: play the main quest from Megaton to Rivet City with two players; audits report
      zero repairs on main-quest items (each repair found becomes a hook)

## M6 — Polish and robustness  ·  ongoing

- [ ] Real-time menus (Pip-Boy, containers, barter without pausing the world)
- [ ] Optional real-time VATS (no slow motion, accuracy assist)
- [ ] Debug overlay (net stats, owner of the ref under the crosshair, audit counters)
- [ ] Crash dumps and session recording for replaying bug reports
- [ ] Performance: 8 players in Megaton at 60 fps on a mid PC
- [ ] Approved mod list (bug fixes) with the compat gate enforcing it

## M7 — Anyone can host  ·  ~2 weeks

- [ ] Portable world folder (save + cosave + character records) for cloud/shared hosting
- [ ] Any friend can host the group's world with clean version conflict handling

---

## Visuals track (independent of co-op; see VISUALS.md)

- [x] Tier 0: DLDSR guide
- [x] Tier 1: ReShade 6.8 "Remaster" preset + `scripts\setup-visuals.ps1` (pinned, removable)
- [ ] Tier 1 in game: depth buffer verified with `DisplayDepth`, preset tuned in Megaton, the
      Mall and an interior; frame cost measured
- [ ] Tier 2: `fo3-rtx` — New Vegas RTX ported to Fallout 3 1.7.0.3 (address mapping, FOSE
      engine monitor, sky, Pip-Boy, DLC worldspaces); path tracing + DLSS SR/RR
