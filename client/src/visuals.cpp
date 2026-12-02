#include "visuals.h"

#include <windows.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#include "fo3coop/game_files.h"
#include "fo3coop/log.h"

namespace {

namespace fs = std::filesystem;

struct VisualState {
  std::mutex mu;
  bool initialized = false;
  bool enabled = false;
  bool reshadeLoaded = false;
  bool reshadeInstalled = false;
  uint32_t keyEffectsVk = VK_SCROLL;  // 145 from visuals/ReShade.ini
  fs::path gameDir;
  fs::path reshadeIni;
  fs::path fallbackPref;
} gV;

std::string trim(const std::string& s) {
  size_t a = 0;
  while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
  size_t b = s.size();
  while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
  return s.substr(a, b - a);
}

bool readIniValue(const fs::path& path, const std::string& section, const std::string& key, std::string& out) {
  std::ifstream in(path);
  if (!in) return false;
  std::string line, curSec;
  while (std::getline(in, line)) {
    const std::string t = trim(line);
    if (t.empty() || t[0] == ';' || t[0] == '#') continue;
    if (t.front() == '[' && t.back() == ']') {
      curSec = t.substr(1, t.size() - 2);
      continue;
    }
    if (_stricmp(curSec.c_str(), section.c_str()) != 0) continue;
    const size_t eq = t.find('=');
    if (eq == std::string::npos) continue;
    if (_stricmp(trim(t.substr(0, eq)).c_str(), key.c_str()) == 0) {
      out = trim(t.substr(eq + 1));
      return true;
    }
  }
  return false;
}

void writeIniValue(const fs::path& path, const std::string& section, const std::string& key, const std::string& value) {
  std::vector<std::string> lines;
  if (std::ifstream in(path); in) {
    std::string line;
    while (std::getline(in, line)) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      lines.push_back(line);
    }
  }

  bool inSec = false;
  bool foundSec = false;
  bool written = false;
  size_t insertPos = lines.size();

  for (size_t i = 0; i < lines.size(); ++i) {
    const std::string t = trim(lines[i]);
    if (!t.empty() && t.front() == '[' && t.back() == ']') {
      if (inSec && !written) {
        insertPos = i;
        break;
      }
      inSec = _stricmp(t.substr(1, t.size() - 2).c_str(), section.c_str()) == 0;
      if (inSec) foundSec = true;
      continue;
    }
    if (!inSec || t.empty() || t[0] == ';' || t[0] == '#') continue;
    const size_t eq = t.find('=');
    if (eq != std::string::npos && _stricmp(trim(t.substr(0, eq)).c_str(), key.c_str()) == 0) {
      lines[i] = key + "=" + value;
      written = true;
      break;
    }
  }

  if (!written) {
    if (foundSec) {
      lines.insert(lines.begin() + static_cast<ptrdiff_t>(insertPos), key + "=" + value);
    } else {
      if (!lines.empty()) lines.push_back("");
      lines.push_back("[" + section + "]");
      lines.push_back(key + "=" + value);
    }
  }

  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  for (const auto& l : lines) out << l << "\r\n";
}

bool detectReshadeLoaded(const fs::path& gameDir) {
  HMODULE mod = GetModuleHandleA("d3d9.dll");
  if (!mod || gameDir.empty()) return false;
  wchar_t modPath[MAX_PATH] = {};
  if (!GetModuleFileNameW(mod, modPath, MAX_PATH)) return false;
  std::error_code ec;
  const fs::path p = fs::weakly_canonical(modPath, ec);
  const fs::path g = fs::weakly_canonical(gameDir / "d3d9.dll", ec);
  return !ec && p == g;
}

void sendReshadeToggleKey(HWND hwnd, uint32_t vk) {
  if (!hwnd || vk == 0) return;
  const UINT sc = MapVirtualKeyA(vk, MAPVK_VK_TO_VSC);
  const LPARAM downLp = 1 | (static_cast<LPARAM>(sc) << 16);
  const LPARAM upLp = 1 | (static_cast<LPARAM>(sc) << 16) | (1 << 30) | (1 << 31);
  PostMessageW(hwnd, WM_KEYDOWN, static_cast<WPARAM>(vk), downLp);
  PostMessageW(hwnd, WM_KEYUP, static_cast<WPARAM>(vk), upLp);
}

}  // namespace

