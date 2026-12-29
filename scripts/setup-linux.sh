#!/usr/bin/env bash
# Prepares a Fallout 3 GOTY (Steam / Proton) install on Linux or Steam Deck for FO3WithMe.
# Safe to run repeatedly: every step verifies hashes and skips what is already done.
#
# Usage:
#   ./scripts/setup-linux.sh [--game-dir <path>] [--proton-prefix <path>] [--remaster] [--remove-remaster] [--reset-preset]

set -euo pipefail

PATCHER_COMMIT="cfffc7130ece6a4d1eea317aa1dd014b36880f60"
PATCH_URL="https://raw.githubusercontent.com/c6-dev/FalloutAnniversaryPatcher/${PATCHER_COMMIT}/code/bin/patch_steam.vcdiff"
PATCH_SHA256="b12c343af73c8374d956d989febcb87c31d6782faca7c2a10fca0b62882ffde3"
PATCH_GOG_URL="https://raw.githubusercontent.com/c6-dev/FalloutAnniversaryPatcher/${PATCHER_COMMIT}/code/bin/patch_gog.vcdiff"
PATCH_GOG_SHA256="6b1dce2a7d61755cf495c4ed08fe7b66d881b98cf0eaf7776fda253ac5876529"

XDELTA_URL="https://github.com/jmacd/xdelta-gpl/releases/download/v3.1.0/xdelta3-3.1.0-x86_64.exe.zip"
XDELTA_SHA256="b10e0d1df3e212e5a2d37d5c088d2f72ecec760bc3c26caeca51499c3118b93a"

FOSE_URL="https://fose.silverlock.org/beta/fose_v1_3_beta2.7z"
FOSE_SHA256="67be7d78fac301acac0491d34020ed2a0b98b9b06ce0b4f5ea26d9da21351e04"

EXE_STEAM_1704="6d09781426a5c61aed59addec130a8009849e3c7"
EXE_PATCHED="2e57141a77a5aee21518755eb32245663036eef4"
EXE_GOG_1703="feb875f0eec87d2d4854c56dd9cf1f75ec07a3b3"

RESHADE_URL="https://reshade.me/downloads/ReShade_Setup_6.8.0.exe"
RESHADE_SHA256="207aea16205fbf952bc8fe1879966672454cf04002e7ad34237c7990a5b3c0b4"
SHADERS_COMMIT="fd0022170615ce0d8162d219bff07232fa6dd84f"
SHADERS_URL="https://github.com/crosire/reshade-shaders/archive/${SHADERS_COMMIT}.zip"
SHADERS_SHA256="a3b110ba5118f3b944d74f0b0746c21280071d389ed98d615bf3c4b3a1778586"
QUINT_COMMIT="98fed77b26669202027f575a6d8f590426c21ebd"
QUINT_URL="https://github.com/martymcmodding/qUINT/archive/${QUINT_COMMIT}.zip"
QUINT_SHA256="2f6ff2f5dd39ff400c07ecbbfd1156604459f44d9028d07fa6d98b84d4cfbfa9"

GAME_DIR=""
PROTON_PREFIX=""
INSTALL_REMASTER=0
REMOVE_REMASTER=0
RESET_PRESET=0

while [[ $# -gt 0 ]]; do
  case "$1" in
    --game-dir)       GAME_DIR="$2"; shift 2 ;;
    --proton-prefix)  PROTON_PREFIX="$2"; shift 2 ;;
    --remaster)       INSTALL_REMASTER=1; shift ;;
    --remove-remaster) REMOVE_REMASTER=1; shift ;;
    --reset-preset)   RESET_PRESET=1; shift ;;
    -h|--help)
      sed -n '2,8p' "$0" | sed 's/^# \?//'
      exit 0
      ;;
    *)
      echo "Unknown option: $1" >&2
      exit 1
      ;;
  esac
done

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"
# Works both inside a release zip (root has fo3coop_fose.dll) and inside a git checkout.
if [[ -f "${SCRIPT_DIR}/fo3coop_fose.dll" ]]; then
  PKG_DIR="${SCRIPT_DIR}"
elif [[ -f "${ROOT_DIR}/fo3coop_fose.dll" ]]; then
  PKG_DIR="${ROOT_DIR}"
