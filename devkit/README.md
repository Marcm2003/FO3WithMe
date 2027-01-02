<div align="center">

<img src="../assets/media/logo.png" alt="FO3WithMe logo" width="120" />

# FO3WithMe DevKit

**Play, test and record a whole co-op session on one PC**

[Quick start](#quick-start) · [The window](#the-window) · [Companions](#companions) · [Scenarios](#scenarios) · [Capture](#capture) · [Contributing](#contributing-a-change) · [Internals](../docs/DEVKIT.md)

<img src="../assets/media/devkit_session.png" alt="The DevKit with a host, a guest and a companion standing together in Springvale" width="100%" />

</div>

The DevKit is for people who work on FO3WithMe. It launches several copies of Fallout 3, connects them, shows
them in one window and lets you play any of them. Companions fill the other seats, scenarios put everyone in
the right place with one click, and every log ends up in one list.

It is a development tool and is not included in the player downloads. If you only want to play, go to the
[main README](../README.md).

## Requirements

- Windows 10 or 11.
- A working FO3WithMe setup: Fallout 3 GOTY 1.7.0.3 and FOSE 1.3 beta 2. See [Setup](../docs/SETUP.md).
- Visual Studio 2022 or later Build Tools (C++ Desktop workload) and CMake 3.24+.
- A graphics card that can run the game more than once. Two players at 720p are a good start.

No Fallout 3 at hand? [Mock mode](#without-fallout-3) runs the DevKit with test windows.

## Quick start

```powershell
cmake --preset win32
cmake --build --preset win32-release
.\build\win32\bin\Release\FO3WithMe-DevKit.exe
```

1. Press **Launch**. It installs the plugin you have just built into the game, then starts the host, the guest and the server.
2. Load a save in each window. They connect on their own.
3. Click a window to play it. **Right Ctrl** gives the mouse back.
4. Press **Stop** to close everything. The session's logs are saved to a dated folder.

> [!NOTE]
> The games use your real saves. Keep a separate save for testing: scenarios and console commands change the world you have loaded.

## The window

| Area | What it is for |
| :--- | :--- |
| **Players** (left) | The host, the guests and the companions. **+** adds one, up to 8 in all. |
| **Scenarios** (left) | One-click test setups. |
| **Game windows** (center) | Live view of every game. Each has its own screenshot, record, mute and pop-out buttons. |
| **Player** (right) | The selected player: name, controls, render size, quick commands and live values. |
| **Setup**, **Capture** (right) | Session and capture settings. |
| **Logs**, **Console** (bottom) | Every plugin, launcher and server log in one list, and a Fallout 3 console for one window or all of them. |

| Key | Action |
| :--- | :--- |
| `Right Ctrl` | Gives the mouse back |
| `Ctrl+1` ... `Ctrl+8` | Play that window |
| `F12` | Picture of the DevKit itself |

### Controls for each player

In **Player > Played with**, choose what drives each window: the shared keyboard and mouse (whichever window you
click), a keyboard and mouse of its own, or one of four gamepads. Players with their own devices can all play at once.

## Companions

A companion is a player without a game window, so it costs almost nothing to run. It joins as a real guest, follows the host,
shoots enemies, takes damage, goes down and can be helped up. Use companions to test with more players than your PC can run.

Select one to give it orders: **Follow the host** or **Stay**, **Shoot enemies** or **Hold fire**.

Companions do not know the shape of the world. They walk where the host walked, and they can shoot through walls.

## Scenarios

A scenario is a short list of console commands, sent to the host, the guests or everyone. The default ones travel to useful places,
give out equipment, change the time and weather, or spawn enemies. The pencil button opens your own copy:

```ini
[Springvale School, both]
about: Interior with raiders and a lower level
all: coc SpringvaleSchool01

[Noon, clear sky]
about: The host's time and weather; the guests must follow
host: set gamehour to 12
host: fw 00064609
```

Lines start with `all:`, `host:` or `guests:`. `wait: <seconds>` pauses between two commands.

> [!TIP]
> NPCs spawned with `placeatme` exist only in the world that spawned them, because the mod does not share them. To test shared combat, go to a place
> that already has enemies, such as Springvale School.

## Capture

<div align="center">
<img src="../assets/media/devkit_recording.png" alt="Recording both players in Megaton, with the capture settings open" width="100%" />
</div>

Screenshots (PNG) and clips (H.264 MP4 with only that game's sound) are taken from the game's own picture, so the size
of the DevKit window does not matter. Record one window, or all of them at once for the same moment from every side.

For a true 4K clip, set that player's render size to 4K before launching it, and keep the others at 720p.

Captures, saved logs, settings and your scenarios are in `Documents\My Games\Fallout3\FO3Coop\devkit`.

## Without Fallout 3

```powershell
.\build\win32\bin\Release\FO3WithMe-DevKit.exe --mock
.\build\win32\bin\Release\FO3WithMe-DevKit.exe --selftest C:\Temp\devkit-test
```

`--mock` replaces the games with small test windows that run the plugin's real DevKit code. `--selftest` checks the whole app that way
in about 20 seconds and writes a report to a new folder. Exit code 0 means every check passed.

## Contributing a change

1. For anything big, open an [issue](https://github.com/Marcm2003/FO3WithMe/issues) or ask on [Discord](https://discord.gg/5G4QwWjXgS) first, so two people do not build the same thing.
2. Fork the repository and make a branch from `main`, with one topic per pull request.
3. Run the unit tests: `ctest --preset win32-release`. If you changed the DevKit, run `--selftest` too.
4. Try it in the game with at least a host and a guest. In the pull request, say what you tested and what you could not.
5. If you found out how something in the game works, such as an address or a structure, add it to the [RE Notes](../docs/RE-NOTES.md).

Attaching the saved session logs, or a clip of both windows, makes a review much faster.

| Read next | |
| :--- | :--- |
| [Architecture](../docs/ARCHITECTURE.md) | How the plugin, the server and the protocol fit together |
| [DevKit internals](../docs/DEVKIT.md) | Source layout, pipe commands, design decisions and current state |
| [RE Notes](../docs/RE-NOTES.md) | What is known about the game's executable |
| [Roadmap](../docs/ROADMAP.md) | What is planned |

The DevKit uses [Dear ImGui](https://github.com/ocornut/imgui) (MIT) and the Manrope, Sora and JetBrains Mono fonts (OFL 1.1). Their licenses are in [third_party](third_party/README.md).
