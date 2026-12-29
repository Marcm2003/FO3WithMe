// FO3WithMe-Launcher.exe — lightweight native Win32 GUI launcher for FO3WithMe.
//
// Zero external runtime dependencies: lets players pick their Fallout 3 folder, run the
// one-click setup / doctor check, toggle optional ReShade Remaster graphics, and host or
// join a co-op session without touching a terminal.

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shobjidl.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "fo3coop/game_files.h"
#include "fo3coop/version.h"

#pragma comment(linker, \
    "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace fs = std::filesystem;

namespace {

constexpr int kIconId = 101;
constexpr UINT WM_DOCTOR_DONE = WM_APP + 1;
constexpr UINT WM_SETUP_DONE = WM_APP + 2;
constexpr UINT WM_GAME_DONE = WM_APP + 3;
constexpr UINT WM_VISUALS_DONE = WM_APP + 4;
constexpr WPARAM kSetupInstallerSkipped = 1;  // WM_SETUP_DONE: the exe/FOSE step needs doing by hand

// Control IDs
enum CtrlId : int {
  kEdGameDir = 1001,
  kBtnBrowse = 1002,
  kBtnCheck = 1003,
  kBtnSetup = 1004,
  kLblStatus = 1005,
  kEdName = 1006,
  kBtnModeHost = 1007,
  kBtnModeJoin = 1008,
  kLblPortOrSrv = 1009,
  kEdPort = 1010,
  kChkLocalOnly = 1011,
  kEdServer = 1012,
  kLblHostIp = 1013,
  kBtnCopyIp = 1014,
  kLblVisuals = 1015,
  kBtnVisOff = 1016,
  kBtnVisOn = 1017,
  kBtnDispFull = 1018,
  kBtnDispWin = 1019,
  kCmbRes = 1020,
  kBtnShadLow = 1021,
  kBtnShadHigh = 1022,
  kBtnShadUltra = 1023,
  kBtnLaunch = 1024,
  kBtnLogs = 1025,
  kBtnGithub = 1026,
  kBtnDiscord = 1027,
  kBtnColAuto = 1030,
  kBtnColCyan = 1031,
  kBtnColGreen = 1032,
  kBtnColAmber = 1033,
  kBtnColRed = 1034,
  kBtnColPurple = 1035,
  kBtnColBlue = 1036,
  kBtnColCustom = 1037,
};

struct PillPreset {
  int id;
  uint32_t rgb;  // 0x00RRGGBB (0 = auto)
  const wchar_t* label;
};

constexpr PillPreset kPillPresets[] = {
    {kBtnColAuto, 0x000000u, L"Auto"},
    {kBtnColCyan, 0x41DCFFu, L""},
    {kBtnColGreen, 0x24FF88u, L""},
    {kBtnColAmber, 0xFFC34Bu, L""},
    {kBtnColRed, 0xFF4D5Au, L""},
    {kBtnColPurple, 0xE066FFu, L""},
    {kBtnColBlue, 0x4D8BFFu, L""},
};

// Pip-Boy 3000 dark phosphor palette
constexpr COLORREF kColBg = RGB(8, 18, 12);
constexpr COLORREF kColPanel = RGB(13, 29, 19);
constexpr COLORREF kColInput = RGB(10, 23, 15);
constexpr COLORREF kColBorder = RGB(30, 74, 48);
constexpr COLORREF kColAccent = RGB(36, 255, 136);
constexpr COLORREF kColAccentHover = RGB(72, 255, 158);
constexpr COLORREF kColAccentDim = RGB(22, 130, 72);
constexpr COLORREF kColText = RGB(216, 245, 229);
constexpr COLORREF kColMuted = RGB(130, 178, 150);
constexpr COLORREF kColWarn = RGB(255, 190, 72);
constexpr COLORREF kColErr = RGB(255, 96, 96);
constexpr COLORREF kColBtnBg = RGB(16, 38, 25);
constexpr COLORREF kColBtnHover = RGB(24, 56, 37);
constexpr COLORREF kColBtnDarkText = RGB(6, 20, 11);

struct DoctorSummary {
  bool ready = false;
  bool needsScriptSetup = false;  // Steam 1.7.0.4 or GOG exe to patch, or FOSE missing
  bool needsDoctorFix = false;    // plugin/assets/load-order/appid
  std::wstring summary;
  std::wstring detail;
};

struct AppState {
  HWND hwnd = nullptr;
  HINSTANCE hInst = nullptr;
  HICON hIconBig = nullptr;
  HICON hIconSmall = nullptr;
  HBRUSH brBg = nullptr;
  HBRUSH brPanel = nullptr;
  HBRUSH brInput = nullptr;
  HFONT fTitle = nullptr;
  HFONT fSection = nullptr;
  HFONT fBody = nullptr;
  HFONT fMono = nullptr;
  HFONT fBtnBig = nullptr;

  bool hostMode = true;
  bool localOnly = false;
  bool gameRunning = false;
  bool busySetup = false;
  bool doctorReady = false;
  bool doctorNeedsScript = false;
  bool doctorNeedsFix = false;
  COLORREF statusColor = kColMuted;

  std::wstring hostIp;
  std::wstring statusText = L"Checking Fallout 3 installation...";
  std::wstring visualsStatus = L"Not installed (optional SSGI + reflections)";
  bool visualsInstalled = false;
  bool visualsEnabled = false;
  bool fullscreen = false;
  int resW = 1920;
  int resH = 1080;
  int shadowRes = 1024;  // 512, 1024, 2048
  uint32_t pillColor = 0;  // 0 = auto (cyan party / amber solo), else 0x00RRGGBB
  COLORREF customColors[16] = {};
  std::vector<std::pair<int, int>> resChoices;

  int hoverCtrl = 0;
  std::mutex resultMu;
  DoctorSummary pendingDoctor;
  DWORD lastGameCode = 0;
} g;

fs::path selfDir() {
  wchar_t buf[MAX_PATH] = {};
  GetModuleFileNameW(nullptr, buf, MAX_PATH);
  return fs::path(buf).parent_path();
}

// Wine (Proton on Linux, Winlator on Android) has no Windows PowerShell, so the installer script can't run there:
// powershell.exe is at best a stub that opens a blank console and closes.
bool underWine() {
  const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
  return ntdll && GetProcAddress(ntdll, "wine_get_version") != nullptr;
}

fs::path findScript(const wchar_t* name) {
  std::error_code ec;
  fs::path p = selfDir();
  for (int i = 0; i < 6; ++i) {
    for (const fs::path& cand : {p / name, p / L"scripts" / name}) {
      if (fs::exists(cand, ec)) return cand;
    }
    if (!p.has_parent_path() || p == p.parent_path()) break;
    p = p.parent_path();
  }
  return {};
}

std::wstring widenUtf8(const std::string& s) {
  if (s.empty()) return {};
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  if (n <= 0) return {};
  std::wstring out(static_cast<size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
  return out;
}

std::string narrowUtf8(const std::wstring& s) {
  if (s.empty()) return {};
  const int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
  if (n <= 0) return {};
  std::string out(static_cast<size_t>(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n, nullptr, nullptr);
  return out;
}

std::wstring trimW(std::wstring s) {
  auto isSp = [](wchar_t c) { return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n'; };
  while (!s.empty() && isSp(s.front())) s.erase(s.begin());
  while (!s.empty() && isSp(s.back())) s.pop_back();
  return s;
}

std::wstring getText(int id) {
  HWND h = GetDlgItem(g.hwnd, id);
  if (!h) return {};
  const int len = GetWindowTextLengthW(h);
  if (len <= 0) return {};
  std::wstring s(static_cast<size_t>(len), L'\0');
  GetWindowTextW(h, s.data(), len + 1);
  return trimW(s);
}

void setText(int id, const std::wstring& text) {
  if (HWND h = GetDlgItem(g.hwnd, id)) SetWindowTextW(h, text.c_str());
}

std::wstring quoteArg(const std::wstring& s) {
  std::wstring out = L"\"";
  for (wchar_t c : s) {
    if (c == L'"') out += L"\\\"";
    else out += c;
  }
  out += L"\"";
  return out;
}

std::wstring quotePs(const std::wstring& s) {
  std::wstring out = L"'";
  for (wchar_t c : s) {
    if (c == L'\'') out += L"''";
    else out += c;
  }
  out += L"'";
  return out;
}

// Prefer Tailscale 100.x or private LAN IPv4 address for easy friend sharing.
std::wstring detectHostIp() {
  ULONG sz = 16384;
  std::vector<BYTE> buf(sz);
  auto* addrs = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data());
  if (GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr, addrs, &sz) ==
      ERROR_BUFFER_OVERFLOW) {
    buf.resize(sz);
    addrs = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data());
  }
  if (GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr, addrs, &sz) !=
      NO_ERROR) {
    return L"127.0.0.1";
  }