elif [[ -f "${ROOT_DIR}/build/win32/bin/Release/fo3coop_fose.dll" ]]; then
  PKG_DIR="${ROOT_DIR}/build/win32/bin/Release"
elif [[ -f "${ROOT_DIR}/build/win32/bin/Debug/fo3coop_fose.dll" ]]; then
  PKG_DIR="${ROOT_DIR}/build/win32/bin/Debug"
else
  PKG_DIR="${ROOT_DIR}"
fi

ASSETS_DIR="${PKG_DIR}/assets"
[[ -d "${ASSETS_DIR}/menus" ]] || ASSETS_DIR="${ROOT_DIR}/assets"
VISUALS_DIR="${PKG_DIR}/visuals"
[[ -d "${VISUALS_DIR}" ]] || VISUALS_DIR="${ROOT_DIR}/visuals"

CACHE_DIR="${XDG_CACHE_HOME:-$HOME/.cache}/fo3withme"
mkdir -p "${CACHE_DIR}"

step() { printf '\n\033[1;36m== %s\033[0m\n' "$1"; }
ok()   { printf '   \033[0;32mok\033[0m  %s\n' "$1"; }
warn() { printf '   \033[0;33m!!\033[0m  %s\n' "$1"; }
die()  { printf '\033[0;31mERROR:\033[0m %s\n' "$1" >&2; exit 1; }

sha256_of() { sha256sum "$1" | awk '{print tolower($1)}'; }
sha1_of()   { sha1sum "$1" | awk '{print tolower($1)}'; }

download_pinned() {
  local url="$1" expected="$2" dest="$3"
  if [[ ! -f "${dest}" ]] || [[ "$(sha256_of "${dest}")" != "${expected}" ]]; then
    curl -fsSL -A "Mozilla/5.0" -o "${dest}" "${url}"
  fi
  local got
  got="$(sha256_of "${dest}")"
  if [[ "${got}" != "${expected}" ]]; then
    rm -f "${dest}"
    die "Download of ${url} failed SHA-256 check (got ${got}, expected ${expected})."
  fi
}

extract_archive() {
  local archive="$1" dest="$2"
  mkdir -p "${dest}"
  if command -v 7z >/dev/null 2>&1; then
    7z x -y -o"${dest}" "${archive}" >/dev/null
  elif command -v 7zz >/dev/null 2>&1; then
    7zz x -y -o"${dest}" "${archive}" >/dev/null
  elif command -v bsdtar >/dev/null 2>&1; then
    bsdtar -xf "${archive}" -C "${dest}"
  elif [[ "${archive}" == *.zip ]] && command -v unzip >/dev/null 2>&1; then
    unzip -qo "${archive}" -d "${dest}"
  else
    die "Need '7z', 'bsdtar', or 'unzip' to extract ${archive}."
  fi
}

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

find_proton() {
  if [[ -n "${PROTON_PATH:-}" && -x "${PROTON_PATH}/proton" ]]; then
    printf '%s\n' "${PROTON_PATH}/proton"
    return 0
  fi
  local lib
  while IFS= read -r lib; do
    for name in "Proton - Experimental" "Proton 10.0" "Proton 9.0" "Proton 8.0"; do
      if [[ -x "${lib}/steamapps/common/${name}/proton" ]]; then
        printf '%s\n' "${lib}/steamapps/common/${name}/proton"
        return 0
      fi
    done
    local ge
    for ge in "${lib}/compatibilitytools.d"/GE-Proton*/proton; do
      if [[ -x "${ge}" ]]; then
        printf '%s\n' "${ge}"
        return 0
      fi
    done
  done < <(steam_libraries)
  return 1
}

if [[ -z "${GAME_DIR}" ]]; then
  while IFS= read -r lib; do
    for folder in "Fallout 3 goty" "Fallout 3"; do
      if [[ -f "${lib}/steamapps/common/${folder}/Fallout3.exe" ]]; then
        GAME_DIR="${lib}/steamapps/common/${folder}"
        break 2
      fi
    done
  done < <(steam_libraries)
fi
[[ -n "${GAME_DIR}" && -f "${GAME_DIR}/Fallout3.exe" ]] || die "Fallout 3 not found in Steam libraries. Pass --game-dir <path>."