void Visuals::init() {
  std::lock_guard<std::mutex> lock(gV.mu);
  if (gV.initialized) return;
  gV.initialized = true;

  if (auto dir = fo3coop::files::findGameDir()) gV.gameDir = *dir;
  gV.reshadeIni = gV.gameDir.empty() ? fs::path{} : (gV.gameDir / "ReShade.ini");
  gV.fallbackPref = fo3coop::files::coopDir() / "visuals_enabled.txt";

  std::error_code ec;
  gV.reshadeInstalled = !gV.gameDir.empty() && fs::exists(gV.gameDir / "d3d9.dll", ec) && fs::exists(gV.reshadeIni, ec);
  gV.reshadeLoaded = detectReshadeLoaded(gV.gameDir);

  if (gV.reshadeInstalled) {
    std::string keyVal;
    if (readIniValue(gV.reshadeIni, "INPUT", "KeyEffects", keyVal)) {
      const unsigned long parsed = std::strtoul(keyVal.c_str(), nullptr, 10);
      if (parsed > 0 && parsed < 256) gV.keyEffectsVk = static_cast<uint32_t>(parsed);
    }
    std::string noEff;
    if (readIniValue(gV.reshadeIni, "GENERAL", "NoEffects", noEff)) {
      gV.enabled = (noEff == "0");
    } else {
      gV.enabled = true;
    }
  } else {
    std::ifstream in(gV.fallbackPref);
    int v = 0;
    if (in >> v) gV.enabled = (v != 0);
  }

  LOG_INFO("visuals: enabled=%d reshadeInstalled=%d reshadeLoaded=%d keyVk=%u", gV.enabled ? 1 : 0, gV.reshadeInstalled ? 1 : 0,
           gV.reshadeLoaded ? 1 : 0, gV.keyEffectsVk);
}

Visuals::Status Visuals::status() {
  init();
  std::lock_guard<std::mutex> lock(gV.mu);
  Status s;
  s.enabled = gV.enabled;
  s.reshadeLoaded = gV.reshadeLoaded;
  s.reshadeInstalled = gV.reshadeInstalled;
  if (gV.reshadeLoaded)
    s.detail = "ReShade Remaster (MXAO + Lightroom + Bloom + Sharpen)";
  else if (gV.reshadeInstalled)
    s.detail = "ReShade installed (restart game to apply)";
  else
    s.detail = "Built-in color pass (run setup-visuals.ps1 for ReShade)";
  return s;
}

bool Visuals::enabled() {
  init();
  std::lock_guard<std::mutex> lock(gV.mu);
  return gV.enabled;
}

bool Visuals::useBuiltinPass() {
  init();
  std::lock_guard<std::mutex> lock(gV.mu);
  return gV.enabled && !gV.reshadeLoaded;
}

void Visuals::setEnabled(bool on, HWND gameHwnd) {
  init();
  std::lock_guard<std::mutex> lock(gV.mu);
  if (gV.enabled == on) return;
  gV.enabled = on;

  if (gV.reshadeInstalled && !gV.reshadeIni.empty()) {
    writeIniValue(gV.reshadeIni, "GENERAL", "NoEffects", on ? "0" : "1");
    if (gV.reshadeLoaded) sendReshadeToggleKey(gameHwnd, gV.keyEffectsVk);
  } else {
    std::error_code ec;
    fs::create_directories(gV.fallbackPref.parent_path(), ec);
    std::ofstream out(gV.fallbackPref, std::ios::trunc);
    if (out) out << (on ? "1\n" : "0\n");
  }
  LOG_INFO("visuals: toggled -> %s (reshadeLoaded=%d)", on ? "ON" : "OFF", gV.reshadeLoaded ? 1 : 0);
}

void Visuals::toggle(HWND gameHwnd) { setEnabled(!enabled(), gameHwnd); }