  std::string tailscale, lan;
  for (auto* a = addrs; a; a = a->Next) {
    if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
    for (auto* u = a->FirstUnicastAddress; u; u = u->Next) {
      if (!u->Address.lpSockaddr || u->Address.lpSockaddr->sa_family != AF_INET) continue;
      auto* sin = reinterpret_cast<sockaddr_in*>(u->Address.lpSockaddr);
      char ip[64] = {};
      if (!inet_ntop(AF_INET, &sin->sin_addr, ip, sizeof ip)) continue;
      const std::string s(ip);
      if (s.rfind("100.", 0) == 0 && tailscale.empty()) tailscale = s;
      else if ((s.rfind("192.168.", 0) == 0 || s.rfind("10.", 0) == 0 || s.rfind("172.", 0) == 0) && lan.empty()) lan = s;
    }
  }
  if (!tailscale.empty()) return widenUtf8(tailscale);
  if (!lan.empty()) return widenUtf8(lan);
  return L"127.0.0.1";
}

// Minimal INI persistence in Documents\My Games\Fallout3\FO3Coop\launcher.ini.
fs::path configFile() { return fo3coop::files::coopDir() / L"launcher.ini"; }

std::wstring readConfig(const wchar_t* key, const std::wstring& fallback) {
  wchar_t buf[1024] = {};
  GetPrivateProfileStringW(L"Launcher", key, fallback.c_str(), buf, static_cast<DWORD>(std::size(buf)), configFile().c_str());
  return buf;
}

std::wstring formatRgbHex(uint32_t rgb) {
  if (rgb == 0) return L"auto";
  wchar_t buf[16] = {};
  std::swprintf(buf, std::size(buf), L"%06X", rgb & 0x00FFFFFFu);
  return buf;
}

uint32_t parseRgbHex(const std::wstring& s) {
  if (s.empty() || s == L"auto" || s == L"AUTO" || s == L"0") return 0u;
  const wchar_t* p = s.c_str();
  if (*p == L'#') ++p;
  wchar_t* end = nullptr;
  const unsigned long v = std::wcstoul(p, &end, 16);
  if (end == p || *end != L'\0') return 0u;
  return static_cast<uint32_t>(v & 0x00FFFFFFu);
}

void saveConfig() {
  std::error_code ec;
  fs::create_directories(configFile().parent_path(), ec);
  const std::wstring cfg = configFile().wstring();
  WritePrivateProfileStringW(L"Launcher", L"GameDir", getText(kEdGameDir).c_str(), cfg.c_str());
  WritePrivateProfileStringW(L"Launcher", L"PlayerName", getText(kEdName).c_str(), cfg.c_str());
  WritePrivateProfileStringW(L"Launcher", L"Mode", g.hostMode ? L"host" : L"join", cfg.c_str());
  WritePrivateProfileStringW(L"Launcher", L"Port", getText(kEdPort).c_str(), cfg.c_str());
  WritePrivateProfileStringW(L"Launcher", L"Server", getText(kEdServer).c_str(), cfg.c_str());
  WritePrivateProfileStringW(L"Launcher", L"LocalOnly", g.localOnly ? L"1" : L"0", cfg.c_str());
  WritePrivateProfileStringW(L"Launcher", L"PillColor", formatRgbHex(g.pillColor).c_str(), cfg.c_str());
}

// Run a console executable silently and capture stdout.
bool runCapture(const fs::path& exe, const std::wstring& args, std::string& out, DWORD& exitCode) {
  SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
  HANDLE rd = nullptr, wr = nullptr;
  if (!CreatePipe(&rd, &wr, &sa, 0)) return false;
  SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);

  STARTUPINFOW si{};
  si.cb = sizeof si;
  si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
  si.wShowWindow = SW_HIDE;
  si.hStdOutput = wr;
  si.hStdError = wr;

  PROCESS_INFORMATION pi{};
  std::wstring cmd = quoteArg(exe.wstring()) + L" " + args;
  const BOOL ok = CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, selfDir().c_str(), &si, &pi);
  CloseHandle(wr);
  if (!ok) {
    CloseHandle(rd);
    return false;
  }

  out.clear();
  char buf[2048];
  DWORD n = 0;
  while (ReadFile(rd, buf, sizeof buf, &n, nullptr) && n > 0) out.append(buf, n);
  CloseHandle(rd);
  WaitForSingleObject(pi.hProcess, 30000);
  GetExitCodeProcess(pi.hProcess, &exitCode);
  CloseHandle(pi.hProcess);
  CloseHandle(pi.hThread);
  return true;
}

// Parse fo3coop doctor --json output cleanly (small flat structure emitted by launcher/src/main.cpp).
DoctorSummary parseDoctorJson(const std::string& json) {
  DoctorSummary r;
  r.ready = json.find("\"ready\":true") != std::string::npos;

  size_t pos = json.find("\"checks\":[");
  if (pos == std::string::npos) {
    r.summary = L"Could not run fo3coop.exe doctor.";
    return r;
  }

  std::vector<std::string> problems;
  while (true) {
    pos = json.find("{\"ok\":", pos);
    if (pos == std::string::npos) break;
    const size_t end = json.find('}', pos);
    if (end == std::string::npos) break;
    const std::string item = json.substr(pos, end - pos + 1);
    pos = end + 1;

    const bool ok = item.find("\"ok\":true") != std::string::npos;
    const bool critical = item.find("\"critical\":true") != std::string::npos;
    if (ok) continue;

    std::string text;
    if (const size_t tp = item.find("\"text\":\""); tp != std::string::npos) {
      size_t i = tp + 8;
      while (i < item.size() && item[i] != '"') {
        if (item[i] == '\\' && i + 1 < item.size()) ++i;
        text.push_back(item[i++]);
      }
    }
    if (text.find("1.7.0.4") != std::string::npos || text.find("not yet patched") != std::string::npos ||
        text.find("FOSE is not installed") != std::string::npos || text.find("beta 2 is needed") != std::string::npos)
      r.needsScriptSetup = true;
    else if (text.find("plugin") != std::string::npos || text.find("Native Pip-Boy") != std::string::npos ||
             text.find("Load order") != std::string::npos || text.find("steam_appid") != std::string::npos)
      r.needsDoctorFix = true;

    if (critical || problems.empty()) problems.push_back(text);
  }

  if (r.ready && !r.needsDoctorFix) {
    r.summary = L"READY  -  Fallout 3 1.7.0.3, FOSE 1.3b2, DLCs, plugin & UI verified.";
  } else if (r.ready && r.needsDoctorFix) {
    r.summary = L"READY (optional fix available: click Auto Setup / Fix to sync UI assets).";
  } else if (!problems.empty()) {
    r.summary = L"NOT READY  -  " + widenUtf8(problems.front());
  } else {
    r.summary = L"NOT READY  -  Select your Fallout 3 GOTY folder and click Auto Setup / Fix.";
  }
  return r;
}

