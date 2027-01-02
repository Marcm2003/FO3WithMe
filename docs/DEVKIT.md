# FO3WithMe DevKit

One app that launches, shows, plays, tests and records several Fallout 3 windows on one PC. It is a
development tool and is not part of the player release.

New here? Start with the [guide](../devkit/README.md). This page covers the internals and the current state.

    cmake --build build/win32-dev --config Release
    build\win32-dev\bin\Release\FO3WithMe-DevKit.exe            the real game
    build\win32-dev\bin\Release\FO3WithMe-DevKit.exe --mock     test windows, no Fallout 3 needed
    build\win32-dev\bin\Release\FO3WithMe-DevKit.exe --selftest <new folder>

`--selftest` runs a mock session for about 20 seconds and writes `report.txt`, `ui.png` and its
captures to the folder; exit code 0 means every check passed. It stays behind your other windows. Run it after any change here.

## Using it

Players and scenarios on the left, the game windows in the middle, the selected player on the right,
logs and console below. The dividers can be dragged.

- **Launch** installs the build's plugin (`fo3coop doctor --fix`), then starts the host, the guests and
  the companions. The `+` next to Players adds a game window or a companion, 8 in all.
- **Click a window** to play it. **Right Ctrl** gives the mouse back. **Ctrl+1, Ctrl+2...** jump to a window.
- **Player** (right): what plays it (the shared keyboard and mouse, its own keyboard / mouse, or gamepad
  1 to 4), its render size (720p to 4K) for the next launch, quick commands, live values. Players with
  their own devices all play at once, as soon as one is being played; for players with own devices only,
  click any of their windows.
- **Companions** join without a game: see below.
- **Logs**: every plugin, the server and the launchers in one list. It follows the newest line until you
  scroll up. A session's logs are copied to a dated folder when its last game closes, or with the save button.
