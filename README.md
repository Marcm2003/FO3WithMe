<div align="center">

<img src="assets/media/logo.png" alt="FO3WithMe Atomic Rocket Logo" width="210" />

# FO3WithMe

**Online Cooperative Multiplayer Mod for Fallout 3: Game of the Year Edition**

[![Fallout 3](https://img.shields.io/badge/FALLOUT%203%20GOTY-1.7.0.3-24ff88?style=for-the-badge&labelColor=07140c)](docs/SETUP.md)
[![FOSE](https://img.shields.io/badge/FOSE-1.3%20beta%202-24ff88?style=for-the-badge&labelColor=07140c)](https://fose.silverlock.org/)
[![Players](https://img.shields.io/badge/CO--OP-2%E2%80%938%20PLAYERS-41dcff?style=for-the-badge&labelColor=07140c)](#features)
[![Protocol](https://img.shields.io/badge/PROTOCOL-V6%20ENET%20UDP-ffb642?style=for-the-badge&labelColor=181207)](docs/ARCHITECTURE.md)
[![Discord](https://img.shields.io/badge/DISCORD-COMMUNITY-5865F2?style=for-the-badge&logo=discord&logoColor=white&labelColor=0b0e1a)](#community--support)

<br />

<img src="assets/media/banner.jpg" alt="FO3WithMe — Capital Wasteland Multiplayer Banner" width="100%" />

<br /><br />

<img src="assets/media/terminal_header.svg" alt="RobCo Industries Termlink Status" width="100%" />

</div>

<br />

<div align="center">
  <img src="assets/media/divider_pulse.svg" alt="" width="100%" />
</div>

## Vault-Tec Cooperative Survival Guide

> [!NOTE]
> **Alpha.** Everyone still plays their own save. You see each other in the Capital Wasteland, share party quests, watch each other's conversations and fast travel to each other. The world itself is not shared yet: items, doors, enemies and kills are still separate for each player. A shared host world is the next milestone (see the [Roadmap](docs/ROADMAP.md)).

**FO3WithMe** integrates directly into Fallout 3's native UI engine — from a bespoke **Vault-Tec Cooperative Survival Guide** loading screen slide in the game's 3D projector, to a native **Pip-Boy 3000 `DATA → Online`** section, native compass pills, and an atomic Start Menu badge with quick Discord access.

<div align="center">
  <img src="assets/media/loading_slide_coop.jpg" alt="Vault-Tec Cooperative Survival Guide — In-Game Loading Screen Slide" width="88%" />
  <br />
  <sub><em>Custom Vault-Tec loading slide injected natively into Fallout 3's 3D slide projector alongside rotating co-op tips — zero .esp plugins required.</em></sub>
</div>

<br />

<div align="center">
  <img src="assets/media/compass_bar.svg" alt="Live Fallout 3 Co-op Compass Bar" width="92%" />
  <br />
  <sub><em>Native <code>compass_npc_icon</code> pills: <b>Green</b> for friendly NPCs, <b>Cyan</b> for Party members, and <b>Amber</b> for other players in your session.</em></sub>
</div>

<br />

<div align="center">
  <img src="assets/media/divider_pulse.svg" alt="" width="100%" />
</div>

## Features

| System | Description |
| :--- | :--- |
| **3rd-Person Character Sync** | Clones every player's exact race (child/teen/adult), FaceGen geometry/asymmetry/texture, hair, eyes, gender, actor scale, and equipped armor, clothing, and weapons. Smooth interpolated motion, look pitch/yaw, sneaking, drawn weapons visibly held in hand, and full walk/run/strafe/talking animations. |
| **Native Pip-Boy `DATA → Online`** | Adds a native **6th tab (`Online`)** directly inside Fallout 3's Pip-Boy 3000 `DATA` bar (`Local Map \| World Map \| Quests \| Notes \| Radio \| Online`), rendered natively on the 3D curved CRT screen with Monofonto fonts, scanlines, and Pip-Boy sounds. |
| **Party System & Quest Isolation** | Create a party, invite teammates, accept/decline invites, kick members, or return to Solo mode. Quests (`StartQuest`, `SetStage`, `CompleteQuest`, `SetObjectiveDisplayed`, `SetObjectiveCompleted`) automatically sync **within your party**, so separate parties can run different questlines. Players who are not in any party share quests with each other. |
| **Fast Travel to Player** | Teleport straight to any connected player from **Pip-Boy → DATA → Online** — works in the same cell, across interiors, and across exterior worldspaces. |
| **Native Compass & Head Nametags** | Native `compass_npc_icon` pills color-coded by party, plus official-style HUD nametags anchored directly above each player's live 3D `Bip01 Head` bone with distance and active NPC dialogue status. |
| **Shared & Spectated Dialogue** | Exclusive NPC conversation locks (busy notifications when a teammate is talking to an NPC), mutual look-at & talking animation, and a live Fallout-styled subtitle box showing both NPC lines and your teammate's chosen replies. |
| **Host-Authoritative NPC Sync** | Synchronizes the positions, headings, walk/run animations and drawn weapons of the NPCs in the host's cell. Guests in the same cell see Dad, Amata, guards and creatures where the host sees them. AI is released automatically on dialogue, cell change, disconnect or save. |
| **Start Menu Badge & Visuals** | Native Start Menu atomic logo with live mod version and clickable **Discord** button, plus a **Graphical Enhancements** toggle inside **Settings → Display** (`G`) and **Pip-Boy → DATA → Online** supporting ReShade 6.8 or a built-in D3D9 color pass. |
| **Clean Saves & Solo Silence** | Temporary `DontSaveForm` puppet bases, automatic pre-save puppet removal & NPC release, post-load leftover purge, and **completely inert when playing single player**. |

<div align="center">
  <img src="assets/media/divider_pulse.svg" alt="" width="100%" />
</div>

## Requirements

- **OS:** Windows 10 / 11
- **Game:** **Fallout 3: Game of the Year Edition (Steam)** with all 5 DLCs active (`Anchorage`, `ThePitt`, `BrokenSteel`, `PointLookout`, `Zeta`)
- **Executable:** **1.7.0.3** (downgraded from Steam's 1.7.0.4 via Fallout Anniversary Patcher)
- **Script Extender:** **FOSE 1.3 beta 2** (`fose_1_7.dll`)

> All players in a session must have byte-identical masters and DLC load order. The server verifies compatibility at handshake and reports any mismatch.

<div align="center">
  <img src="assets/media/divider_pulse.svg" alt="" width="100%" />
</div>

## Quick Start (Standalone)

### 1. One-Time Setup (Every PC)

Start Fallout 3 once from Steam so it writes its default INI files, verify all 5 DLCs are checked in *Data Files*, then run:

```powershell
.\scripts\setup-game.ps1
```

This idempotent script handles:
1. Downgrading `Fallout3.exe` 1.7.0.4 → 1.7.0.3 (SHA-1 verified; backs up original to `Fallout3_backup.exe`).
2. Installing FOSE 1.3 beta 2 (hash verified).
3. Installing `fo3coop_fose.dll` plus native UI menus & textures, normalizing DLC load-order timestamps, and creating `steam_appid.txt` via `fo3coop.exe doctor --fix`.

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

Friends connect over LAN, port-forwarded UDP `7850`, or a mesh VPN (e.g. Tailscale / WireGuard):

```powershell
fo3coop.exe join --server <host-ip>:7850 --name "Vault101Buddy"
```

### 4. Local Two-Instance Testing (Single PC)

```powershell
.\scripts\two-instances.ps1
```

Fallout 3 normally refuses to start a second copy; the script launches both with `--dev-multi`, which lifts that for testing. Run the game windowed (`bFull Screen=0` in `FalloutPrefs.ini`) and set `bAlwaysActive=1` in `FALLOUT.INI` so the window without focus keeps running.

### 5. Optional Visuals Preset (ReShade 6.8)

```powershell
.\scripts\setup-visuals.ps1
```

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
│                                      │  > Visuals: On / Off         │
└──────────────────────────────────────┴──────────────────────────────┘
```

- Open **Pip-Boy → `DATA` → `Online`** (6th tab at bottom right).
- Select any player on the left to **Fast Travel**, **Invite to Party**, or **Kick** (when Party Leader).
- Press **`G`** (or click) in **Settings → Display** to toggle **Graphical Enhancements**.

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
- `fo3coop.exe` — standalone CLI launcher & `doctor` tool
- `fo3coop-server.exe` — authoritative headless UDP server
- `fo3coop_fose.dll` — FOSE 1.3 beta 2 game plugin
- `fo3coop-bot.exe` — headless test bot client
- `fo3coop_tests.exe` — doctest unit & ENet integration suite

Install your fresh build into Fallout 3:

```powershell
.\build\win32\bin\Debug\fo3coop.exe doctor --fix
```

<div align="center">
  <img src="assets/media/divider_pulse.svg" alt="" width="100%" />
</div>

## Community & Support

- **Discord:** the official server is on its way. The **DISCORD** button on Fallout 3's Start Menu appears once it is live. You can point the button at another server with `%USERPROFILE%\Documents\My Games\Fallout3\FO3Coop\discord.txt`.
- Runtime logs: `%USERPROFILE%\Documents\My Games\Fallout3\FO3Coop\logs\`
- Technical docs: [Architecture](docs/ARCHITECTURE.md) · [Setup](docs/SETUP.md) · [Roadmap](docs/ROADMAP.md) · [RE Notes](docs/RE-NOTES.md) · [Visuals](docs/VISUALS.md)

<div align="center">
  <img src="assets/media/divider_pulse.svg" alt="" width="100%" />
</div>

## Credits

FO3WithMe stands on these projects:

- [FOSE](https://fose.silverlock.org/), the Fallout Script Extender, which loads the plugin. Its ABI is re-declared in `client/src/fose_abi.h`; none of its code is included.
- [Fallout Anniversary Patcher](https://github.com/c6-dev/FalloutAnniversaryPatcher) by c6-dev. `setup-game.ps1` applies its 1.7.0.4 → 1.7.0.3 delta with [xdelta3](https://github.com/jmacd/xdelta-gpl).
- [ENet](https://github.com/lsalzman/enet) for networking and [doctest](https://github.com/doctest/doctest) for tests, both MIT.
- [ReShade](https://reshade.me/), [reshade-shaders](https://github.com/crosire/reshade-shaders) and [qUINT](https://github.com/martymcmodding/qUINT) for the optional visuals preset.

## License

Copyright (C) 2026 Marc Martínez Miró.

FO3WithMe is free software under the [GNU General Public License v3.0](LICENSE). Anyone who shares a copy or a modified version must share its source under the same license and keep the copyright notices.

As an additional term under section 7(b) of the GPL-3.0, copies and modified versions must keep the attribution "FO3WithMe by Marc Martínez Miró (github.com/Marcm2003)" in their README or equivalent documentation.

## Disclaimer

FO3WithMe is an unofficial fan project. It is not affiliated with or endorsed by Bethesda Softworks, ZeniMax Media or Microsoft. Fallout, Vault-Tec, Pip-Boy, Vault Boy and related names and images are trademarks of their owners; the artwork in `assets/` is fan art. The mod ships no game files: you need your own copy of Fallout 3: Game of the Year Edition.