fs::path fo3IniDir() { return fo3coop::files::coopDir().parent_path(); }

void loadGraphicsFromIni() {
  const fs::path prefs = fo3IniDir() / L"FalloutPrefs.ini";
  std::error_code ec;
  const int scrW = GetSystemMetrics(SM_CXSCREEN);
  const int scrH = GetSystemMetrics(SM_CYSCREEN);
  g.resW = scrW > 0 ? scrW : 1920;
  g.resH = scrH > 0 ? scrH : 1080;
  g.fullscreen = false;
  g.shadowRes = 1024;

  if (fs::exists(prefs, ec)) {
    g.fullscreen = GetPrivateProfileIntW(L"Display", L"bFull Screen", 0, prefs.c_str()) != 0;
    const int w = static_cast<int>(GetPrivateProfileIntW(L"Display", L"iSize W", static_cast<INT>(g.resW), prefs.c_str()));
    const int h = static_cast<int>(GetPrivateProfileIntW(L"Display", L"iSize H", static_cast<INT>(g.resH), prefs.c_str()));
    if (w >= 640 && h >= 480) {
      g.resW = w;
      g.resH = h;
    }
    const int sh = static_cast<int>(GetPrivateProfileIntW(L"Display", L"iShadowMapResolution", 1024, prefs.c_str()));
    if (sh <= 512) g.shadowRes = 512;
    else if (sh >= 2048) g.shadowRes = 2048;
    else g.shadowRes = 1024;
  }
}

void saveGraphicsToIni() {
  std::error_code ec;
  const fs::path prefs = fo3IniDir() / L"FalloutPrefs.ini";
  const fs::path mainIni = fo3IniDir() / L"FALLOUT.INI";
  if (fs::exists(prefs, ec)) {
    WritePrivateProfileStringW(L"Display", L"bFull Screen", g.fullscreen ? L"1" : L"0", prefs.c_str());
    WritePrivateProfileStringW(L"Display", L"iSize W", std::to_wstring(g.resW).c_str(), prefs.c_str());
    WritePrivateProfileStringW(L"Display", L"iSize H", std::to_wstring(g.resH).c_str(), prefs.c_str());
    WritePrivateProfileStringW(L"Display", L"iShadowMapResolution", std::to_wstring(g.shadowRes).c_str(), prefs.c_str());
    WritePrivateProfileStringW(L"Display", L"bShadowsOnGrass", g.shadowRes >= 1024 ? L"1" : L"0", prefs.c_str());
    if (g.visualsEnabled) {
      // Depth-buffer access in ReShade requires MSAA off; boost anisotropic filtering to compensate.
      WritePrivateProfileStringW(L"Display", L"iMultiSample", L"0", prefs.c_str());
      WritePrivateProfileStringW(L"Display", L"iMaxAnisotropy", L"15", prefs.c_str());
    }
  }
  if (fs::exists(mainIni, ec)) {
    WritePrivateProfileStringW(L"General", L"bAlwaysActive", L"1", mainIni.c_str());
  }
}

void refreshVisualsState() {
  const fs::path gameDir(getText(kEdGameDir));
  std::error_code ec;
  const fs::path marker = gameDir / L"reshade-shaders" / L"installed-by-fo3coop.txt";
  const fs::path d3d9 = gameDir / L"d3d9.dll";
  const fs::path d3d9Off = gameDir / L"d3d9.dll.fo3coop-disabled";
  const fs::path ini = gameDir / L"ReShade.ini";

  const bool hasActive = !gameDir.empty() && fs::exists(d3d9, ec);
  const bool hasDisabled = !gameDir.empty() && fs::exists(d3d9Off, ec);
  g.visualsInstalled = !gameDir.empty() && fs::exists(marker, ec) && fs::exists(ini, ec) && (hasActive || hasDisabled);
  g.visualsEnabled = false;
  if (g.visualsInstalled) {
    wchar_t val[32] = {};
    GetPrivateProfileStringW(L"GENERAL", L"NoEffects", L"0", val, 32, ini.c_str());
    g.visualsEnabled = hasActive && (std::wstring(val) == L"0");
    g.visualsStatus = g.visualsEnabled ? L"Remaster Shaders (SSGI + Reflections): ON" : L"Remaster Shaders (SSGI + Reflections): OFF";
    setText(kBtnVisOn, L"Remaster");
  } else {
    g.visualsStatus = L"Remaster Shaders (ReShade 6.8 SSGI + Reflections)";
    setText(kBtnVisOn, L"Install & On");
  }
  setText(kLblVisuals, g.visualsStatus);
  InvalidateRect(g.hwnd, nullptr, FALSE);
}

void updateModeVisibility() {
  const int showHost = g.hostMode ? SW_SHOW : SW_HIDE;
  const int showJoin = g.hostMode ? SW_HIDE : SW_SHOW;
  setText(kLblPortOrSrv, g.hostMode ? L"UDP Port" : L"Server Address (IP:Port)");
  ShowWindow(GetDlgItem(g.hwnd, kEdPort), showHost);
  ShowWindow(GetDlgItem(g.hwnd, kChkLocalOnly), showHost);
  ShowWindow(GetDlgItem(g.hwnd, kLblHostIp), showHost);
  ShowWindow(GetDlgItem(g.hwnd, kBtnCopyIp), showHost);
  ShowWindow(GetDlgItem(g.hwnd, kEdServer), showJoin);

  const std::wstring port = getText(kEdPort).empty() ? L"7850" : getText(kEdPort);
  setText(kLblHostIp, L"Friends join: " + g.hostIp + L":" + port);
  InvalidateRect(g.hwnd, nullptr, FALSE);
}

void updateButtonsEnabled() {
  const bool idle = !g.gameRunning && !g.busySetup;
  EnableWindow(GetDlgItem(g.hwnd, kBtnBrowse), idle);
  EnableWindow(GetDlgItem(g.hwnd, kBtnCheck), idle);
  EnableWindow(GetDlgItem(g.hwnd, kBtnSetup), idle);
  EnableWindow(GetDlgItem(g.hwnd, kBtnDispFull), idle);
  EnableWindow(GetDlgItem(g.hwnd, kBtnDispWin), idle);
  EnableWindow(GetDlgItem(g.hwnd, kCmbRes), idle);
  EnableWindow(GetDlgItem(g.hwnd, kBtnShadLow), idle);
  EnableWindow(GetDlgItem(g.hwnd, kBtnShadHigh), idle);
  EnableWindow(GetDlgItem(g.hwnd, kBtnShadUltra), idle);
  EnableWindow(GetDlgItem(g.hwnd, kBtnVisOff), idle);
  EnableWindow(GetDlgItem(g.hwnd, kBtnVisOn), idle);
  EnableWindow(GetDlgItem(g.hwnd, kBtnLaunch), idle);
  setText(kBtnLaunch, g.gameRunning ? L"FALLOUT 3 RUNNING..." : (g.busySetup ? L"WORKING..." : L"LAUNCH FALLOUT 3"));
  InvalidateRect(g.hwnd, nullptr, FALSE);
}

