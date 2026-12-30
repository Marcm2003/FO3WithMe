# FO3 Co-op — Roadmap

Each milestone ends playable or testable, with an acceptance checklist. A milestone is done when
every box is ticked on two real PCs (or by the automated tests, where marked 🤖). Nothing from a
later milestone starts while an earlier one has open bugs of the "weird" kind.

Rough sizes assume evenings and weekends; reverse engineering is the unknown.

The milestones below are the long-term plan. What actually ships goes by versions, in the order
players asked for things, so a version often takes items from several milestones. Each item
carries the version that shipped it. The Overseer bot shows this file in the Discord server, so
keep it true: update it in every release commit.

## Where we are

| Version | What it brought |
|---|---|
| 0.1.4 | First public alpha: launcher with Auto Setup, teammates in the world (appearance, gear, walk/run/sneak), Pip-Boy DATA → Online (party, quest sharing, fast travel to a teammate), compass markers and nametags, the host's NPCs move the same for everyone in its cell |
| 0.1.5 | Controller support in the Online tab; Linux and Steam Deck (Proton) with a native dedicated server |
| 0.1.6 | Trade, Stimpak healing, party invites and waving face to face; NPCs look up and down for everyone; safe cutscenes (Metro, Anchorage pod, Zeta, Tranquility Lane, Vault 101 intro) |
| 0.1.7 | Nametags locked on heads, teammates' conversations in a native dialogue box, Vault 101 fixes, marker colors, FOMOD installer |
| 0.1.8 | New Game in co-op; teammates in other cells listed and reachable by fast travel |
| 0.1.9 | Quest stages only move forward (no ping-pong between players) |
| 0.2.0 | Shared enemies (health, deaths, kill credit), enemies fight every player, opt-in PvP, weapons in hand |
| 0.2.1 | Fast travel fixed, NPCs fire for everyone, every loaded cell outside, limbs/fire/poison, the host's old corpses for guests, companions' hits count |
| 0.2.2 | A death in any player's world counts for everyone at once, shared doors (Vault gear doors too) and props, patrolling eyebots and travelling NPCs shared outside |
| 0.2.3 | Downed instead of dead while a teammate is up, deaths where the NPC fell, a teammate's weapon in their hands with their shots, reloads and aim, objects move for everyone while they move |
| 0.2.4 | Revive a teammate who is down with a Stimpak, a player who is down stays down (and is no longer stuck once up), shared locks, the host's pick of leveled NPCs for everyone |
| 0.2.5 | Teammate shots aim where they look, smooth walking/running animations without sliding, steady compass pills, and physics prop 3D tracking |
| 0.2.6 | GOG support (GOG and Steam players play together), Auto Setup under Wine, Linux package fixes |
| 0.2.7 | Dragged corpses move for everyone, the host's time of day and weather for everyone, V.A.T.S. off while playing together |
| 0.2.8 | The co-op logo and loading screen show without a mod manager's archive invalidation, the logo and Discord button on the right of the menus, a loading tip for every marker color |
| **0.2.9** | **In progress:** fixes from players' reports (teammates seen looking at the Pip-Boy, NPC looks, the tutorial quest, corpses killed in another world) |

## 0.2.2

- [x] Deaths are a union of every world: each player announces a corpse the moment they see it
      (`ActorDead` world events, with who landed the last hit), everyone kills it in their own
      world on the next frame (or once it loads) and the killer keeps the XP, late joiners get
      them in catch-up, nothing is resurrected, your own companion is spared (protocol 12)
- [x] Outside, persistent references (patrolling eyebots, travelling NPCs) are read from the
      worldspace's persistent cell too, so the host drives them and their deaths count
- [ ] In game: an NPC killed in the guest's world falls at once in the host's (an enemy did, in
      6 ms); an eyebot too; Jonas dead in one save is dead in the other
- [x] Doors: a door someone opens or closes moves the same way in every world as it starts to
      move (`DoorOpen` world events, the latest wins), the way `SetOpenState` does; the Vault
      gear doors count (protocol 12)
- [ ] In game: a door the guest opens opens for the host; the Vault 101 gear door opens for
      everyone
- [x] Props: a loose object (anything you can pick up, and the moveable statics: tires, carts,
      barrels, cones) that comes to rest away from where it lay is announced (`PropRest` world
      events, the latest wins) and put in the same place in every world (protocol 12)
- [ ] In game: a tire the guest kicks lies in the same spot for the host; a blast's scattered
      clutter ends up alike