APP_ID="22370"
if [[ -z "${PROTON_PREFIX}" ]]; then
  while IFS= read -r lib; do
    for id in 22370 22300; do
      if [[ -d "${lib}/steamapps/compatdata/${id}/pfx" ]]; then
        PROTON_PREFIX="${lib}/steamapps/compatdata/${id}/pfx"
        APP_ID="${id}"
        break 2
      fi
    done
  done < <(steam_libraries)
fi

echo "Fallout 3:     ${GAME_DIR}"
if [[ -n "${PROTON_PREFIX}" ]]; then
  echo "Proton prefix: ${PROTON_PREFIX} (AppID ${APP_ID})"
else
  warn "Proton prefix not found yet — launch Fallout 3 once from Steam first so Proton creates compatdata/${APP_ID}."
fi

# ——— 1. Fallout3.exe 1.7.0.3 ———
step "Fallout3.exe 1.7.0.3 (Anniversary Patcher)"
EXE="${GAME_DIR}/Fallout3.exe"
EXE_SHA="$(sha1_of "${EXE}")"
if [[ "${EXE_SHA}" == "${EXE_PATCHED}" ]]; then
  ok "already 1.7.0.3 (Anniversary Patcher)"
elif [[ "${EXE_SHA}" == "${EXE_STEAM_1704}" || "${EXE_SHA}" == "${EXE_GOG_1703}" ]]; then
  # The GOG delta gives the very same file as the Steam one, so GOG and Steam players can play together.
  if [[ "${EXE_SHA}" == "${EXE_STEAM_1704}" ]]; then
    EXE_FROM="Steam's 1.7.0.4"
    PATCH_FILE="${CACHE_DIR}/patch_steam.vcdiff"
    download_pinned "${PATCH_URL}" "${PATCH_SHA256}" "${PATCH_FILE}"
  else
    EXE_FROM="GOG's 1.7.0.3"
    PATCH_FILE="${CACHE_DIR}/patch_gog.vcdiff"
    download_pinned "${PATCH_GOG_URL}" "${PATCH_GOG_SHA256}" "${PATCH_FILE}"
  fi

  BACKUP="${GAME_DIR}/Fallout3_backup.exe"
  [[ -f "${BACKUP}" ]] || cp "${EXE}" "${BACKUP}"
  [[ "$(sha1_of "${BACKUP}")" == "${EXE_SHA}" ]] || die "${BACKUP} exists but is not ${EXE_FROM}."

  PATCHED_OUT="${CACHE_DIR}/Fallout3.patched.exe"
  rm -f "${PATCHED_OUT}"
  if command -v xdelta3 >/dev/null 2>&1; then
    xdelta3 -d -f -s "${BACKUP}" "${PATCH_FILE}" "${PATCHED_OUT}"
  else
    # Fallback for Steam Deck / read-only OS: run pinned xdelta3.exe via Proton.
    PROTON_BIN="$(find_proton || true)"
    [[ -n "${PROTON_BIN}" && -n "${PROTON_PREFIX}" ]] || die "xdelta3 is not installed and no Proton runtime was found. Install xdelta3 (e.g. sudo apt install xdelta3) and re-run."
    XDELTA_ZIP="${CACHE_DIR}/xdelta3.zip"
    download_pinned "${XDELTA_URL}" "${XDELTA_SHA256}" "${XDELTA_ZIP}"
    XDELTA_DIR="${CACHE_DIR}/xdelta3"
    [[ -d "${XDELTA_DIR}" ]] || extract_archive "${XDELTA_ZIP}" "${XDELTA_DIR}"
    XDELTA_EXE="$(find "${XDELTA_DIR}" -maxdepth 3 -iname 'xdelta3*.exe' | head -n 1)"
    [[ -n "${XDELTA_EXE}" ]] || die "xdelta3.exe missing from archive."
    STEAM_ROOT="$(dirname "$(dirname "$(dirname "${PROTON_PREFIX}")")")"
    STEAM_COMPAT_DATA_PATH="$(dirname "${PROTON_PREFIX}")" \
    STEAM_COMPAT_CLIENT_INSTALL_PATH="${STEAM_ROOT}" \
      "${PROTON_BIN}" run "${XDELTA_EXE}" -d -f -s "Z:${BACKUP}" "Z:${PATCH_FILE}" "Z:${PATCHED_OUT}"
  fi

  [[ -f "${PATCHED_OUT}" && "$(sha1_of "${PATCHED_OUT}")" == "${EXE_PATCHED}" ]] || die "Patched executable SHA-1 mismatch. Fallout3.exe was not modified."
  cp -f "${PATCHED_OUT}" "${EXE}"
  ok "patched ${EXE_FROM} to 1.7.0.3 (original kept as Fallout3_backup.exe)"
