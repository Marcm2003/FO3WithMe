#!/usr/bin/env bash
# Launches FO3WithMe inside Fallout 3's Steam Proton prefix on Linux and Steam Deck.
#
# Usage:
#   ./scripts/play-linux.sh                              # Opens FO3WithMe-Launcher.exe GUI
#   ./scripts/play-linux.sh host --name Wanderer         # Runs fo3coop.exe host ...
#   ./scripts/play-linux.sh join --server 1.2.3.4:7850   # Runs fo3coop.exe join ...
#   ./scripts/play-linux.sh doctor                       # Runs fo3coop.exe doctor
#
# Environment overrides:
#   FO3COOP_GAME_DIR_LINUX   Path to Fallout 3 goty folder on Linux
#   PROTON_PATH              Folder containing the `proton` script (auto-detected if unset)

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"

if [[ -f "${SCRIPT_DIR}/FO3WithMe-Launcher.exe" || -f "${SCRIPT_DIR}/fo3coop.exe" ]]; then
  PKG_DIR="${SCRIPT_DIR}"
elif [[ -f "${ROOT_DIR}/FO3WithMe-Launcher.exe" || -f "${ROOT_DIR}/fo3coop.exe" ]]; then
  PKG_DIR="${ROOT_DIR}"
elif [[ -f "${ROOT_DIR}/build/win32/bin/Release/fo3coop.exe" ]]; then
  PKG_DIR="${ROOT_DIR}/build/win32/bin/Release"
elif [[ -f "${ROOT_DIR}/build/win32/bin/Debug/fo3coop.exe" ]]; then
  PKG_DIR="${ROOT_DIR}/build/win32/bin/Debug"
else
  echo "ERROR: fo3coop.exe / FO3WithMe-Launcher.exe not found next to this script." >&2
  exit 1
fi

steam_libraries() {
  local candidates=(
    "${HOME}/.local/share/Steam"
    "${HOME}/.steam/steam"
    "${HOME}/.var/app/com.valvesoftware.Steam/.local/share/Steam"
  )
  local seen=()
  for base in "${candidates[@]}"; do
    [[ -d "${base}/steamapps" ]] || continue
    seen+=("${base}")
    if [[ -f "${base}/steamapps/libraryfolders.vdf" ]]; then
      while IFS= read -r lib; do
        [[ -n "${lib}" && -d "${lib}/steamapps" ]] && seen+=("${lib}")
      done < <(grep -oE '"path"[[:space:]]+"[^"]+"' "${base}/steamapps/libraryfolders.vdf" | sed -E 's/"path"[[:space:]]+"([^"]+)"/\1/; s/\\\\/\//g')
    fi
  done
  printf '%s\n' "${seen[@]}" | awk '!x[$0]++'
}

GAME_DIR="${FO3COOP_GAME_DIR_LINUX:-}"
COMPAT_DATA="${STEAM_COMPAT_DATA_PATH:-}"
STEAM_CLIENT="${STEAM_COMPAT_CLIENT_INSTALL_PATH:-}"
APP_ID="22370"

if [[ -z "${GAME_DIR}" || -z "${COMPAT_DATA}" || -z "${STEAM_CLIENT}" ]]; then
  while IFS= read -r lib; do
    [[ -z "${STEAM_CLIENT}" && -f "${lib}/steam.sh" ]] && STEAM_CLIENT="${lib}"
    if [[ -z "${GAME_DIR}" ]]; then
      for folder in "Fallout 3 goty" "Fallout 3"; do
        if [[ -f "${lib}/steamapps/common/${folder}/Fallout3.exe" ]]; then
          GAME_DIR="${lib}/steamapps/common/${folder}"
          break
        fi
      done
    fi
    if [[ -z "${COMPAT_DATA}" ]]; then
      for id in 22370 22300; do
        if [[ -d "${lib}/steamapps/compatdata/${id}" ]]; then
          COMPAT_DATA="${lib}/steamapps/compatdata/${id}"
          APP_ID="${id}"
          break
        fi
      done
    fi
  done < <(steam_libraries)
fi

[[ -n "${GAME_DIR}" && -f "${GAME_DIR}/Fallout3.exe" ]] || {
  echo "ERROR: Fallout 3 not found. Set FO3COOP_GAME_DIR_LINUX=/path/to/Fallout 3 goty" >&2
  exit 1
}
[[ -n "${COMPAT_DATA}" && -d "${COMPAT_DATA}" ]] || {
  echo "ERROR: Proton compatdata for Fallout 3 (AppID ${APP_ID}) not found. Start Fallout 3 once from Steam first." >&2
  exit 1
}
[[ -n "${STEAM_CLIENT}" ]] || STEAM_CLIENT="${HOME}/.local/share/Steam"

PROTON_BIN=""
if [[ -n "${PROTON_PATH:-}" && -x "${PROTON_PATH}/proton" ]]; then
  PROTON_BIN="${PROTON_PATH}/proton"
else
  while IFS= read -r lib; do
    for name in "Proton - Experimental" "Proton 10.0" "Proton 9.0" "Proton 8.0"; do
      if [[ -x "${lib}/steamapps/common/${name}/proton" ]]; then
        PROTON_BIN="${lib}/steamapps/common/${name}/proton"
        break 2
      fi
    done
    for ge in "${lib}/compatibilitytools.d"/GE-Proton*/proton; do
      if [[ -x "${ge}" ]]; then
        PROTON_BIN="${ge}"
        break 2
      fi
    done
  done < <(steam_libraries)
fi
[[ -n "${PROTON_BIN}" ]] || {
  echo "ERROR: No Proton installation found. Set PROTON_PATH=/path/to/Proton" >&2
  exit 1
}

# Convert Linux path to Wine Z:\ path so FO3WithMe finds Fallout3.exe immediately inside Proton.
GAME_DIR_WIN="Z:$(printf '%s' "${GAME_DIR}" | tr '/' '\\')"

export STEAM_COMPAT_DATA_PATH="${COMPAT_DATA}"
export STEAM_COMPAT_CLIENT_INSTALL_PATH="${STEAM_CLIENT}"
export SteamAppId="${APP_ID}"
export SteamGameId="${APP_ID}"
export FO3COOP_GAME_DIR="${GAME_DIR_WIN}"
export WINEDLLOVERRIDES="${WINEDLLOVERRIDES:+${WINEDLLOVERRIDES};}d3d9=n,b"

cd "${PKG_DIR}"
if [[ $# -eq 0 ]]; then
  # No arguments: the launcher. fo3coop.exe alone only prints its usage and closes at once.
  if [[ ! -f "${PKG_DIR}/FO3WithMe-Launcher.exe" ]]; then
    echo "ERROR: FO3WithMe-Launcher.exe not found in ${PKG_DIR}." >&2
    echo "  Re-extract the FO3WithMe Linux package, or start a session without it:" >&2
    echo "    ./play-linux.sh host --name YourName" >&2
    echo "    ./play-linux.sh join --server HOST_IP:7850 --name YourName" >&2
    exit 1
  fi
  exec "${PROTON_BIN}" run "${PKG_DIR}/FO3WithMe-Launcher.exe"
fi
exec "${PROTON_BIN}" run "${PKG_DIR}/fo3coop.exe" "$@"