void startDoctorCheck() {
  const std::wstring dir = getText(kEdGameDir);
  g.statusText = L"Checking Fallout 3 installation...";
  g.statusColor = kColMuted;
  setText(kLblStatus, g.statusText);
  refreshVisualsState();

  std::thread([dir]() {
    const fs::path exe = selfDir() / L"fo3coop.exe";
    DoctorSummary res;
    std::error_code ec;
    if (!fs::exists(exe, ec)) {
      res.summary = L"fo3coop.exe not found next to FO3WithMe-Launcher.exe.";
    } else {
      const bool hasExe = !dir.empty() && fs::exists(fs::path(dir) / L"Fallout3.exe", ec);
      std::wstring args = hasExe ? L"doctor --fix --json" : L"doctor --json";
      if (!dir.empty()) args += L" --game-dir " + quoteArg(dir);
      std::string out;
      DWORD code = 0;
      if (runCapture(exe, args, out, code)) res = parseDoctorJson(out);
      else res.summary = L"Failed to execute fo3coop.exe doctor.";
    }
    {
      std::lock_guard<std::mutex> lock(g.resultMu);
      g.pendingDoctor = std::move(res);
    }
    PostMessageW(g.hwnd, WM_DOCTOR_DONE, 0, 0);
  }).detach();
}

void browseGameDir() {
  IFileOpenDialog* dlg = nullptr;
  if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))) || !dlg) return;
  DWORD opts = 0;
  dlg->GetOptions(&opts);
  dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
  dlg->SetTitle(L"Select your Fallout 3 GOTY folder (containing Fallout3.exe)");
  if (SUCCEEDED(dlg->Show(g.hwnd))) {
    IShellItem* item = nullptr;
    if (SUCCEEDED(dlg->GetResult(&item)) && item) {
      PWSTR pathStr = nullptr;
      if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &pathStr)) && pathStr) {
        setText(kEdGameDir, pathStr);
        CoTaskMemFree(pathStr);
        saveConfig();
        startDoctorCheck();
      }
      item->Release();
    }
  }
  dlg->Release();
}

void runAutoSetup() {
  if (g.busySetup || g.gameRunning) return;
  saveConfig();
  const std::wstring dir = getText(kEdGameDir);
  if (dir.empty()) {
    MessageBoxW(g.hwnd, L"Select your Fallout 3 GOTY folder first.", L"FO3WithMe", MB_OK | MB_ICONINFORMATION);
    return;
  }

  g.busySetup = true;
  updateButtonsEnabled();
  const bool needScript = g.doctorNeedsScript;

  std::thread([dir, needScript]() {
    bool scriptRan = false;
    const fs::path script = needScript && !underWine() ? findScript(L"setup-game.ps1") : fs::path();
    if (!script.empty()) {
      const std::wstring psCmd = L"$code = 0; try { & " + quotePs(script.wstring()) + L" -GameDir " + quotePs(dir) + L" -Build " +
                                 quotePs(selfDir().wstring()) +
                                 L"; $code = $LASTEXITCODE } catch { Write-Host $_ -ForegroundColor Red; $code = 1 }; "
                                 L"if ($code -ne 0) { Read-Host 'Setup did not finish. Press Enter to close' }; exit $code";
      std::wstring cmd = L"powershell.exe -NoProfile -ExecutionPolicy Bypass -Command " + quoteArg(psCmd);
      STARTUPINFOW si{};
      si.cb = sizeof si;
      PROCESS_INFORMATION pi{};
      if (CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, selfDir().c_str(), &si, &pi)) {
        WaitForSingleObject(pi.hProcess, INFINITE);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        scriptRan = true;
      }
    }
    if (!scriptRan) {
      // The script ends with this anyway; without it, still do everything that needs no download.
      const fs::path exe = selfDir() / L"fo3coop.exe";
      std::string out;
      DWORD code = 0;
      runCapture(exe, L"doctor --fix --game-dir " + quoteArg(dir), out, code);
    }
    PostMessageW(g.hwnd, WM_SETUP_DONE, needScript && !scriptRan ? kSetupInstallerSkipped : 0, 0);
  }).detach();
}

void setVisualsMode(bool enableRemaster) {
  if (g.busySetup || g.gameRunning) return;
  const fs::path gameDir(getText(kEdGameDir));
  if (gameDir.empty()) {
    MessageBoxW(g.hwnd, L"Select your Fallout 3 GOTY folder first.", L"FO3WithMe", MB_OK | MB_ICONINFORMATION);
    return;
  }

  const fs::path d3d9 = gameDir / L"d3d9.dll";
  const fs::path d3d9Off = gameDir / L"d3d9.dll.fo3coop-disabled";
  std::error_code ec;

  if (!enableRemaster) {
    if (g.visualsInstalled) {
      const fs::path ini = gameDir / L"ReShade.ini";
      WritePrivateProfileStringW(L"GENERAL", L"NoEffects", L"1", ini.c_str());
      if (fs::exists(d3d9, ec)) {
        if (fs::exists(d3d9Off, ec)) fs::remove(d3d9Off, ec);
        fs::rename(d3d9, d3d9Off, ec);
      }
    }
    refreshVisualsState();
    saveGraphicsToIni();
    return;
  }

  if (g.visualsInstalled) {
    if (!fs::exists(d3d9, ec) && fs::exists(d3d9Off, ec)) fs::rename(d3d9Off, d3d9, ec);
    const fs::path ini = gameDir / L"ReShade.ini";
    WritePrivateProfileStringW(L"GENERAL", L"NoEffects", L"0", ini.c_str());
    refreshVisualsState();
    saveGraphicsToIni();
    return;
  }

  const fs::path script = findScript(L"setup-visuals.ps1");
  if (script.empty()) {
    MessageBoxW(g.hwnd, L"setup-visuals.ps1 was not found in the FO3WithMe folder.", L"FO3WithMe", MB_OK | MB_ICONWARNING);
    return;
  }

  g.busySetup = true;
  updateButtonsEnabled();
  std::thread([script, dir = gameDir.wstring()]() {
    const std::wstring psCmd = L"$code = 0; try { & " + quotePs(script.wstring()) + L" -GameDir " + quotePs(dir) +
                               L" -ResetPreset; $code = $LASTEXITCODE } catch { Write-Host $_ -ForegroundColor Red; $code = 1 }; "
                               L"if ($code -ne 0) { Read-Host 'Visuals setup did not finish. Press Enter to close' }; exit $code";
    std::wstring cmd = L"powershell.exe -NoProfile -ExecutionPolicy Bypass -Command " + quoteArg(psCmd);
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, selfDir().c_str(), &si, &pi)) {
      WaitForSingleObject(pi.hProcess, INFINITE);
      CloseHandle(pi.hProcess);
      CloseHandle(pi.hThread);
    }
    PostMessageW(g.hwnd, WM_VISUALS_DONE, 0, 0);
  }).detach();
}