- [ ] Dragged corpses: check in game whether a ragdoll's reference position follows it, then
      share corpses like props (moved to 0.2.3)

## 0.2.3

- [x] Downed instead of dead: while a teammate is still up, a killing blow leaves the player down
      instead of dead (essential, a flag never saved); a teammate who crouches next to them for 2 s
      helps them up, otherwise they get up after 30 s, next to a teammate when none is around.
      Teammates see them collapse. When every teammate is down too, death is death (protocol 13)
- [ ] In game: a player goes down and a teammate helps them up; one left alone gets up after 30 s
- [x] A death from another world happens where the NPC fell there (`ActorDead` carries the place,
      protocol 13), so corpses lie in the same spot; seen in 0.2.2: two raiders the host killed
      fell elsewhere for the guest
- [ ] In game: raiders the host kills lie in the same spot for the guest
- [x] The death scan and the NPC stream also walk the game's process lists (the actors with AI
      around the player), for the Megaton eyebot (persistent) that died for one player only in
      0.2.2; the log names the actors found only there
- [ ] In game: the Megaton eyebot dies for everyone
- [x] A teammate's weapon in their hands (seen in 0.2.2 in Megaton: the first weapon stayed in hand
      after a switch, the 10mm pistol never showed). Puppets equip at once instead of through the
      game's equip queue; the skeleton's weapon bone moves to the hand at the draw's attach key and
      to the back or hip at the holster's, as the engine's own draws do; a drawn weapon is held by
      the weapon's aim pose, since Fallout 3 has no weapon idle. In game (two instances,
      2026-12-08): the bat and the 10mm pistol sit in the hand, switches are instant
- [x] A teammate's shots: the puppet fires its gun with the engine's own shot
      (`TESObjectWEAP::Fire`), automatic weapons again every 100 ms while their loop plays; its
      bullets hurt nobody. In game (2026-12-08): their shots show
- [x] A teammate reloads: reloads, jams, aims and firing loops are started the way the engine
      starts them (flags 1). In game (2026-12-08): reloads play on both sides
- [x] A teammate aims up and down: the aim's Up and Down variants play beside it, weighted by the
      puppet's pitch as the high process does. In game (2026-12-08)
- [x] A teammate's weapon swap mid-holster (2026-12-08: the puppet kept the 10mm after its player
      took the BB gun): the new weapon is equipped before the old one leaves, and a weapon the
      hands still hold is taken out of them. In game (2026-12-08): the new weapon shows
- [x] A teammate under fire sometimes stood in a T-pose (2026-12-08): an animation of ours that
      stops is played again, like one the engine replaces. In game: not seen again in the two
      tests after the fix (2026-12-08)
- [x] Objects move for everyone while they move: the world where someone carries, pushes or
      knocks an object over streams it about 20 times a second (`PropMotion`, protocol 13), and
      the other worlds show it following instead of jumping once it rests. In game (2026-12-08)
- [ ] Locks, dragged corpses and leveled NPCs (moved to 0.2.4)

## 0.2.4

- [x] Locks: a door, container, safe or terminal that someone unlocks (lockpick, key, hacking, a
      terminal or script) is unlocked in every world as soon as it opens, the way the `Unlock`
      command does (`Lock` world events, protocol 14); what is inside stays each player's own.
      Only unlocks travel: nothing is locked again for a teammate
- [ ] In game: a safe the guest picks opens for the host; a terminal the host hacks is open for
      the guest; a door opened with a key
- [x] Dragged corpses (from 0.2.2): the log names a corpse whose body lies away from its
      reference, to check in game whether a ragdoll's reference position follows it; sharing
      them moves to 0.2.5
- [x] Downed, seen in game for the first time (2026-12-09, falls): down for 30 s as planned and
      teammates saw them collapse, but the player had all their health back at once, and once up
      they stayed stuck on the spot (in slow motion the first time: the death camera) until a
      load. The game's essential "unconscious" state, which 0.2.3 used, was never written for the
      player. Now a player who is down stays alive to the game: a killing blow (any loss of health
      that leaves them below 1) holds them at 1 health, and they cannot move, fight, open the
      Pip-Boy or activate anything until a teammate helps them up or the 30 s are over (up with
      30% health). Enemies may keep shooting a player who is down, to no effect
- [x] Downed, seen in game again (2026-12-09): better, but the teammates saw the player standing
      with their eyes closed, the HUD offered "Talk" on them, and the player who was down could
      still look around. Now their puppet falls to the ground like an essential NPC knocked out
      and gets up from it; the HUD says "Revive" on it, and activating it uses a Stimpak to get
      them up at once (protocol 16; crouching next to them still helps them up); a player who is
      down cannot look around either