else
  die "Fallout3.exe has an unknown SHA-1 (${EXE_SHA}). Expected Steam's 1.7.0.4, GOG's 1.7.0.3 or the patched 1.7.0.3."
fi

# ——— 2. FOSE 1.3 beta 2 ———
step "FOSE 1.3 beta 2"
FOSE_ARCHIVE="${CACHE_DIR}/fose_v1_3_beta2.7z"
download_pinned "${FOSE_URL}" "${FOSE_SHA256}" "${FOSE_ARCHIVE}"
FOSE_DIR="${CACHE_DIR}/fose"
if [[ ! -f "${FOSE_DIR}/fose_1_7.dll" ]]; then
  extract_archive "${FOSE_ARCHIVE}" "${FOSE_DIR}"
fi
for f in fose_1_7.dll fose_1_7ng.dll fose_editor_1_5.dll fose_loader.exe; do
  cp -f "${FOSE_DIR}/${f}" "${GAME_DIR}/${f}"
done
ok "installed into ${GAME_DIR}"

# ——— 3. FO3WithMe plugin, menus, textures, steam_appid & load order ———
step "FO3WithMe plugin, Pip-Boy UI & load order"
[[ -f "${PKG_DIR}/fo3coop_fose.dll" ]] || die "fo3coop_fose.dll not found in ${PKG_DIR}. Run this script from the extracted FO3WithMe Linux package folder."
mkdir -p "${GAME_DIR}/Data/FOSE/Plugins"
cp -f "${PKG_DIR}/fo3coop_fose.dll" "${GAME_DIR}/Data/FOSE/Plugins/fo3coop_fose.dll"
ok "plugin installed (Data/FOSE/Plugins/fo3coop_fose.dll)"

if [[ -d "${ASSETS_DIR}/menus/FO3Coop" ]]; then
  mkdir -p "${GAME_DIR}/Data/Menus/FO3Coop"
  cp -rf "${ASSETS_DIR}/menus/FO3Coop/." "${GAME_DIR}/Data/Menus/FO3Coop/"
fi
if [[ -d "${ASSETS_DIR}/textures/Interface" ]]; then
  mkdir -p "${GAME_DIR}/Data/Textures/Interface"
  cp -rf "${ASSETS_DIR}/textures/Interface/." "${GAME_DIR}/Data/Textures/Interface/"
fi
ok "native Pip-Boy UI menus and textures installed"

printf '%s\n' "${APP_ID}" > "${GAME_DIR}/steam_appid.txt"
ok "steam_appid.txt written (${APP_ID})"

# Stamp official DLC timestamps in vanilla release order so compat matches Windows hosts. The same
# dates `fo3coop doctor` checks and sets (canonicalTime in launcher/src/main.cpp): 2008-10-28
# 12:00 UTC plus each DLC's days after it, or the launcher reports the load order as not fixed.
MASTERS=(Fallout3.esm Anchorage.esm ThePitt.esm BrokenSteel.esm PointLookout.esm Zeta.esm)
BASE_EPOCH=1225195200  # 2008-10-28 12:00:00 UTC
DAYS=(0 91 147 189 238 279)
i=0
for esm in "${MASTERS[@]}"; do
  if [[ -f "${GAME_DIR}/Data/${esm}" ]]; then
    touch -d "@$((BASE_EPOCH + DAYS[i] * 86400))" "${GAME_DIR}/Data/${esm}"
  fi
  i=$((i + 1))
done
ok "DLC load-order timestamps stamped"

if [[ -n "${PROTON_PREFIX}" ]]; then
  LOCAL_FO3="${PROTON_PREFIX}/drive_c/users/steamuser/AppData/Local/Fallout3"
  mkdir -p "${LOCAL_FO3}"
  {
    for esm in "${MASTERS[@]}"; do
      [[ -f "${GAME_DIR}/Data/${esm}" ]] && printf '%s\r\n' "${esm}"
    done
  } > "${LOCAL_FO3}/plugins.txt"
  ok "plugins.txt written to Proton prefix"