void launchGame() {
  if (g.gameRunning || g.busySetup) return;
  saveConfig();
  saveGraphicsToIni();

  const std::wstring dir = getText(kEdGameDir);
  if (dir.empty()) {
    MessageBoxW(g.hwnd, L"Select your Fallout 3 GOTY folder first.", L"FO3WithMe", MB_OK | MB_ICONWARNING);
    return;
  }
  if (!g.doctorReady && g.doctorNeedsScript) {
    MessageBoxW(g.hwnd, L"Fallout 3 needs 1.7.0.3 + FOSE 1.3b2 first.\nClick 'Auto Setup / Fix' to install them automatically.", L"FO3WithMe",
                MB_OK | MB_ICONWARNING);
    return;
  }

  std::wstring name = getText(kEdName);
  if (name.empty()) name = L"LoneWanderer";

  std::wstring args;
  if (g.hostMode) {
    std::wstring port = getText(kEdPort);
    if (port.empty()) port = std::to_wstring(fo3coop::kDefaultPort);
    args = L"host --port " + port + L" --name " + quoteArg(name) + L" --game-dir " + quoteArg(dir);
    if (g.localOnly) args += L" --local-only";
  } else {
    const std::wstring srv = getText(kEdServer);
    if (srv.empty()) {
      MessageBoxW(g.hwnd, L"Enter the host's server address (e.g. 192.168.1.25:7850).", L"FO3WithMe", MB_OK | MB_ICONWARNING);
      return;
    }
    args = L"join --server " + quoteArg(srv) + L" --name " + quoteArg(name) + L" --game-dir " + quoteArg(dir);
  }
  if (g.pillColor != 0) args += L" --color " + formatRgbHex(g.pillColor);

  const fs::path exe = selfDir() / L"fo3coop.exe";
  std::error_code ec;
  if (!fs::exists(exe, ec)) {
    MessageBoxW(g.hwnd, L"fo3coop.exe was not found next to FO3WithMe-Launcher.exe.", L"FO3WithMe", MB_OK | MB_ICONERROR);
    return;
  }

  g.gameRunning = true;
  updateButtonsEnabled();

  std::thread([exe, dir, args]() {
    // Ensure plugin, native menus & textures are synced right before launch.
    std::string fixOut;
    DWORD fixCode = 0;
    runCapture(exe, L"doctor --fix --game-dir " + quoteArg(dir), fixOut, fixCode);

    STARTUPINFOW si{};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    std::wstring cmd = quoteArg(exe.wstring()) + L" " + args;
    DWORD code = 99;
    if (CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, selfDir().c_str(), &si, &pi)) {
      WaitForSingleObject(pi.hProcess, INFINITE);
      GetExitCodeProcess(pi.hProcess, &code);
      CloseHandle(pi.hProcess);
      CloseHandle(pi.hThread);
    }
    g.lastGameCode = code;
    PostMessageW(g.hwnd, WM_GAME_DONE, 0, 0);
  }).detach();
}

void copyHostAddress() {
  const std::wstring port = getText(kEdPort).empty() ? L"7850" : getText(kEdPort);
  const std::wstring txt = g.hostIp + L":" + port;
  if (!OpenClipboard(g.hwnd)) return;
  EmptyClipboard();
  const size_t bytes = (txt.size() + 1) * sizeof(wchar_t);
  HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bytes);
  if (hMem) {
    void* ptr = GlobalLock(hMem);
    if (ptr) {
      memcpy(ptr, txt.c_str(), bytes);
      GlobalUnlock(hMem);
      SetClipboardData(CF_UNICODETEXT, hMem);
    }
  }
  CloseClipboard();
  setText(kBtnCopyIp, L"Copied!");
  SetTimer(g.hwnd, 1, 1400, nullptr);
}

void pickCustomPillColor() {
  CHOOSECOLORW cc{};
  cc.lStructSize = sizeof cc;
  cc.hwndOwner = g.hwnd;
  cc.lpCustColors = g.customColors;
  const uint32_t cur = g.pillColor != 0 ? g.pillColor : 0x41DCFFu;
  cc.rgbResult = RGB((cur >> 16) & 0xFFu, (cur >> 8) & 0xFFu, cur & 0xFFu);
  cc.Flags = CC_FULLOPEN | CC_RGBINIT;
  if (ChooseColorW(&cc)) {
    const uint32_t r = GetRValue(cc.rgbResult);
    const uint32_t gr = GetGValue(cc.rgbResult);
    const uint32_t b = GetBValue(cc.rgbResult);
    uint32_t rgb = (r << 16) | (gr << 8) | b;
    if (rgb == 0) rgb = 0x010101u;  // keep distinct from Auto (0)
    g.pillColor = rgb;
    saveConfig();
    InvalidateRect(g.hwnd, nullptr, FALSE);
  }
}

bool isPresetColor(uint32_t rgb) {
  for (const auto& p : kPillPresets)
    if (p.rgb == rgb) return true;
  return false;
}

void drawOwnerButton(const DRAWITEMSTRUCT* dis) {
  HDC hdc = dis->hDC;
  RECT rc = dis->rcItem;
  const int id = static_cast<int>(dis->CtlID);
  const bool disabled = (dis->itemState & ODS_DISABLED) != 0;
  const bool pressed = (dis->itemState & ODS_SELECTED) != 0;
  const bool primary = (id == kBtnLaunch);
  const bool isColorSwatch = (id >= kBtnColCyan && id <= kBtnColBlue);
  const bool isColorCustom = (id == kBtnColCustom);
  const bool colorActive = (id == kBtnColAuto && g.pillColor == 0) ||
                           (isColorCustom && g.pillColor != 0 && !isPresetColor(g.pillColor)) ||
                           (isColorSwatch && g.pillColor == kPillPresets[id - kBtnColAuto].rgb);
  const bool modeActive = colorActive || (id == kBtnModeHost && g.hostMode) || (id == kBtnModeJoin && !g.hostMode) ||
                          (id == kBtnDispFull && g.fullscreen) || (id == kBtnDispWin && !g.fullscreen) ||
                          (id == kBtnShadLow && g.shadowRes == 512) || (id == kBtnShadHigh && g.shadowRes == 1024) ||
                          (id == kBtnShadUltra && g.shadowRes == 2048) || (id == kBtnVisOff && !g.visualsEnabled) ||
                          (id == kBtnVisOn && g.visualsEnabled);
  const bool hovered = (g.hoverCtrl == id) && !disabled;

  COLORREF fill = kColBtnBg;
  COLORREF border = kColBorder;
  COLORREF textCol = kColText;

  if (primary) {
    fill = disabled ? RGB(22, 52, 34) : (pressed ? kColAccentDim : (hovered ? kColAccentHover : kColAccent));
    border = disabled ? kColBorder : kColAccent;
    textCol = disabled ? kColMuted : kColBtnDarkText;
  } else if (modeActive) {
    fill = RGB(22, 68, 42);
    border = kColAccent;
    textCol = kColAccent;
  } else if (disabled) {
    fill = kColPanel;
    border = RGB(22, 46, 32);
    textCol = RGB(84, 118, 98);
  } else if (pressed) {
    fill = RGB(28, 66, 44);
    border = kColAccent;
  } else if (hovered) {
    fill = kColBtnHover;
    border = kColAccentDim;
  }

  HBRUSH br = CreateSolidBrush(fill);
  HPEN pen = CreatePen(PS_SOLID, (primary || modeActive) ? 2 : 1, border);
  HGDIOBJ oldBr = SelectObject(hdc, br);
  HGDIOBJ oldPen = SelectObject(hdc, pen);
  RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, 6, 6);
  SelectObject(hdc, oldBr);
  SelectObject(hdc, oldPen);
  DeleteObject(br);
  DeleteObject(pen);

  if (isColorSwatch) {
    const uint32_t rgb = kPillPresets[id - kBtnColAuto].rgb;
    const COLORREF sw = RGB((rgb >> 16) & 0xFFu, (rgb >> 8) & 0xFFu, rgb & 0xFFu);
    HBRUSH sbr = CreateSolidBrush(sw);
    HPEN spen = CreatePen(PS_SOLID, 1, RGB(255, 255, 255));
    HGDIOBJ ob = SelectObject(hdc, sbr);
    HGDIOBJ op = SelectObject(hdc, modeActive ? spen : GetStockObject(NULL_PEN));
    RoundRect(hdc, rc.left + 7, rc.top + 6, rc.right - 7, rc.bottom - 6, 5, 5);
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(sbr);
    DeleteObject(spen);
    return;
  }

  if (isColorCustom) {
    const uint32_t preview = g.pillColor != 0 ? g.pillColor : 0x41DCFFu;
    const COLORREF sw = RGB((preview >> 16) & 0xFFu, (preview >> 8) & 0xFFu, preview & 0xFFu);
    HBRUSH sbr = CreateSolidBrush(sw);
    HGDIOBJ ob = SelectObject(hdc, sbr);
    HGDIOBJ op = SelectObject(hdc, GetStockObject(NULL_PEN));
    RoundRect(hdc, rc.left + 8, rc.top + 6, rc.left + 24, rc.bottom - 6, 4, 4);
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(sbr);

    RECT tr{rc.left + 26, rc.top, rc.right - 4, rc.bottom};
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, textCol);
    HGDIOBJ oldFont = SelectObject(hdc, g.fBody);
    DrawTextW(hdc, L"Custom...", -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(hdc, oldFont);
    return;
  }

  wchar_t label[128] = {};
  GetWindowTextW(dis->hwndItem, label, 128);
  SetBkMode(hdc, TRANSPARENT);
  SetTextColor(hdc, textCol);
  HGDIOBJ oldFont = SelectObject(hdc, primary ? g.fBtnBig : g.fBody);
  DrawTextW(hdc, label, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
  SelectObject(hdc, oldFont);
}

