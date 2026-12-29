# Setup

## For every player (once per PC)

1. **Fallout 3 GOTY on Steam or GOG**, installed and started once (it writes its INI files).
   Make sure all five DLCs are ticked in the launcher's *Data Files*.
2. **Run `scripts\setup-game.ps1`** (from a normal PowerShell window). It is safe to run again;
   every step checks first and skips what is already done:
   - **Fallout3.exe → the Anniversary Patcher's 1.7.0.3.** Steam's version is 1.7.0.4, which no
     script extender supports; GOG's is 1.7.0.3 already, but does not load FOSE by itself. The
     script applies the [Fallout Anniversary Patcher](https://www.nexusmods.com/fallout3/mods/24913)'s
     own delta for either one ([source](https://github.com/c6-dev/FalloutAnniversaryPatcher), pinned
     commit) with the official xdelta3, and checks the result against the patcher's SHA-1. Both
     give the very same file, so Steam and GOG players can play together. The original is kept as
     `Fallout3_backup.exe`; Steam's *Verify integrity of game files* (or GOG Galaxy's *Verify /
     Repair*) also restores it. The patched exe has no Games for Windows Live and loads FOSE on
     its own.
   - **FOSE 1.3 beta 2** from https://fose.silverlock.org/ (`beta/fose_v1_3_beta2.7z`, hash-checked).
   - **The FO3 Co-op plugin and the load-order fix**, through `fo3coop.exe doctor --fix`.

   Doing it by hand instead: run the Anniversary Patcher, copy FOSE's root files next to
   `Fallout3.exe`, then `fo3coop.exe doctor --fix`.
3. Run `fo3coop.exe doctor`. Everything must be green. It tells you what is missing otherwise.

What `doctor --fix` changes in the game folder, and why:

| Change | Why |
|---|---|
| Copies `fo3coop_fose.dll` to `Data\FOSE\Plugins` | The plugin; inert in single player. |
| Sets the five DLC masters' file dates to their release order | Fallout 3 orders masters by file date, and Steam installs them all with the same one, so the DLC order — and every DLC FormID — would otherwise be up to chance and differ between PCs. |
| Writes `steam_appid.txt` (22370) | Lets `Fallout3.exe` start directly instead of restarting through Steam, which would lose the session's environment. |

Everybody must end up with the same game executable and plugin list, and **byte-identical**
mods — the host's game refuses guests that differ, and says what differs. The official masters
are the exception: they may be in any language (Spanish and English players can play together).

## For developers

Requirements: Visual Studio 2026 Build Tools (MSVC, CMake 4.x), Git. Dependencies are fetched by
CMake at pinned versions with SHA-256 checks.

```powershell
cmake --preset win32
cmake --build --preset win32-debug
ctest --preset win32-debug          # unit tests + bots over real ENet
```

Outputs land in `build/win32/bin/<Config>/`:
`fo3coop.exe` (launcher), `fo3coop-server.exe`, `fo3coop-bot.exe`, `fo3coop_fose.dll` (plugin),
`fo3coop_tests.exe`.

FOSE's sources (for engine layouts while reverse engineering) are not vendored. FOSE's release
archive, which `setup-game.ps1` downloads and extracts to `%LOCALAPPDATA%\FO3Coop\setup-cache\fose`,
has them under `src\` (`src\fose\fose\GameObjects.h`, `GameForms.h`, … for Fallout 3 1.7 layouts).

### Launcher commands

```text
fo3coop doctor [--fix] [--json] [--game-dir DIR]     check (and repair) an install; exit 0 = ready
fo3coop host [--port 7850] [--name N] [--id I] [--local-only] [--game-dir DIR]
fo3coop join --server HOST[:PORT] [--name N] [--id I] [--game-dir DIR]
fo3coop                                              Env mode: FO3COOP_NET=host|client + FO3COOP_NET_PORT
```

`host` starts `fo3coop-server.exe` inside a job object (it cannot outlive the launcher) with a
fresh random host token, then the game; when the game exits the server goes with it. Session
events (one JSON object per line) are appended to `fo3coop-events.jsonl` next to the launcher.

### Trying a session without the game

```powershell
# terminal 1 — a server
build\win32\bin\Debug\fo3coop-server.exe --port 7850 --host-token dev --data .\.run
# terminal 2 — a bot playing the host (answers snapshot requests)
build\win32\bin\Debug\fo3coop-bot.exe --server 127.0.0.1:7850 --role host --host-token dev --name Host
# terminal 3 — a bot guest
build\win32\bin\Debug\fo3coop-bot.exe --server 127.0.0.1:7850 --name Guest
```

### Running with the game

```powershell
fo3coop.exe host --name Marc            # starts the server and Fallout 3
fo3coop.exe join --server 100.x.y.z:7850 --name Pau   # direct over LAN, VPN, or Tailscale
```

The plugin logs to `Documents\My Games\Fallout3\FO3Coop\logs\`.