fi

# ——— 4. Optional ReShade Remaster ———
if [[ "${REMOVE_REMASTER}" -eq 1 ]]; then
  step "Removing ReShade Remaster"
  rm -f "${GAME_DIR}/d3d9.dll" "${GAME_DIR}/d3d9.dll.fo3coop-disabled" \
        "${GAME_DIR}/ReShade.ini" "${GAME_DIR}/FO3Coop-Remaster.ini" \
        "${GAME_DIR}/ReShade.log" "${GAME_DIR}/ReShade.log1" "${GAME_DIR}/ReShade.log2"
  [[ -f "${GAME_DIR}/reshade-shaders/installed-by-fo3coop.txt" ]] && rm -rf "${GAME_DIR}/reshade-shaders"
  ok "ReShade removed — Fallout 3 renders original visuals"
elif [[ "${INSTALL_REMASTER}" -eq 1 ]]; then
  step "Installing ReShade 6.8.0 + qUINT Remaster"
  SETUP_EXE="${CACHE_DIR}/ReShade_Setup_6.8.0.exe"
  download_pinned "${RESHADE_URL}" "${RESHADE_SHA256}" "${SETUP_EXE}"
  RDIR="${CACHE_DIR}/reshade-6.8.0"
  [[ -f "${RDIR}/ReShade32.dll" ]] || extract_archive "${SETUP_EXE}" "${RDIR}"
  cp -f "${RDIR}/ReShade32.dll" "${GAME_DIR}/d3d9.dll"

  SZIP="${CACHE_DIR}/reshade-shaders-${SHADERS_COMMIT}.zip"
  QZIP="${CACHE_DIR}/qUINT-${QUINT_COMMIT}.zip"
  download_pinned "${SHADERS_URL}" "${SHADERS_SHA256}" "${SZIP}"
  download_pinned "${QUINT_URL}" "${QUINT_SHA256}" "${QZIP}"
  SDIR="${CACHE_DIR}/reshade-shaders-${SHADERS_COMMIT}"
  QDIR="${CACHE_DIR}/qUINT-${QUINT_COMMIT}"
  [[ -d "${SDIR}" ]] || extract_archive "${SZIP}" "${SDIR}"
  [[ -d "${QDIR}" ]] || extract_archive "${QZIP}" "${QDIR}"

  mkdir -p "${GAME_DIR}/reshade-shaders/Shaders" "${GAME_DIR}/reshade-shaders/Textures"
  cp -rf "${SDIR}/reshade-shaders-${SHADERS_COMMIT}/Shaders/." "${GAME_DIR}/reshade-shaders/Shaders/"
  cp -rf "${SDIR}/reshade-shaders-${SHADERS_COMMIT}/Textures/." "${GAME_DIR}/reshade-shaders/Textures/"
  cp -rf "${QDIR}/qUINT-${QUINT_COMMIT}/Shaders/." "${GAME_DIR}/reshade-shaders/Shaders/"
  printf 'reshade-shaders %s\nqUINT %s\n' "${SHADERS_COMMIT}" "${QUINT_COMMIT}" > "${GAME_DIR}/reshade-shaders/installed-by-fo3coop.txt"

  for f in ReShade.ini FO3Coop-Remaster.ini; do
    if [[ "${RESET_PRESET}" -eq 1 || ! -f "${GAME_DIR}/${f}" ]] && [[ -f "${VISUALS_DIR}/${f}" ]]; then
      cp -f "${VISUALS_DIR}/${f}" "${GAME_DIR}/${f}"
    fi
  done
  ok "ReShade 6.8.0 + FO3Coop-Remaster preset installed (remember WINEDLLOVERRIDES=\"d3d9=n,b\")"
fi

echo ""
echo "Setup complete! To play on Linux / Steam Deck:"
echo "  1. Run the launcher via Proton:"
echo "       ${SCRIPT_DIR}/play-linux.sh"
echo "  2. Or set Steam Launch Options on Fallout 3 GOTY (works in Steam Deck Gaming Mode):"
echo "       WINEDLLOVERRIDES=\"d3d9=n,b\" ${SCRIPT_DIR}/play-linux.sh # %command%"
