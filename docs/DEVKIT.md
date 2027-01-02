# FO3WithMe DevKit

One app that launches, shows, plays, tests and records several Fallout 3 windows on one PC. It is a
development tool and is not part of the player release.

    cmake --build build/win32-dev --config Release
    build\win32-dev\bin\Release\FO3WithMe-DevKit.exe            the real game
    build\win32-dev\bin\Release\FO3WithMe-DevKit.exe --mock     test windows, no Fallout 3 needed
    build\win32-dev\bin\Release\FO3WithMe-DevKit.exe --selftest <new folder>

`--selftest` runs a mock session for about 20 seconds and writes `report.txt`, `ui.png` and its
captures to the folder; exit code 0 means every check passed. Run it after any change here.

## Using it

- **Launch all** installs the build's plugin (`fo3coop doctor --fix`), then starts the host and the guests.
- **Click a window** to play it. **Right Ctrl** gives the mouse back. **Ctrl+1, Ctrl+2...** jump to a window.
- Each player's card says what plays it: the shared keyboard and mouse, its own keyboard / mouse, or
  gamepad 1 to 4. Players with their own devices all play at once, as soon as one is being played;
  for players with own devices only, click any of their windows.
- The card also sets the render size (720p to 4K) for the next launch.
- **Logs**: every plugin, the server and the launchers in one list. A session's logs are copied to a
  dated folder when its last game closes, or with Save logs.
- **Console**: a console command on one window or all. What the game prints back is not shown yet.
- **Scenarios**: one-click command lists. `devkit/scenarios.txt` is the default and explains the format.
- **Capture**: PNG screenshots and MP4 clips (H.264, with that game's sound only).

Files go to `Documents\My Games\Fallout3\FO3Coop\devkit`: `settings.ini`, `scenarios.txt` (your copy),
`captures\`, `sessions\`.

## How it works

| Where | What |
|---|---|
| `devkit/src/main.cpp` | Window, Direct3D 11, main loop, holding the mouse, the self-test |
| `devkit/src/app.*` | What the app does: settings, launching, scenarios, captures. No drawing |
| `devkit/src/ui.*` | All the drawing (Dear ImGui) and the live views |
| `devkit/src/instance.*` | One game: processes, window, pipe client, injected input |
| `devkit/src/input.*` | Raw Input: which keyboard or mouse plays which game |
| `devkit/src/capture.*`, `audio.*` | PNG (WIC), MP4 (Media Foundation), one process's sound (WASAPI) |
| `devkit/src/logs.*`, `scenarios.*` | Following log files; reading the scenarios file |
| `devkit/mock/mock_game.cpp` | Stands in for the game, with the plugin's real DevKit code |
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
| `ping`, `status` | `status`: pid, hwnd, role, phase, players, cell, position |
| `console <line>`, `notify <text>` | |
| `input injected on\|off`, `input kbm on\|off`, `input pad <0..3\|-1>` | The app uses `injected` and `pad`; `kbm` lets the real keyboard and mouse through |
| `keys <64 hex digits>` | 256 bits, one per `DIK_*` code |
| `mouse <dx> <dy> <wheel> <buttons>` | |
| `capture shot <height>`, `capture start <height> <fps>`, `capture stop` | Height 0: as rendered. Answers `<width> <height> <mapping>` |

### Decisions worth keeping

- **The live view is a DWM thumbnail, not a child window.** `SetParent` across processes ties their
  input queues together: a game that hangs or loads would freeze the app.
- **The game's window is parked on the right edge of the screen with a line two pixels wide still
  visible.** With nothing visible Windows presents it at 33 fps. Measured with the mock at 280 Hz: one
  pixel, or the rounded corner, is not enough.
- **Captures come from the back buffer**, so a 4K render gives a 4K clip whatever the size on screen.
- **Losing the focus is hidden from the game** (`WM_ACTIVATE`, window procedure `0x006E5130`): it would
  open the pause menu. It also creates its devices with `GetActiveWindow()`, null in the background.
- **All keyboard and mouse input is injected**, so one path serves one or several keyboards.

## State

Checked with the self-test (mock): launching, status, live view, parking, injected keys and mouse, INI
override, console, scenarios, 4K and 720p screenshots, two clips at once (4K and 720p, 30 fps, sound),
closing, saved logs.

**Not tried in Fallout 3 yet.** First session, in this order:

1. Launch all. Both windows show in the live view and neither opens the pause menu.
2. The size in the card is what the game renders: a screenshot at "As the game renders it" has that size.
   The plugin log says how many INI settings were overridden; that the game reads its INIs after the
   plugin loads is an assumption.
3. Click a window: keys, mouse look, menus, the Pip-Boy. Right Ctrl lets go.
4. One player on a gamepad, the other on the keyboard.
5. Console: `tgm`. Then each scenario: the names were read from `Fallout3.esm`, but how `coc` behaves
   during a session, and the forced weather on guests, were not tried.
6. A 1080p clip, then 4K: frame rate, colors, sound. The plugin log gives the cost per frame.
7. Two keyboards or two mice: Raw Input assignment was never run with real devices.

Next ideas: show what the console prints; teleport one player to another; load a given save at launch;
bookmark the position; a global hotkey to record; marks in the log when something looks wrong.