void drawCard(HDC hdc, int x, int y, int w, int h, const wchar_t* title) {
  HBRUSH br = CreateSolidBrush(kColPanel);
  HPEN pen = CreatePen(PS_SOLID, 1, kColBorder);
  HGDIOBJ oldBr = SelectObject(hdc, br);
  HGDIOBJ oldPen = SelectObject(hdc, pen);
  RoundRect(hdc, x, y, x + w, y + h, 8, 8);
  SelectObject(hdc, oldBr);
  SelectObject(hdc, oldPen);
  DeleteObject(br);
  DeleteObject(pen);

  SetBkMode(hdc, TRANSPARENT);
  SetTextColor(hdc, kColAccent);
  HGDIOBJ oldFont = SelectObject(hdc, g.fSection);
  RECT tr{x + 14, y + 10, x + w - 14, y + 28};
  DrawTextW(hdc, title, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
  SelectObject(hdc, oldFont);
}

void createControls(HWND hwnd) {
  auto makeLbl = [&](int id, const wchar_t* txt, int x, int y, int w, int h, HFONT font) {
    HWND c = CreateWindowExW(0, L"STATIC", txt, WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX, x, y, w, h, hwnd,
                             reinterpret_cast<HMENU>(static_cast<intptr_t>(id)), g.hInst, nullptr);
    SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    return c;
  };
  auto makeEdit = [&](int id, const std::wstring& txt, int x, int y, int w, int h, HFONT font, DWORD extra = 0) {
    HWND c = CreateWindowExW(0, L"EDIT", txt.c_str(), WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | WS_BORDER | extra, x, y, w, h,
                             hwnd, reinterpret_cast<HMENU>(static_cast<intptr_t>(id)), g.hInst, nullptr);
    SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    return c;
  };
  auto makeBtn = [&](int id, const wchar_t* txt, int x, int y, int w, int h) {
    HWND c = CreateWindowExW(0, L"BUTTON", txt, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, x, y, w, h, hwnd,
                             reinterpret_cast<HMENU>(static_cast<intptr_t>(id)), g.hInst, nullptr);
    SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(g.fBody), TRUE);
    return c;
  };

  // Defaults from config or auto-detect
  std::wstring defDir;
  if (auto d = fo3coop::files::findGameDir()) defDir = d->wstring();
  const std::wstring savedDir = readConfig(L"GameDir", defDir);
  wchar_t userBuf[64] = {};
  DWORD userLen = 64;
  GetUserNameW(userBuf, &userLen);
  const std::wstring savedName = readConfig(L"PlayerName", userBuf[0] ? std::wstring(userBuf) : L"LoneWanderer");
  g.hostMode = (readConfig(L"Mode", L"host") != L"join");
  g.localOnly = (readConfig(L"LocalOnly", L"0") == L"1");
  g.pillColor = parseRgbHex(readConfig(L"PillColor", L"auto"));
  const std::wstring savedPort = readConfig(L"Port", std::to_wstring(fo3coop::kDefaultPort));
  const std::wstring savedServer = readConfig(L"Server", L"127.0.0.1:7850");

  // Card 1: Fallout 3 Installation (y = 84..206)
  makeLbl(0, L"Game Folder", 36, 118, 120, 18, g.fBody);
  makeEdit(kEdGameDir, savedDir, 36, 138, 434, 28, g.fMono);
  makeBtn(kBtnBrowse, L"Browse...", 478, 138, 86, 28);
  makeLbl(kLblStatus, g.statusText.c_str(), 36, 174, 344, 22, g.fBody);
  makeBtn(kBtnCheck, L"Check", 388, 172, 66, 26);
  makeBtn(kBtnSetup, L"Auto Setup / Fix", 460, 172, 104, 26);

  // Card 2: Co-op Session (y = 220..388)
  makeLbl(0, L"Player Name", 36, 254, 150, 18, g.fBody);
  makeEdit(kEdName, savedName, 36, 274, 238, 28, g.fBody);
  makeLbl(0, L"Session Mode", 292, 254, 150, 18, g.fBody);
  makeBtn(kBtnModeHost, L"Host Session", 292, 274, 132, 28);
  makeBtn(kBtnModeJoin, L"Join Session", 432, 274, 132, 28);

  makeLbl(kLblPortOrSrv, L"UDP Port", 36, 314, 240, 18, g.fBody);
  makeEdit(kEdPort, savedPort, 36, 334, 96, 28, g.fMono, ES_NUMBER);
  HWND chk = CreateWindowExW(0, L"BUTTON", L"Local only (127.0.0.1)", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, 146, 338, 156,
                             22, hwnd, reinterpret_cast<HMENU>(static_cast<intptr_t>(kChkLocalOnly)), g.hInst, nullptr);
  SendMessageW(chk, WM_SETFONT, reinterpret_cast<WPARAM>(g.fBody), TRUE);
  SendMessageW(chk, BM_SETCHECK, g.localOnly ? BST_CHECKED : BST_UNCHECKED, 0);

  makeLbl(kLblHostIp, L"", 308, 338, 194, 22, g.fMono);
  makeBtn(kBtnCopyIp, L"Copy", 506, 334, 58, 28);

  makeEdit(kEdServer, savedServer, 36, 334, 528, 28, g.fMono);

  makeLbl(0, L"Player Marker Color (Compass & Nametag)", 36, 372, 320, 18, g.fBody);
  makeBtn(kBtnColAuto, L"Auto", 36, 392, 64, 28);
  int cx = 108;
  for (int i = 1; i < static_cast<int>(std::size(kPillPresets)); ++i) {
    makeBtn(kPillPresets[i].id, L"", cx, 392, 48, 28);
    cx += 54;
  }
  makeBtn(kBtnColCustom, L"Custom...", 436, 392, 128, 28);

  // Card 3: Display & Graphics (y = 448..604)
  loadGraphicsFromIni();
  makeLbl(0, L"Window Mode", 36, 480, 160, 18, g.fBody);
  makeBtn(kBtnDispFull, L"Fullscreen", 36, 500, 118, 28);
  makeBtn(kBtnDispWin, L"Windowed", 160, 500, 118, 28);

  makeLbl(0, L"Resolution", 296, 480, 160, 18, g.fBody);
  HWND cmb = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 296, 500, 268, 220,
                             hwnd, reinterpret_cast<HMENU>(static_cast<intptr_t>(kCmbRes)), g.hInst, nullptr);
  SendMessageW(cmb, WM_SETFONT, reinterpret_cast<WPARAM>(g.fMono), TRUE);
  const int natW = GetSystemMetrics(SM_CXSCREEN);
  const int natH = GetSystemMetrics(SM_CYSCREEN);
  const std::pair<int, int> presets[] = {{natW, natH}, {3840, 2160}, {2560, 1440}, {1920, 1080}, {1600, 900}, {1280, 720}};
  g.resChoices.clear();
  auto addRes = [&](int rw, int rh) {
    if (rw < 640 || rh < 480) return;
    for (const auto& e : g.resChoices)
      if (e.first == rw && e.second == rh) return;
    g.resChoices.emplace_back(rw, rh);
    std::wstring label = std::to_wstring(rw) + L" x " + std::to_wstring(rh);
    if (rw == natW && rh == natH) label += L" (Native)";
    SendMessageW(cmb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
  };
  addRes(g.resW, g.resH);
  for (const auto& [rw, rh] : presets) addRes(rw, rh);
  SendMessageW(cmb, CB_SETCURSEL, 0, 0);

  makeLbl(0, L"Shadows", 36, 540, 160, 18, g.fBody);
  makeBtn(kBtnShadLow, L"Low", 36, 560, 76, 28);
  makeBtn(kBtnShadHigh, L"High", 118, 560, 76, 28);
  makeBtn(kBtnShadUltra, L"Ultra 2K", 200, 560, 78, 28);

  makeLbl(kLblVisuals, g.visualsStatus.c_str(), 296, 540, 272, 18, g.fBody);
  makeBtn(kBtnVisOff, L"Original", 296, 560, 130, 28);
  makeBtn(kBtnVisOn, L"Install & On", 434, 560, 130, 28);

  // Bottom bar (y = 620..664)
  makeBtn(kBtnLogs, L"Logs", 22, 624, 68, 34);
  makeBtn(kBtnDiscord, L"Discord", 96, 624, 80, 34);
  makeBtn(kBtnGithub, L"GitHub", 182, 624, 76, 34);
  makeBtn(kBtnLaunch, L"LAUNCH FALLOUT 3", 318, 620, 260, 42);
}

LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_CREATE: {
      g.hwnd = hwnd;
      const BOOL dark = TRUE;
      DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof dark);

      g.brBg = CreateSolidBrush(kColBg);
      g.brPanel = CreateSolidBrush(kColPanel);
      g.brInput = CreateSolidBrush(kColInput);
      g.fTitle = CreateFontW(24, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
      g.fSection = CreateFontW(13, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Consolas");
      g.fBody = CreateFontW(15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                            CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
      g.fMono = CreateFontW(14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                            CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Consolas");
      g.fBtnBig = CreateFontW(16, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                              CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");

      g.hostIp = detectHostIp();
      createControls(hwnd);
      updateModeVisibility();
      startDoctorCheck();
      return 0;
    }

    case WM_PAINT: {
      PAINTSTRUCT ps{};
      HDC hdc = BeginPaint(hwnd, &ps);
      RECT cr{};
      GetClientRect(hwnd, &cr);
      FillRect(hdc, &cr, g.brBg);

      // Header with embedded rocket icon + title + phosphor rule
      if (g.hIconBig) DrawIconEx(hdc, 22, 16, g.hIconBig, 48, 48, 0, nullptr, DI_NORMAL);
      SetBkMode(hdc, TRANSPARENT);
      SetTextColor(hdc, kColAccent);
      HGDIOBJ oldF = SelectObject(hdc, g.fTitle);
      RECT rTitle{82, 16, 460, 44};
      DrawTextW(hdc, L"FO3WithMe", -1, &rTitle, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

      SetTextColor(hdc, kColMuted);
      SelectObject(hdc, g.fMono);
      const std::wstring sub = L"v" + widenUtf8(fo3coop::kModVersion) + L"  ·  FALLOUT 3 GOTY COOPERATIVE LAUNCHER";
      RECT rSub{82, 44, 578, 62};
      DrawTextW(hdc, sub.c_str(), -1, &rSub, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
      SelectObject(hdc, oldF);

      HPEN rulePen = CreatePen(PS_SOLID, 1, kColAccentDim);
      HGDIOBJ oldP = SelectObject(hdc, rulePen);
      MoveToEx(hdc, 22, 72, nullptr);
      LineTo(hdc, cr.right - 22, 72);
      SelectObject(hdc, oldP);
      DeleteObject(rulePen);

      // Section cards
      drawCard(hdc, 22, 84, 556, 124, L"01 // FALLOUT 3 INSTALLATION");
      drawCard(hdc, 22, 220, 556, 216, L"02 // CO-OP SESSION");
      drawCard(hdc, 22, 448, 556, 156, L"03 // DISPLAY & GRAPHICS (LOCAL ONLY)");

      EndPaint(hwnd, &ps);
      return 0;
    }

    case WM_CTLCOLORSTATIC: {
      HDC hdc = reinterpret_cast<HDC>(wp);
      HWND ctrl = reinterpret_cast<HWND>(lp);
      const int id = GetDlgCtrlID(ctrl);
      SetBkMode(hdc, OPAQUE);
      SetBkColor(hdc, kColPanel);
      if (id == kLblStatus) SetTextColor(hdc, g.statusColor);
      else if (id == kLblHostIp) SetTextColor(hdc, kColAccent);
      else if (id == kLblVisuals) SetTextColor(hdc, g.visualsEnabled ? kColAccent : kColMuted);
      else SetTextColor(hdc, kColMuted);
      return reinterpret_cast<INT_PTR>(g.brPanel);
    }

    case WM_CTLCOLORLISTBOX:
    case WM_CTLCOLOREDIT: {
      HDC hdc = reinterpret_cast<HDC>(wp);
      SetBkColor(hdc, kColInput);
      SetTextColor(hdc, kColText);
      return reinterpret_cast<INT_PTR>(g.brInput);
    }

    case WM_CTLCOLORBTN: {
      HDC hdc = reinterpret_cast<HDC>(wp);
      SetBkColor(hdc, kColPanel);
      SetTextColor(hdc, kColText);
      return reinterpret_cast<INT_PTR>(g.brPanel);
    }

    case WM_DRAWITEM: {
      drawOwnerButton(reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
      return TRUE;
    }

    case WM_SETCURSOR: {
      HWND target = reinterpret_cast<HWND>(wp);
      const int id = GetDlgCtrlID(target);
      const bool isBtn = (id == kBtnBrowse || id == kBtnCheck || id == kBtnSetup || id == kBtnModeHost || id == kBtnModeJoin ||
                          id == kBtnCopyIp || id == kBtnDispFull || id == kBtnDispWin || id == kBtnShadLow || id == kBtnShadHigh ||
                          id == kBtnShadUltra || id == kBtnVisOff || id == kBtnVisOn || id == kBtnLaunch || id == kBtnLogs ||
                          id == kBtnDiscord || id == kBtnGithub || (id >= kBtnColAuto && id <= kBtnColCustom));
      const int nextHover = isBtn ? id : 0;
      if (nextHover != g.hoverCtrl) {
        const int prev = g.hoverCtrl;
        g.hoverCtrl = nextHover;
        if (prev) InvalidateRect(GetDlgItem(hwnd, prev), nullptr, FALSE);
        if (nextHover) InvalidateRect(GetDlgItem(hwnd, nextHover), nullptr, FALSE);
      }
      if (isBtn && IsWindowEnabled(target)) {
        SetCursor(LoadCursorW(nullptr, IDC_HAND));
        return TRUE;
      }
      break;
    }

    case WM_TIMER:
      if (wp == 1) {
        KillTimer(hwnd, 1);
        setText(kBtnCopyIp, L"Copy");
      }
      return 0;

    case WM_COMMAND: {
      const int id = LOWORD(wp);
      const int code = HIWORD(wp);
      if (id == kEdPort && code == EN_CHANGE) {
        updateModeVisibility();
        return 0;
      }
      if (id == kCmbRes && code == CBN_SELCHANGE) {
        const LRESULT sel = SendMessageW(GetDlgItem(hwnd, kCmbRes), CB_GETCURSEL, 0, 0);
        if (sel >= 0 && static_cast<size_t>(sel) < g.resChoices.size()) {
          g.resW = g.resChoices[static_cast<size_t>(sel)].first;
          g.resH = g.resChoices[static_cast<size_t>(sel)].second;
          saveGraphicsToIni();
        }
        return 0;
      }
      if (code != BN_CLICKED) break;
      switch (id) {
        case kBtnBrowse: browseGameDir(); return 0;
        case kBtnCheck:
          saveConfig();
          startDoctorCheck();
          return 0;
        case kBtnSetup: runAutoSetup(); return 0;
        case kBtnModeHost:
          g.hostMode = true;
          updateModeVisibility();
          saveConfig();
          return 0;
        case kBtnModeJoin:
          g.hostMode = false;
          updateModeVisibility();
          saveConfig();
          return 0;
        case kChkLocalOnly:
          g.localOnly = (SendMessageW(GetDlgItem(hwnd, kChkLocalOnly), BM_GETCHECK, 0, 0) == BST_CHECKED);
          saveConfig();
          return 0;
        case kBtnCopyIp: copyHostAddress(); return 0;
        case kBtnColAuto:
        case kBtnColCyan:
        case kBtnColGreen:
        case kBtnColAmber:
        case kBtnColRed:
        case kBtnColPurple:
        case kBtnColBlue:
          g.pillColor = kPillPresets[id - kBtnColAuto].rgb;
          saveConfig();
          InvalidateRect(hwnd, nullptr, FALSE);
          return 0;
        case kBtnColCustom:
          pickCustomPillColor();
          return 0;
        case kBtnDispFull:
          g.fullscreen = true;
          saveGraphicsToIni();
          InvalidateRect(hwnd, nullptr, FALSE);
          return 0;
        case kBtnDispWin:
          g.fullscreen = false;
          saveGraphicsToIni();
          InvalidateRect(hwnd, nullptr, FALSE);
          return 0;
        case kBtnShadLow:
          g.shadowRes = 512;
          saveGraphicsToIni();
          InvalidateRect(hwnd, nullptr, FALSE);
          return 0;
        case kBtnShadHigh:
          g.shadowRes = 1024;
          saveGraphicsToIni();
          InvalidateRect(hwnd, nullptr, FALSE);
          return 0;
        case kBtnShadUltra:
          g.shadowRes = 2048;
          saveGraphicsToIni();
          InvalidateRect(hwnd, nullptr, FALSE);
          return 0;
        case kBtnVisOff: setVisualsMode(false); return 0;
        case kBtnVisOn: setVisualsMode(true); return 0;
        case kBtnLaunch: launchGame(); return 0;
        case kBtnLogs: {
          const fs::path logs = fo3coop::files::coopDir() / L"logs";
          std::error_code ec;
          fs::create_directories(logs, ec);
          ShellExecuteW(hwnd, L"open", logs.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
          return 0;
        }
        case kBtnDiscord:
          ShellExecuteW(hwnd, L"open", L"https://discord.gg/5G4QwWjXgS", nullptr, nullptr, SW_SHOWNORMAL);
          return 0;
        case kBtnGithub:
          ShellExecuteW(hwnd, L"open", L"https://github.com/Marcm2003/FO3WithMe", nullptr, nullptr, SW_SHOWNORMAL);
          return 0;
        default: break;
      }
      break;
    }

    case WM_DOCTOR_DONE: {
      DoctorSummary res;
      {
        std::lock_guard<std::mutex> lock(g.resultMu);
        res = std::move(g.pendingDoctor);
      }
      g.doctorReady = res.ready;
      g.doctorNeedsScript = res.needsScriptSetup;
      g.doctorNeedsFix = res.needsDoctorFix;
      g.statusText = res.summary;
      g.statusColor = res.ready ? kColAccent : (res.needsScriptSetup || res.needsDoctorFix ? kColWarn : kColErr);
      setText(kLblStatus, g.statusText);
      refreshVisualsState();
      InvalidateRect(hwnd, nullptr, FALSE);
      return 0;
    }

    case WM_SETUP_DONE:
    case WM_VISUALS_DONE:
      g.busySetup = false;
      updateButtonsEnabled();
      refreshVisualsState();
      saveGraphicsToIni();
      startDoctorCheck();
      if (msg == WM_SETUP_DONE && wp == kSetupInstallerSkipped)
        MessageBoxW(hwnd,
                    underWine()
                        ? L"Auto Setup could not patch Fallout3.exe or install FOSE here: that part needs Windows PowerShell, "
                          L"which Wine does not have.\n\n"
                          L"Linux / Steam Deck: run ./setup-linux.sh from the FO3WithMe folder.\n\n"
                          L"Other Wine setups: put the Fallout Anniversary Patcher (nexusmods.com/fallout3/mods/24913) in your "
                          L"Fallout 3 folder and run it, install FOSE 1.3 beta 2 from fose.silverlock.org, then click "
                          L"Auto Setup / Fix again.\n\nThe plugin, menus and load order are set up already."
                        : L"Auto Setup could not start its installer (setup-game.ps1 through Windows PowerShell).\n\n"
                          L"Reinstall FO3WithMe, or run the Fallout Anniversary Patcher (nexusmods.com/fallout3/mods/24913) "
                          L"and install FOSE 1.3 beta 2 from fose.silverlock.org by hand.\n\n"
                          L"The plugin, menus and load order are set up already.",
                    L"FO3WithMe", MB_OK | MB_ICONINFORMATION);
      return 0;

    case WM_GAME_DONE:
      g.gameRunning = false;
      updateButtonsEnabled();
      if (g.lastGameCode != 0 && g.lastGameCode != 3) {
        startDoctorCheck();
      }
      return 0;

    case WM_CLOSE:
      saveConfig();
      DestroyWindow(hwnd);
      return 0;

    case WM_DESTROY:
      if (g.brBg) DeleteObject(g.brBg);
      if (g.brPanel) DeleteObject(g.brPanel);
      if (g.brInput) DeleteObject(g.brInput);
      if (g.fTitle) DeleteObject(g.fTitle);
      if (g.fSection) DeleteObject(g.fSection);
      if (g.fBody) DeleteObject(g.fBody);
      if (g.fMono) DeleteObject(g.fMono);
      if (g.fBtnBig) DeleteObject(g.fBtnBig);
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int nCmdShow) {
  SetProcessDPIAware();
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
  INITCOMMONCONTROLSEX icc{sizeof icc, ICC_STANDARD_CLASSES};
  InitCommonControlsEx(&icc);

  g.hInst = hInst;
  g.hIconBig = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(kIconId), IMAGE_ICON, 48, 48, LR_DEFAULTCOLOR));
  g.hIconSmall = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(kIconId), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR));

  WNDCLASSEXW wc{};
  wc.cbSize = sizeof wc;
  wc.style = CS_HREDRAW | CS_VREDRAW;
  wc.lpfnWndProc = wndProc;
  wc.hInstance = hInst;
  wc.hIcon = g.hIconBig;
  wc.hIconSm = g.hIconSmall;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.lpszClassName = L"FO3WithMeLauncherWnd";
  if (!RegisterClassExW(&wc)) return 1;

  const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
  RECT rc{0, 0, 600, 680};
  AdjustWindowRectEx(&rc, style, FALSE, 0);
  const int w = rc.right - rc.left;
  const int h = rc.bottom - rc.top;
  const int sx = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
  const int sy = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;

  HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"FO3WithMe — Fallout 3 Co-op Launcher", style, sx, sy, w, h, nullptr, nullptr, hInst,
                              nullptr);
  if (!hwnd) return 1;

  ShowWindow(hwnd, nCmdShow);
  UpdateWindow(hwnd);

  MSG msg{};
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    if (!IsDialogMessageW(hwnd, &msg)) {
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
  }

  CoUninitialize();
  return static_cast<int>(msg.wParam);
}
