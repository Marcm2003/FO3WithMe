# Linux & Steam Deck Guide

FO3WithMe supports Linux and Steam Deck in two ways:

1. **Playing Fallout 3 Co-op on Linux / Steam Deck (Steam Proton)** — Fallout 3 GOTY is a 32-bit Windows game, so `Fallout3.exe`, FOSE, `fo3coop_fose.dll`, and `FO3WithMe-Launcher.exe` run together inside Fallout 3's Steam Proton prefix. Cross-play between Windows and Linux/Steam Deck players works out of the box.
2. **Native Linux Dedicated Server (`fo3coop-server`)** — Compiles natively on Linux (x86_64 / ARM64) with zero Wine/Proton required.

---

## 1. Playing on Linux / Steam Deck (Steam Proton)

### Prerequisites
- **Fallout 3: Game of the Year Edition** installed via Steam (launched at least once so Proton creates `compatdata/22370/pfx`, with all 5 DLCs active).
- Standard tools: `curl`, `bash`, and either `7z` or `bsdtar` (already present on SteamOS/Steam Deck). If `xdelta3` is not installed natively, `setup-linux.sh` automatically runs the pinned `xdelta3` via Proton.

### One-Time Setup
Download and extract the latest **`FO3WithMe-*-win32.zip`** from [Releases](https://github.com/Marcm2003/FO3WithMe/releases/latest), then run:

```bash
chmod +x scripts/setup-linux.sh scripts/play-linux.sh
./scripts/setup-linux.sh
```

This automatically finds your Steam library (including Steam Deck SD cards and Flatpak Steam), downgrades `Fallout3.exe` `1.7.0.4 → 1.7.0.3` (keeping `Fallout3_backup.exe`), installs FOSE 1.3 beta 2, installs `fo3coop_fose.dll` + Pip-Boy menus/textures, writes `plugins.txt` into the Proton prefix, and stamps the vanilla DLC timestamps so your load order matches Windows players.

Optional flags:
- `--game-dir <path>` — explicit Fallout 3 folder
- `--proton-prefix <path>` — explicit Proton `pfx` folder
- `--remaster` — install optional ReShade 6.8.0 + qUINT Remaster preset (`d3d9.dll`)
- `--remove-remaster` — remove ReShade and restore original visuals

### Launching (Desktop Mode or Steam Deck Gaming Mode)

**Option A — From terminal / Desktop Mode:**
```bash
./scripts/play-linux.sh                        # Opens FO3WithMe-Launcher.exe GUI
./scripts/play-linux.sh host --name Wanderer   # Host via CLI
./scripts/play-linux.sh join --server IP:7850 --name Buddy
```

**Option B — Directly from Steam / Steam Deck Gaming Mode:**
Open **Fallout 3: Game of the Year Edition → Properties → General → Launch Options** and set:

```bash
WINEDLLOVERRIDES="d3d9=n,b" /path/to/FO3WithMe/scripts/play-linux.sh # %command%
```

(The trailing `# %command%` prevents Steam from appending the default game binary after the wrapper, while keeping Steam Input / controller support and Steam Overlay active.)

> **Controller tip:** Full gamepad navigation is supported inside **Pip-Boy → DATA → Online** (D-Pad Left/Right switches tabs including `Online`; D-Pad Up/Down + A navigates players, party actions, and options).

---

## 2. Building the Native Linux Dedicated Server

```bash
cmake --preset linux-release
cmake --build --preset linux-release --parallel
ctest --preset linux-release --output-on-failure
```

Outputs in `build/linux-release/bin/`:
- `fo3coop-server` — native Linux authoritative UDP server
- `fo3coop-bot` — headless test bot client
- `fo3coop_tests` — full unit & ENet integration test suite

Run a dedicated server on UDP `7850`:

```bash
./build/linux-release/bin/fo3coop-server --port 7850 --bind 0.0.0.0 --host-token my-secret --data ~/.local/share/fo3coop
```