- [ ] In game: down at 1 health, up again with the controls back; the puppet on the ground and up
      again; "Revive" with a Stimpak, and without one; a teammate who crouches helps them up
- [x] Leveled NPCs: the host's pick for everyone. The host announces which raider, mutant or
      creature each leveled actor around it is (`LeveledPick` world events, protocol 15), and again
      after a cell reset levels it anew. A guest's game levels with the host's pick instead of its
      roll; an actor its save had already leveled otherwise is leveled again the way a cell reset
      does it (out of the world for a frame, back as the host's, with that one's inventory).
      Corpses keep their look
- [ ] In game: the raiders of a camp both players reach are the same raiders for both; the guest's
      log has `leveled:` lines (loaded as the host's pick, or leveled again)

## 0.2.5

- [x] Teammate shots follow their real aim: `fireWeapon` points the weapon's projectile node along the remote player's look pitch and heading before firing and restores it right after
- [x] Puppets no longer slide without animating: `AnimData::PlayAnim` now runs locomotion and talking animations immediately (`flags = 1`, since `flags = 2` is ignored for `playKind <= 2`), turn-in-place mouse bits (`0x0030`) are masked from `ActorMover` so turning does not overwrite running with `TurnLeft`/`TurnRight`, stopped locomotion is detected every `80 ms` across ease-out/group mismatches, and `LocomotionTracker` smooths velocity fallback and bridges brief flag gaps (`<= 150 ms`) 🤖
- [x] Steady teammate compass pills: attached directly to `compass_window` at `depth = -7.5` and painted each frame so Fallout 3's HUD no longer overrides their color or flickers them green
- [x] Shared physics props track their drawn 3D node position when the reference position lags behind, and jittering props settle after a `3 s` grace window (`PropTracker::kOursGraceMs`) 🤖

## 0.2.6

- [x] GOG: the Anniversary Patcher's GOG delta turns GOG's 1.7.0.3 into the same `Fallout3.exe` as
      Steam's, so the doctor, `setup-game.ps1` and `setup-linux.sh` apply it and GOG and Steam
      players pass the same exe check
- [x] Under Wine (Proton, Winlator) Auto Setup no longer runs PowerShell: it does the steps that
      need no download and says how to patch the exe and install FOSE by hand
- [x] Linux package: ships `FO3WithMe-Launcher.exe` (what `./play-linux.sh` opens), and
      `setup-linux.sh` stamps the DLC dates the doctor checks
- [ ] In game: a GOG player patched by Auto Setup joins a Steam player

## 0.2.7

- [x] Dragged corpses: a corpse someone drags, pushes or blasts away lies in the same place for
      everyone, and the others see it move while it is dragged. Corpses are props now
      (`PropRest`, `PropMotion`, protocol 17), placed by their body (the head bone) instead of
      their reference, so it works whether or not the reference follows the ragdoll: the
      reference moves by as much as the body has to, the way `MoveTo` moves a corpse. Only a body
      that has come to rest is moved, and where a corpse falls when it dies is still each world's
      own. The log's `corpses:` lines say where the body and its reference are while it moves
- [ ] In game: the guest drags a raider's corpse and drops it; it moves for the host while it is
      dragged and lies where the guest left it, also after the host leaves the cell and comes back
- [x] The host's clock and sky: the host sends its game hour, time scale and weather once a
      second (`WorldClock`, protocol 17), and at once when its clock jumps because it waited or
      slept. A guest's hour follows it the short way around the dial: forward through the game's
      own clock update, so days roll over as they do, and back when the guest waited or slept
      themselves (they still heal), once their menu closes. Outside in the host's worldspace the
      host's weather is held as the guest's sky override, the way `SetWeather id 1` holds it, so
      their region never picks another; right after a load it is forced at once. The override is
      taken out before every save. The log's `clock:` and `sky:` lines say what was followed
- [x] V.A.T.S. is off while someone else is in the game: it would stop time in that player's
      world only. Pressing the key plays the game's own "can't enter" sound and says why
- [ ] In game: the guest loads at another hour; their sky turns to the host's hour and weather.
      The host waits 3 hours: the guest's clock follows. The guest waits 3 hours: it goes back.
      V.A.T.S. says it is off for both, and works again once the other player has left

## 0.2.8

- [x] The co-op logo in the main and pause menus and the co-op loading screen show without a
      mod manager's archive invalidation: with Fallout.ini's `bInvalidateOlderFiles=0` a menu
      looks for its pictures in the BSAs only, so these loose files showed the game's
      "file not found" picture. The plugin turns that setting on in memory, as archive
      invalidation does (the Fallout.ini file is left alone). Both textures also carry mipmaps now
- [x] In game: with `bInvalidateOlderFiles=0` the logo shows (2026-12-30)
- [x] The co-op logo and Discord button sit at the bottom right of the main and pause menus,
      under the game's own list, instead of over the text on the left
- [x] The loading screen tip says the colored compass markers are your friends, each in the
      color they picked in the launcher, instead of naming only cyan

## 0.2.9 — in progress

- [ ] A teammate is no longer seen looking at the Pip-Boy when they are not
- [ ] NPCs look the same (face, hair, outfit) in every world
- [ ] The per-player tutorial quest (CGTutorial, `00059C85`) is not shared: its notices, such as
      "crippled", are each player's own
- [ ] A corpse killed in another player's world no longer floats in the air for a while before
      it falls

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
- [x] Two PCs: host and guest connect through LAN / VPN; each sees "X joined" in game (0.1.4)
- [ ] Compat gate: a guest without one DLC gets a clear rejection naming it

## M1 — Ghosts  ·  ~3–5 weeks (RE heavy)

See each other walk around the Capital Wasteland.

- [x] RE: main-loop hook (replaces the timer tick; timer kept as fallback), save hook before the
      write, actor create/delete, `SetPos`/`SetAngle`, restrain/ghost (RE-NOTES "Puppets")
- [x] RE: cell attach/detach, movement flags → animation, equip/unequip (0.1.4)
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

Not started. Today everyone plays their own save; the host shares its NPCs, and quests and
deaths are shared from every world.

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

- [x] The host runs the AI of the NPCs around it, guests drive theirs from the stream (0.1.4;
      every loaded cell outside since 0.2.1)
- [ ] Cell ownership per cell, with handoff on unload, on pause and when the host leaves
- [x] Hostiles target any player (0.2.0)
- [x] Damage: attacker decides, victim applies; limb damage and crippling (0.2.0, 0.2.1)
- [ ] Knockdown
- [x] Death of NPCs with kill credit, corpses where the host's lie (0.2.0, 0.2.1); deaths from
      every world (0.2.2)
- [x] Fire, reload and throw animations on teammates and NPCs (0.2.1); a teammate's shots fire
      for real, harmless, and their aim follows their look (0.2.3)
- [ ] Cosmetic projectiles; explosions and grenades
- [x] Player downed → get up next to a teammate (0.2.3)
- [x] VATS disabled with a clear message (0.2.7)
- [ ] Checklist: clear Super-Duper Mart with 3 players; nobody sees an enemy alive that another
      sees dead; no enemy ignores a guest; owner leaves mid-fight → fight continues

## M4 — Shared world interaction  ·  ~4–6 weeks

Loot is personal (decided after 0.2.2): every player finds their own copy of each item, in the
world, in containers and on corpses, so bobbleheads, unique weapons and skill books are there for
everyone. The state of the world is what is shared: doors, locks, deaths, where things lie.

- [x] Doors (open/close) (0.2.2)
- [x] Locks and lockpicking, terminals unlocking things (0.2.4)
- [ ] Runtime-created refs with net ids (spawns, dropped items, placed mines)
- [ ] Audits for cell state + repair
- [ ] Checklist: two players loot the same room → each finds every item once; nothing a
      teammate took is missing from your world

## M5 — Quests  ·  ~6–10 weeks

- [x] Quest start, stage, objective and completion replication, stages only forward (0.1.4, 0.1.9)
- [ ] Quest variables and globals by audit
- [ ] Dialogue: one player talks to an NPC at a time; others see the NPC busy
- [ ] Shared rewards (each player gets the quest reward) — verify on 10 main quests
- [ ] Policy per special sequence:
      - Tranquility Lane — the group enters together; guests not in the pod wait outside
      - Operation Anchorage — the simulation is entered by everyone at the pod or no one
      - Mothership Zeta — abduction pulls the whole group
      - Project Purity finale / Broken Steel continuation — host-led, guests follow
- [x] Fast travel per player, to a teammate too (0.1.4, 0.2.1)
- [x] Time/weather/sleep from the host (0.2.7: a guest who waits or sleeps heals, and their clock
      goes back to the host's)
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