- **Console**: a console command on one window or all. What the game prints back is not shown yet.
- **Scenarios**: one-click command lists. `devkit/scenarios.txt` is the default and explains the format.
- **Capture**: PNG screenshots and MP4 clips (H.264, with that game's sound only).

### Companions

`fo3coop-bot --companion` (`tools/bot/companion.*`) is a guest with no game behind it. It follows the host,
draws a 10mm pistol on NPCs that are hostile to the host, reloads, takes damage, goes down and can be helped
up. The DevKit starts it and gives it orders through its standard input: `follow`, `stay`, `fire`, `hold`, `quit`.

- It knows nothing about the world's geometry: it walks exactly where the host walked, and it can shoot
  through a wall.
- Its aim is a hit chance that falls with distance. Damage goes through the same message as a real guest's.
- It wears the host's face and body, with combat armor.
- The host marks hostile NPCs in its stream (`npcflag::kHostile`), so the host needs a build that has it.

Files go to `Documents\My Games\Fallout3\FO3Coop\devkit`: `settings.ini`, `scenarios.txt` (your copy),
`captures\`, `sessions\`.

## How it works

| Where | What |
|---|---|
| `devkit/src/main.cpp` | Window, Direct3D 11, main loop, holding the mouse, the self-test |
| `devkit/src/app.*` | What the app does: settings, launching, scenarios, captures. No drawing |
| `devkit/src/ui.*` | All the drawing (Dear ImGui) |
| `devkit/src/view.*`, `frames.h` | The live views; reading the frames a game shares |
| `devkit/src/instance.*` | One game: processes, window, pipe client, injected input |
| `devkit/src/input.*` | Raw Input: which keyboard or mouse plays which game |
| `devkit/src/capture.*`, `audio.*` | PNG (WIC), MP4 (Media Foundation), one process's sound (WASAPI) |
| `devkit/src/logs.*`, `scenarios.*` | Following log files; reading the scenarios file |
| `devkit/mock/mock_game.cpp` | Stands in for the game, with the plugin's real DevKit code |
| `tools/bot/companion.*` | The companions: what they decide (`CompanionBrain`) and their connection |
| `client/src/devkit.*` | Plugin: the pipe, DirectInput hooks, focus |
| `client/src/devkit_capture.*` | Plugin: copies the back buffer to shared memory in `Present` |
| `client/src/dev_multi.*` | Plugin: second instance, gamepad routing, INI overrides |
| `shared/include/fo3coop/devkit_frames.h` | Layout of the shared frames |

The plugin does none of this unless the environment says so:

| Variable | Meaning |
|---|---|
| `FO3COOP_DEVKIT=<name>` | Open the pipe `\\.\pipe\fo3withme-devkit-<name>` |
| `FO3COOP_INPUT=keyboard`, `gamepad` or `gamepad:N` | N from 1 to 4: that pad is this window's own |
| `FO3COOP_INI=Section:Key=Value\|...` | INI settings for this window only |

### Pipe

One text line per request, `<id> <verb> [args]`, answered with `<id> ok [payload]` or `<id> err <why>`.
Commands run on the game's main thread, so there are no answers while it loads.

| Request | Answer or effect |
|---|---|
| `ping`, `status` | `status`: pid, hwnd, role, phase, players, cell, position, fps |
| `console <line>`, `notify <text>` | |
| `quit` | Leaves the session and ends the process at once, without an answer |
| `input injected on\|off`, `input kbm on\|off`, `input pad <0..3\|-1>` | The app uses `injected` and `pad`; `kbm` lets the real keyboard and mouse through |
| `keys <64 hex digits>` | 256 bits, one per `DIK_*` code |
| `mouse <dx> <dy> <wheel> <buttons>` | |
| `view <height> <fps>`, `view stop` | The live view, same answer as `capture`. It runs beside a capture |
| `capture shot <height>`, `capture start <height> <fps>`, `capture stop` | Height 0: as rendered. Answers `<width> <height> <mapping>` |

### Decisions worth keeping

- **The live view is sent by the game**, scaled on the GPU to the size it has on screen and copied through
  shared memory (`view <height> <fps>`). It was a DWM thumbnail first: with the real game Windows only
  refreshed the part of the window inside the monitor, so the picture froze once parked. Nothing waits for
  the GPU: the copy is asked for, and read some frames later. If the GPU is behind, the view skips a frame.
- **The game is not a child window.** `SetParent` across processes ties their input queues together: a game
  that hangs or loads would freeze the app.
- **The game's window may be larger than the desktop** (`hookWindowClass`, `WM_GETMINMAXINFO`). Windows cuts
  a 3840 wide window down to the desktop's width, and the right side of the picture was lost.
- **The game's window is parked on the right edge of the screen with a line two pixels wide still
  visible.** With nothing visible Windows presents it at 33 fps. Measured with the mock at 280 Hz: one
  pixel, or the rounded corner, is not enough.
- **A minimized game is put back at once.** Parked windows have no taskbar button, and one that is minimized
  anyway is restored and parked.
- **The window draws its own title bar** (`WM_NCCALCSIZE`, `WM_NCHITTEST`) and keeps Windows' other borders.
- **Captures come from the back buffer**, so a 4K render gives a 4K clip whatever the size on screen.
- **Losing the focus is hidden from the game** (`WM_ACTIVATE`, window procedure `0x006E5130`): it would
  open the pause menu. It also creates its devices with `GetActiveWindow()`, null in the background.
- **All keyboard and mouse input is injected**, so one path serves one or several keyboards.

## State

Checked with the self-test (mock): launching, status, live view, parking, restoring a minimized window,
injected keys and mouse, INI override, console, scenarios, the log's wheel, the title bar, a companion
process starting and stopping, 4K and 720p screenshots, two clips at once (4K and 720p, 30 fps, sound),
closing, saved logs. Checked with the unit tests: what companions decide, and one in a real server with a
host bot.

**In Fallout 3** (two games at 720p and a companion, 2027-01-02): launching, connecting, the live view, playing a
window, console commands, travelling together with a scenario (outside, interior, Megaton), the host's time and
weather reaching the guest, a companion following through those places and killing three raiders, screenshots,
and two 60 fps clips at once with sound (about 6.5 s each, 1280x720). An earlier session ran both games at 4K, about
50 fps each at the menu on an RTX 3070 Ti, which is then at 100 %: a 4K clip then falls to a few frames per
second, so record 4K with the other player at 720p.

Known limits:

- NPCs spawned with `placeatme` stay in the world that spawned them: references made at run time are not shared.
  The super mutant scenario's NPC was neutral, and companions only shoot hostile ones.
- Closing used the console's `qqq` at first, and both games crashed in their own teardown with a world loaded
  (`0x004444B1`). `quit` now leaves the session and ends the process instead. Not tried in the game yet.

Still to try in the game: the 4K view and a 4K clip, one player on a gamepad with the other on the keyboard, two
keyboards or mice (Raw Input was never run with real devices), several companions, and a companion going down.
"The DevKit stalled" in the log says where the app itself lost time.

Next ideas: show what the console prints; teleport one player to another; load a given save at launch;
bookmark the position; a global hotkey to record; marks in the log when something looks wrong.
