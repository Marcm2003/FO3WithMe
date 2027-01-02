<div align="center">

<img src="assets/media/logo.png" alt="FO3WithMe Logo" width="220" />

# FO3WithMe - Fallout 3 Coop

**Online Cooperative Multiplayer Mod for Fallout 3: Game of the Year Edition**

[![Download](https://img.shields.io/badge/DOWNLOAD-v0.2.8-24ff88?style=for-the-badge&labelColor=07140c)](https://github.com/Marcm2003/FO3WithMe/releases/latest)
[![Platform](https://img.shields.io/badge/WINDOWS%20%7C%20LINUX%20%7C%20STEAM%20DECK-PROTON-24ff88?style=for-the-badge&labelColor=07140c)](docs/LINUX.md)
[![Fallout 3](https://img.shields.io/badge/FALLOUT%203%20GOTY-1.7.0.3-24ff88?style=for-the-badge&labelColor=07140c)](docs/SETUP.md)
[![FOSE](https://img.shields.io/badge/FOSE-1.3%20beta%202-24ff88?style=for-the-badge&labelColor=07140c)](https://fose.silverlock.org/)
[![Players](https://img.shields.io/badge/CO--OP-2%E2%80%938%20PLAYERS-41dcff?style=for-the-badge&labelColor=07140c)](#features)
[![Protocol](https://img.shields.io/badge/PROTOCOL-V16%20ENET%20UDP-ffb642?style=for-the-badge&labelColor=181207)](docs/ARCHITECTURE.md)
[![Discord](https://img.shields.io/badge/DISCORD-JOIN%20SERVER-5865F2?style=for-the-badge&logo=discord&logoColor=white&labelColor=0b0e1a)](https://discord.gg/5G4QwWjXgS)

<br />

<img src="assets/media/terminal_header.svg" alt="RobCo Industries Termlink Status" width="100%" />

</div>

<div align="center">
  <img src="assets/media/divider_pulse.svg" alt="" width="100%" />
</div>

## Overview

> [!NOTE]
> **Alpha.** Everyone still plays their own save. You see each other in the Capital Wasteland, share party quests, watch each other's conversations and fast travel to each other. Enemies, deaths, doors, locks and the objects you move are shared between your worlds, and leveled enemies are the host's pick for everyone. Loot stays personal: each player finds their own copy of every item. A single shared host world is a later milestone (see the [Roadmap](docs/ROADMAP.md)).

**FO3WithMe** integrates directly into Fallout 3's native UI engine — from a custom **Vault-Tec Cooperative Survival Guide** loading screen slide in the game's 3D projector, to a native **Pip-Boy 3000 `DATA → Online`** section, native compass pills, and an atomic Start Menu badge with quick Discord access.

<div align="center">
  <img src="assets/media/divider_pulse.svg" alt="" width="100%" />
</div>

## Features

| System | Description |
| :--- | :--- |
| **3rd-Person Character Sync** | Clones every player's exact race (child/teen/adult), FaceGen geometry/asymmetry/texture, hair, eyes, gender, actor scale, and equipped armor, clothing, and weapons. Smooth interpolated motion, look pitch/yaw, sneaking, drawn weapons held in hand and holstered on the back or hip, aiming up and down with the player's look, real shots you can see (they never hurt anyone), reloading and throwing, and full walk/run/strafe/talking animations. |
| **Downed, Not Dead** | While a teammate is still standing, a killing blow knocks you down instead of killing you. Your teammates see you on the ground and can **Revive** you with a Stimpak, or crouch next to you for 2 seconds to help you up; otherwise you get up after 30 seconds, next to a teammate if none is nearby. When everyone is down, death is death and the load menu comes up as usual. |
| **Shared World State** | A death in any player's world counts for everyone at once, story deaths from a save included, and the body lies where it fell. Doors (Vault gear doors too) open and close for everyone, a lock someone picks, opens with a key or hacks is open for everyone, and objects someone carries, pushes or knocks over move in every world as they move, corpses someone drags included. Leveled raiders, mutants and creatures are the ones the host's game picked, so everyone meets the same enemies. The time of day and the weather are the host's, for everyone outside with them. V.A.T.S. is off while you play together, since it would stop time in one world only. Loot is never shared: bobbleheads, unique weapons and skill books are there for every player. |
| **Native Pip-Boy `DATA → Online`** | Adds a native **6th tab (`Online`)** directly inside Fallout 3's Pip-Boy 3000 `DATA` bar (`Local Map \| World Map \| Quests \| Notes \| Radio \| Online`), rendered natively on the 3D curved CRT screen with Monofonto fonts, scanlines, and Pip-Boy sounds. |
| **Party System & Quest Isolation** | Create a party, invite teammates, accept/decline invites, kick members, or return to Solo mode. Quests (`StartQuest`, `SetStage`, `CompleteQuest`, `SetObjectiveDisplayed`, `SetObjectiveCompleted`) automatically sync **within your party**, so separate parties can run different questlines. Players who are not in any party share quests with each other. |
| **Fast Travel to Player** | Teleport straight to any connected player from **Pip-Boy → DATA → Online** — the Pip-Boy lowers and you travel the way the World Map does it, in the same cell, across interiors, and across exterior worldspaces. |
| **Native Compass & Head Nametags** | Native `compass_npc_icon` pills for your friends, each in the color that player picked in the launcher (on Auto: cyan for your party, amber for everyone else), plus official-style HUD nametags anchored directly above each player's live 3D `Bip01 Head` bone with distance and active NPC dialogue status. |
| **Shared & Spectated Dialogue** | Exclusive NPC conversation locks (busy notifications when a teammate is talking to an NPC), mutual look-at & talking animation, and a live Fallout-styled subtitle box showing both NPC lines and your teammate's chosen replies. |
| **In-World Player Interaction & Barter Trade** | Walk up to any teammate and press **`E` / `A`** to open a native Fallout 3 interaction menu: **Request Trade** (opens Fallout 3's official **`BarterMenu`** vendor screen with their tradable items & Caps, followed by an atomic confirmation prompt on their side), **Heal with Stimpak**, **Party Invite / Accept / Kick**, or **Wave**. |
| **Host-Authoritative NPC Sync & Cutscene Safety** | Synchronizes positions, headings, vertical look pitch, walk/run animations, drawn weapons, firing and reloading, **health, crippled limbs and deaths** of the NPCs around the host (its cell inside, every loaded cell outside), corpses from before the session included. Your hits on them land in the host's world (your companions' too, and your fire and poison), their hits on you come from there, and a kill goes to whoever landed the last hit (XP and karma included). Inventories and dialogue stay each player's own. Automatically releases NPCs and blocks modal popups/teleports during cutscenes & DLC scripted sequences (Broken Steel Metro ride, Anchorage VR pod, Zeta abduction, Vault 101 intro), dialogue, disconnect or save. |
| **Opt-in PvP** | Turn **PvP** on in **Pip-Boy → DATA → Online**. Players can hurt each other only when both have it on; the player list marks them `[PvP]`. Off by default. |
| **Start Menu Badge & Visuals** | Native Start Menu atomic logo with live mod version and clickable **Discord** button, plus optional ReShade 6.8 Remaster graphics (SSGI bounce lighting, contact shadows & reflections) toggled inside **Settings → Display** (`G`) without altering Fallout 3's original palette. |
| **Clean Saves & Solo Silence** | Temporary `DontSaveForm` puppet bases, automatic pre-save puppet removal & NPC release, post-load leftover purge, and **completely inert when playing single player**. |

<div align="center">
  <img src="assets/media/divider_pulse.svg" alt="" width="100%" />
</div>

## Requirements

- **OS:** Windows 10 / 11, or **Linux / Steam Deck** via Steam Proton ([Linux & Steam Deck Guide](docs/LINUX.md))
- **Game:** **Fallout 3: Game of the Year Edition (Steam or GOG)** with all 5 DLCs active (`Anchorage`, `ThePitt`, `BrokenSteel`, `PointLookout`, `Zeta`)
- **Executable:** **1.7.0.3** from the Fallout Anniversary Patcher (Steam's 1.7.0.4 and GOG's 1.7.0.3 both become the same file, so Steam and GOG players can play together)
- **Script Extender:** **FOSE 1.3 beta 2** (`fose_1_7.dll`)

> All players in a session need the same game executable, the same masters in the same DLC load order, and byte-identical mods. The official masters may be in any language: Fallout 3 keeps its text inside them, so friends playing in Spanish and in English can play together. The server verifies compatibility at handshake and reports any mismatch.

<div align="center">
  <img src="assets/media/divider_pulse.svg" alt="" width="100%" />
</div>

## Quick Start (Windows — Manual or Vortex / MO2)

### Option A — Manual Extract (Recommended)
1. Download **`FO3WithMe-0.2.8-win32.zip`** from [**Releases**](https://github.com/Marcm2003/FO3WithMe/releases/latest) (or Nexus Mods) and extract it anywhere.
2. Start Fallout 3 once from Steam (verify all 5 DLCs are checked in *Data Files*), then double-click **`FO3WithMe-Launcher.exe`**.
3. Pick your Fallout 3 folder (auto-detected for Steam) and click **`Auto Setup / Fix`** once — it patches `Fallout3.exe` to the Anniversary Patcher's `1.7.0.3` (Steam's `1.7.0.4` or GOG's; the original is backed up), installs FOSE 1.3 beta 2, installs the plugin & native UI menus/textures, and fixes the DLC load order.
4. Enter your player name, choose **Host Session** (copy your IP to share with friends over LAN, port-forwarded UDP `7850`, or Tailscale/WireGuard) or **Join Session**, and click **`LAUNCH FALLOUT 3`**.

### Option B — Vortex / Mod Organizer 2 (FOMOD Installer)
1. Click **Mod Manager Download** on Nexus Mods (or drag **`FO3WithMe-0.2.8-win32.zip`** into Vortex / MO2) — the built-in FOMOD wizard automatically installs `Data\FOSE\Plugins\fo3coop_fose.dll`, the Pip-Boy UI menus/textures, and the launcher into `Data\FO3WithMe\`.
2. Deploy mods, then run **`Fallout 3 goty\Data\FO3WithMe\FO3WithMe-Launcher.exe`** (tip: add it as a Tool on your Vortex Dashboard for 1-click launching!).
3. Click **`Auto Setup / Fix`** once if you haven't downgraded to `1.7.0.3` / installed FOSE `1.3 beta 2` yet, then **`LAUNCH FALLOUT 3`**.

### Linux & Steam Deck (Steam Proton)

1. Download and extract **`FO3WithMe-0.2.8-linux-x86_64.tar.gz`** from [**Releases**](https://github.com/Marcm2003/FO3WithMe/releases/latest) (includes Proton scripts with execute permissions ready + native Linux `fo3coop-server`), and launch Fallout 3 once from Steam so Proton creates its prefix.
2. Run the automated Linux installer (handles 1.7.0.3 downgrade, FOSE 1.3 beta 2, plugin, UI, DLC order, and optional `--remaster` ReShade):
   ```bash
   ./setup-linux.sh
   ```
3. Launch with `./play-linux.sh` (or add `WINEDLLOVERRIDES="d3d9=n,b" /path/to/FO3WithMe-0.2.8-linux/play-linux.sh # %command%` to Fallout 3's Steam Launch Options for Steam Deck Gaming Mode). Windows ↔ Linux/Steam Deck cross-play works seamlessly — see [docs/LINUX.md](docs/LINUX.md) for full details.

<details>
<summary><b>CLI & PowerShell Usage (Advanced)</b></summary>

### 1. One-Time Setup (Every PC)

```powershell
.\scripts\setup-game.ps1
```

Verify your install anytime:

```powershell
fo3coop.exe doctor
```

### 2. Host a Session

```powershell
fo3coop.exe host --name "LoneWanderer"
```

Starts `fo3coop-server.exe` on UDP `7850` (bound to a Windows Job Object so it exits automatically when Fallout 3 closes) and launches Fallout 3 as the Host.

```text
Optional host flags:
  --port <port>       UDP port (default: 7850)
  --local-only        Bind to 127.0.0.1 only
  --game-dir <path>   Explicit Fallout 3 installation folder
```

### 3. Join a Session

```powershell
fo3coop.exe join --server <host-ip>:7850 --name "Vault101Buddy"
```

### 4. Local Two-Instance Testing (Single PC)

```powershell
.\scripts\two-instances.ps1
```

Fallout 3 normally refuses to start a second copy; the script launches both with `--dev-multi`, which lifts that for testing, and runs the game windowed (`bFull Screen=0` in `FalloutPrefs.ini`, since two full-screen copies fight over the display). Set `bAlwaysActive=1` in `FALLOUT.INI` so the window without focus keeps running. With `-Gamepad`, both windows are played at once: the host with the keyboard and mouse (keep it in front), the guest with a gamepad (the script sets `bBackground Keyboard=0`, so the keyboard stops reaching both).

### 5. Optional Remaster Graphics (ReShade 6.8 SSGI + Reflections)

```powershell
.\scripts\setup-visuals.ps1
```

</details>

<div align="center">
  <img src="assets/media/divider_pulse.svg" alt="" width="100%" />
</div>

## In-Game Pip-Boy Guide

```text
PIP-BOY 3000  //  DATA  ->  ONLINE
┌──────────────────────────────────────┬──────────────────────────────┐
│  CONNECTED PLAYERS                   │  ACTIONS & OPTIONS           │
│                                      │                              │
│  [ PARTY INVITE BANNER ] (if any)    │  > Fast Travel to Player     │
│    [ Accept Invite ]  [ Decline ]    │  > Invite / Kick from Party  │
│                                      │  > Create / Leave Party      │
│  > VaultBuddy [PARTY] - 8m           │  ──────────────────────────  │
│    Wastelander - Talking to Dad      │  > Quest Sync: Party / Off   │
│    Scavenger - Other Cell            │  > Nametags: On / Off        │
│                                      │  > Dialogue Box: On / Off    │
└──────────────────────────────────────┴──────────────────────────────┘
```

- Open **Pip-Boy → `DATA` → `Online`** (6th tab at bottom right).
- Select any player on the left to **Fast Travel**, **Invite to Party**, or **Kick** (when Party Leader).
- Press **`G`** (or click) in **Settings → Display** when the optional ReShade Remaster layer is installed to toggle **Remaster Graphics**.

<div align="center">
  <img src="assets/media/divider_pulse.svg" alt="" width="100%" />
</div>

## External Launcher Integration

External launchers or scripts can drive `fo3coop.exe` without CLI arguments via environment variables:

| Environment Variable | Purpose |
| :--- | :--- |
| `FO3COOP_NET` | `host` or `client` |
| `FO3COOP_NET_PORT` | Host UDP listen port or client local port (`127.0.0.1`) |
| `FO3COOP_PLAYER_NAME` | In-game display name (up to 32 characters) |
| `FO3COOP_PLAYER_ID` | Stable player identifier |

Session lifecycle events are appended as newline-delimited JSON to `fo3coop-events.jsonl` next to `fo3coop.exe`.

<div align="center">
  <img src="assets/media/divider_pulse.svg" alt="" width="100%" />
</div>

## Building from Source

### Prerequisites
- Visual Studio 2022 / 2026 Build Tools (C++ Desktop workload, **Win32 / x86** target)
- CMake 3.24+ & Git

Dependencies (`ENet 1.3.18` and `doctest`) are fetched automatically by CMake at pinned versions.

```powershell
cmake --preset win32
cmake --build --preset win32-debug
ctest --preset win32-debug --output-on-failure
```

Outputs land in `build/win32/bin/<Config>/`:
- `FO3WithMe-Launcher.exe` — native Win32 Pip-Boy GUI launcher
- `fo3coop.exe` — standalone CLI launcher & `doctor` tool
- `fo3coop-server.exe` — authoritative headless UDP server
- `fo3coop_fose.dll` — FOSE 1.3 beta 2 game plugin
- `fo3coop-bot.exe` — headless test bot client
- `fo3coop_tests.exe` — doctest unit & ENet integration suite
- `FO3WithMe-DevKit.exe` — multi-window test app for contributors ([guide](devkit/README.md))

Install your fresh build into Fallout 3:

```powershell
.\build\win32\bin\Debug\fo3coop.exe doctor --fix
```

### Linux Native Build (Dedicated Server, Bot & Tests)

Requires GCC 11+ or Clang 15+ and CMake 3.24+:

```bash
cmake --preset linux-release
cmake --build --preset linux-release --parallel
ctest --preset linux-release --output-on-failure
```

Outputs `fo3coop-server`, `fo3coop-bot`, and `fo3coop_tests` in `build/linux-release/bin/`. See [docs/LINUX.md](docs/LINUX.md) for Proton client setup and dedicated server usage.

<div align="center">
  <img src="assets/media/divider_pulse.svg" alt="" width="100%" />
</div>

## Contributing & DevKit

Want to help build the mod? The repository includes the **FO3WithMe DevKit**, an app that runs a whole co-op session on one PC.

<div align="center">
  <a href="devkit/README.md"><img src="assets/media/devkit_session.png" alt="FO3WithMe DevKit running a host, a guest and a companion" width="100%" /></a>
</div>

- **Every player in one window:** launch a host and several guests, and play each one with a keyboard and mouse or a gamepad.
- **Companions:** extra players without a game window that follow the host and fight.
- **Scenarios and console:** put everyone in the right place, or run a command on every game, with one click.
- **Capture and logs:** screenshots and clips up to 4K, and the logs of every game in one list.

It is a development tool, built from source and not included in the player downloads. Start with the **[DevKit and contributor guide](devkit/README.md)**.

<div align="center">
  <img src="assets/media/divider_pulse.svg" alt="" width="100%" />
</div>

## Community & Support

- **Discord:** join the official community at **[discord.gg/5G4QwWjXgS](https://discord.gg/5G4QwWjXgS)** (also accessible directly from the **DISCORD** button on Fallout 3's Start Menu and in `FO3WithMe-Launcher.exe`; you can point the in-game button to another invite via `%USERPROFILE%\Documents\My Games\Fallout3\FO3Coop\discord.txt`).
- **Issues & Bug Reports:** [GitHub Issues](https://github.com/Marcm2003/FO3WithMe/issues)
- Runtime logs: `%USERPROFILE%\Documents\My Games\Fallout3\FO3Coop\logs\`
- Technical docs: [Architecture](docs/ARCHITECTURE.md) · [Setup](docs/SETUP.md) · [Roadmap](docs/ROADMAP.md) · [RE Notes](docs/RE-NOTES.md) · [Visuals](docs/VISUALS.md) · [DevKit](docs/DEVKIT.md)

<div align="center">
  <img src="assets/media/divider_pulse.svg" alt="" width="100%" />
</div>

## Credits

FO3WithMe stands on these projects:

- [FOSE](https://fose.silverlock.org/), the Fallout Script Extender, which loads the plugin. Its ABI is re-declared in `client/src/fose_abi.h`; none of its code is included.
- [Fallout Anniversary Patcher](https://github.com/c6-dev/FalloutAnniversaryPatcher) by c6-dev. `setup-game.ps1` applies its Steam and GOG deltas with [xdelta3](https://github.com/jmacd/xdelta-gpl).
- [ENet](https://github.com/lsalzman/enet) for networking and [doctest](https://github.com/doctest/doctest) for tests, both MIT.
- [Dear ImGui](https://github.com/ocornut/imgui) (MIT) for the DevKit, with the Manrope, Sora and JetBrains Mono fonts (OFL 1.1).
- [ReShade](https://reshade.me/), [reshade-shaders](https://github.com/crosire/reshade-shaders) and [qUINT](https://github.com/martymcmodding/qUINT) for the optional visuals preset.

## License

Copyright (C) 2026 Marc Martínez Miró.

FO3WithMe is free software under the [GNU General Public License v3.0](LICENSE). Anyone who shares a copy or a modified version must share its source under the same license and keep the copyright notices.

As an additional term under section 7(b) of the GPL-3.0, copies and modified versions must keep the attribution "FO3WithMe by Marc Martínez Miró (github.com/Marcm2003)" in their README or equivalent documentation.

## Disclaimer

FO3WithMe is an unofficial fan project. It is not affiliated with or endorsed by Bethesda Softworks, ZeniMax Media or Microsoft. Fallout, Vault-Tec, Pip-Boy, Vault Boy and related names and images are trademarks of their owners; the artwork in `assets/` is fan art. The mod ships no game files: you need your own copy of Fallout 3: Game of the Year Edition.
