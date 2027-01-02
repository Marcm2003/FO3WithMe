// fo3coop.exe — standalone launcher for Fallout 3 Co-op.
//
//   fo3coop doctor [--fix] [--json] [--game-dir D]   check (and repair) an install
//   fo3coop host [--port 7850] [--name N] [--id I] [--local-only]
//   fo3coop join --server host[:port] [--name N] [--id I]
//   fo3coop                                         env mode: FO3COOP_NET=host|client + FO3COOP_NET_PORT
//
// Hosting starts fo3coop-server.exe in a job object (it dies with the launcher) and the game
// with the session in its environment; when the game exits, the server goes too.

#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "fo3coop/game_files.h"
#include "fo3coop/net_client.h"
#include "fo3coop/protocol.h"
#include "fo3coop/version.h"

namespace fs = std::filesystem;
using namespace fo3coop;

namespace {

constexpr const char* kPluginFile = "fo3coop_fose.dll";

fs::path selfDir() {
  wchar_t buf[MAX_PATH];
  GetModuleFileNameW(nullptr, buf, MAX_PATH);
  return fs::path(buf).parent_path();
}

// ——— doctor ———

struct Check {
  bool ok = false;
  bool critical = true;  // a session cannot start without it
  std::string text;
  std::string fix;  // what to do, when not ok
};

struct Report {
  std::optional<fs::path> gameDir;
  std::vector<Check> checks;
  bool ready() const {
    if (!gameDir) return false;
    for (const auto& c : checks)
      if (!c.ok && c.critical) return false;
    return true;
  }
};

std::string fileVersion(const fs::path& file) {
  DWORD handle = 0;
  const DWORD size = GetFileVersionInfoSizeW(file.c_str(), &handle);
  if (!size) return {};
  std::vector<uint8_t> data(size);
  if (!GetFileVersionInfoW(file.c_str(), 0, size, data.data())) return {};
  VS_FIXEDFILEINFO* info = nullptr;
  UINT len = 0;
  if (!VerQueryValueW(data.data(), L"\\", reinterpret_cast<void**>(&info), &len) || !info) return {};
  char buf[64];
  std::snprintf(buf, sizeof buf, "%u.%u.%u.%u", HIWORD(info->dwFileVersionMS), LOWORD(info->dwFileVersionMS), HIWORD(info->dwFileVersionLS),
                LOWORD(info->dwFileVersionLS));
  return buf;
}

bool sameFile(const fs::path& a, const fs::path& b) {
  uint32_t ca = 0, sa = 0, cb = 0, sb = 0;
  return files::crc32File(a, ca, sa) && files::crc32File(b, cb, sb) && ca == cb && sa == sb;
}

std::vector<std::string> pluginsTxt() {
  std::vector<std::string> out;
  std::ifstream f(files::localFallout3Dir() / "plugins.txt");
  std::string line;
  while (std::getline(f, line)) {
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
    if (!line.empty() && line[0] != '#') out.push_back(line);
  }
  return out;
}

bool iequals(const std::string& a, const std::string& b) { return _stricmp(a.c_str(), b.c_str()) == 0; }

// The vanilla masters' timestamps in release order (Fallout 3, then each DLC's release date).
// Fallout 3 sorts plugins of the same kind by modification time; Steam installs them all with
// the same one, which leaves the order — and therefore every DLC FormID — up to chance.
fs::file_time_type canonicalTime(size_t index) {
  static const int kDays[] = {0, 91, 147, 189, 238, 279};  // 2008-10-28 + n days
  SYSTEMTIME st{};
  st.wYear = 2008;
  st.wMonth = 10;
  st.wDay = 28;
  st.wHour = 12;
  FILETIME ft;
  SystemTimeToFileTime(&st, &ft);
  ULARGE_INTEGER t{{ft.dwLowDateTime, ft.dwHighDateTime}};
  t.QuadPart += static_cast<ULONGLONG>(kDays[index]) * 24ull * 3600ull * 10'000'000ull;
  // file_time_type on MSVC counts 100 ns ticks since 1601, like FILETIME.
  return fs::file_time_type(fs::file_time_type::duration(static_cast<long long>(t.QuadPart)));
}

Report doctor(bool fix, std::optional<fs::path> gameDirOverride) {
  Report r;
  r.gameDir = gameDirOverride ? gameDirOverride : files::findGameDir();
  if (!r.gameDir) {
    r.checks.push_back({false, true, "Fallout 3 GOTY not found", "Install it from Steam and start it once, or pass --game-dir."});
    return r;
  }
  const fs::path game = *r.gameDir;
  const fs::path data = game / "Data";
  std::error_code ec;

  // Executable.
  const std::string sha = files::sha1File(game / "Fallout3.exe");
  if (sha == kExeSha1Patched)
    r.checks.push_back({true, true, "Fallout3.exe is 1.7.0.3 (Anniversary Patcher)", ""});
  else if (sha == kExeSha1Steam1704)
    r.checks.push_back({false, true, "Fallout3.exe is Steam's 1.7.0.4, which FOSE does not support",
                        "Run scripts\\setup-game.ps1 (applies the Anniversary Patcher's downgrade), or the patcher from nexusmods.com/fallout3/mods/24913."});
  else if (sha == kExeSha1Gog1703)
    // Already 1.7.0.3, but only the patched exe loads FOSE by itself, and the patcher's GOG delta turns it into
    // the very same file Steam players have, so GOG and Steam players can share a session.
    r.checks.push_back({false, true, "Fallout3.exe is GOG's 1.7.0.3, not yet patched by the Anniversary Patcher",
                        "Run scripts\\setup-game.ps1 (applies the Anniversary Patcher's GOG patch), or the patcher from nexusmods.com/fallout3/mods/24913."});
  else
    r.checks.push_back({false, true, "Fallout3.exe is not a known version (SHA-1 " + sha + ")",
                        "Verify the game files in Steam or GOG Galaxy, then run scripts\\setup-game.ps1."});

  // FOSE.
  const fs::path fose = game / "fose_1_7.dll";
  if (fs::exists(fose, ec)) {
    const std::string v = fileVersion(fose);
    const bool beta2 = v == "0.1.3.2";
    r.checks.push_back({beta2, true, "FOSE " + (v.empty() ? std::string("(unknown version)") : v) + (beta2 ? " (1.3 beta 2)" : ", but 1.3 beta 2 is needed"),
                        "Install FOSE 1.3 beta 2 from fose.silverlock.org (scripts\\setup-game.ps1 does it)."});
  } else {
    r.checks.push_back({false, true, "FOSE is not installed", "Install FOSE 1.3 beta 2 from fose.silverlock.org (scripts\\setup-game.ps1 does it)."});
  }

  // Our plugin.
  const fs::path pluginDir = data / "FOSE" / "Plugins";
  const fs::path installed = pluginDir / kPluginFile;
  const fs::path shipped = selfDir() / kPluginFile;
  const bool haveShipped = fs::exists(shipped, ec);
  bool pluginOk = fs::exists(installed, ec) && (!haveShipped || sameFile(installed, shipped));
  if (!pluginOk && fix && haveShipped) {
    fs::create_directories(pluginDir, ec);
    fs::copy_file(shipped, installed, fs::copy_options::overwrite_existing, ec);
    pluginOk = !ec;
  }
  r.checks.push_back({pluginOk, true, pluginOk ? "FO3 Co-op plugin installed" : "FO3 Co-op plugin missing or outdated in Data\\FOSE\\Plugins",
                      "Run `fo3coop doctor --fix`."});

  // Native UI menus and textures (Pip-Boy Online tab, Start Menu logo badge, Loading Screen slide).
  static const char* kAssets[] = {
      "menus/FO3Coop/pipboy_online.xml",
      "menus/FO3Coop/start_menu_badge.xml",
      "menus/FO3Coop/hud_dialogue.xml",
      "textures/Interface/Main/fo3coop_logo.dds",
      "textures/Interface/Loading/fo3coop_slide.dds",
  };
  fs::path assetRoot = selfDir() / "assets";
  if (!fs::exists(assetRoot / "menus", ec)) {
    fs::path probe = selfDir();
    for (int i = 0; i < 5; ++i) {
      if (fs::exists(probe / "assets" / "menus", ec)) {
        assetRoot = probe / "assets";
        break;
      }
      probe = probe.parent_path();
    }
  }
  const bool haveAssets = fs::exists(assetRoot / "menus", ec);
  bool assetsOk = true;
  for (const char* rel : kAssets) {
    const fs::path src = assetRoot / rel;
    const fs::path dst = data / rel;
    const bool srcPresent = haveAssets && fs::exists(src, ec);
    bool oneOk = fs::exists(dst, ec) && (!srcPresent || sameFile(dst, src));
    if (!oneOk && fix && srcPresent) {
      fs::create_directories(dst.parent_path(), ec);
      fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
      oneOk = !ec;
    }
    if (!oneOk) assetsOk = false;
  }
  // Critical: the plugin only reads these (the Pip-Boy Online tab is one of them), it never
  // writes them, so a session without them would have no co-op menu.
  r.checks.push_back({assetsOk, true,
                      assetsOk ? "Native Pip-Boy UI menus and textures installed"
                               : "Native Pip-Boy UI menus or textures missing/outdated in Data\\menus and Data\\textures",
                      haveAssets ? "Run `fo3coop doctor --fix`." : "Reinstall FO3WithMe: the assets folder next to fo3coop.exe is missing."});

  // DLCs present and active.
  const auto active = pluginsTxt();
  std::string missing;
  for (const auto& m : files::vanillaMasters()) {
    const bool present = fs::exists(data / files::widen(m), ec);
    const bool listed = m == "Fallout3.esm" || std::any_of(active.begin(), active.end(), [&](const std::string& a) { return iequals(a, m); });
    if (!present || !listed) missing += (missing.empty() ? "" : ", ") + m;
  }
  r.checks.push_back({missing.empty(), true, missing.empty() ? "All five DLCs installed and active" : "Not installed or not active: " + missing,
                      "Start Fallout 3 from Steam once and tick every DLC under Data Files."});

  // Load order of the vanilla masters.
  bool ordered = true;
  for (size_t i = 0; i < files::vanillaMasters().size(); ++i) {
    const fs::path p = data / files::widen(files::vanillaMasters()[i]);
    if (!fs::exists(p, ec)) continue;
    if (fs::last_write_time(p, ec) != canonicalTime(i)) ordered = false;
  }
  if (!ordered && fix) {
    ordered = true;
    for (size_t i = 0; i < files::vanillaMasters().size(); ++i) {
      const fs::path p = data / files::widen(files::vanillaMasters()[i]);
      if (!fs::exists(p, ec)) continue;
      fs::last_write_time(p, canonicalTime(i), ec);
      if (ec) ordered = false;
    }
  }
  r.checks.push_back({ordered, true, ordered ? "Load order: Fallout3, Anchorage, ThePitt, BrokenSteel, PointLookout, Zeta" : "Load order of the DLCs is not fixed (Steam gives them all the same date)",
                      "Run `fo3coop doctor --fix`."});

  // Steam: let Fallout3.exe start directly instead of bouncing through Steam.
  const fs::path appid = game / "steam_appid.txt";
  bool appidOk = fs::exists(appid, ec);
  if (!appidOk && fix) {
    std::ofstream(appid) << "22370";
    appidOk = fs::exists(appid, ec);
  }
  r.checks.push_back({appidOk, false, appidOk ? "steam_appid.txt present" : "steam_appid.txt missing (the game may restart through Steam and lose the session)",
                      "Run `fo3coop doctor --fix`."});
  return r;
}

std::string jsonEscape(const std::string& s) {
  std::string out;
  for (char c : s) {
    if (c == '"' || c == '\\') out += '\\';
    if (static_cast<unsigned char>(c) >= 0x20) out += c;
  }
  return out;
}

int printReport(const Report& r, bool json) {
  if (json) {
    std::printf("{\"ready\":%s,\"gameDir\":\"%s\",\"checks\":[", r.ready() ? "true" : "false",
                r.gameDir ? jsonEscape(r.gameDir->string()).c_str() : "");
    for (size_t i = 0; i < r.checks.size(); ++i) {
      const auto& c = r.checks[i];
      std::printf("%s{\"ok\":%s,\"critical\":%s,\"text\":\"%s\",\"fix\":\"%s\"}", i ? "," : "", c.ok ? "true" : "false", c.critical ? "true" : "false",
                  jsonEscape(c.text).c_str(), jsonEscape(c.fix).c_str());
    }
    std::printf("]}\n");
  } else {
    std::printf("FO3 Co-op %s - doctor\n", kModVersion);
    if (r.gameDir) std::printf("  game: %s\n", r.gameDir->string().c_str());
    for (const auto& c : r.checks) {
      std::printf("  [%s] %s\n", c.ok ? "ok" : (c.critical ? "!!" : " ?"), c.text.c_str());
      if (!c.ok) std::printf("       -> %s\n", c.fix.c_str());
    }
    std::printf(r.ready() ? "  Ready.\n" : "  Not ready yet.\n");
  }
  return r.ready() ? 0 : 3;
}

// ——— sessions ———

struct SessionOptions {
  Role role = Role::Host;
  uint16_t port = kDefaultPort;
  std::string server;  // guest: host[:port]
  std::string name;
  std::string id;
  std::string color;  // optional 6-hex RRGGBB player compass/tag pill color
  bool localOnly = false;
  bool devMulti = false;  // let a second Fallout 3 run on this PC (testing host + guest on one machine)
  std::string input;      // testing two windows at once: "keyboard" (no gamepad) or "gamepad"
  std::optional<fs::path> gameDir;
};

std::string randomHex(size_t bytes) {
  std::vector<uint8_t> b(bytes);
  BCryptGenRandom(nullptr, b.data(), static_cast<ULONG>(b.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
  static const char* hex = "0123456789abcdef";
  std::string s;
  for (uint8_t x : b) {
    s += hex[x >> 4];
    s += hex[x & 15];
  }
  return s;
}

// The current environment with `vars` set (replacing any existing values).
std::wstring environmentWith(const std::vector<std::pair<std::wstring, std::wstring>>& vars) {
  std::wstring block;
  wchar_t* env = GetEnvironmentStringsW();
  for (const wchar_t* p = env; *p; p += wcslen(p) + 1) {
    const std::wstring entry = p;
    const auto eq = entry.find(L'=', 1);
    const std::wstring key = eq == std::wstring::npos ? entry : entry.substr(0, eq);
    bool replaced = false;
    for (const auto& [k, v] : vars)
      if (_wcsicmp(k.c_str(), key.c_str()) == 0) replaced = true;
    if (!replaced) block += entry + L'\0';
  }
  FreeEnvironmentStringsW(env);
  for (const auto& [k, v] : vars) block += k + L"=" + v + L'\0';
  block += L'\0';
  return block;
}

PROCESS_INFORMATION spawn(const fs::path& exe, std::wstring args, const fs::path& cwd, const std::wstring* env) {
  STARTUPINFOW si{};
  si.cb = sizeof si;
  PROCESS_INFORMATION pi{};
  std::wstring cmd = L"\"" + exe.wstring() + L"\" " + args;
  if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, env ? CREATE_UNICODE_ENVIRONMENT : 0,
                      env ? const_cast<wchar_t*>(env->c_str()) : nullptr, cwd.c_str(), &si, &pi))
    return {};
  return pi;
}

void writeEvent(const fs::path& file, const char* name, const std::string& detail) {
  std::ofstream f(file, std::ios::app | std::ios::binary);
  f << "{\"event\":\"" << name << "\",\"player\":0,\"detail\":\"" << jsonEscape(detail) << "\"}\n";
}

int runSession(const SessionOptions& o) {
  const Report report = doctor(false, o.gameDir);
  if (!report.ready()) {
    printReport(report, false);
    return 3;
  }
  const fs::path game = *report.gameDir;
  const fs::path events = selfDir() / "fo3coop-events.jsonl";

  const std::string name = !o.name.empty() ? o.name : !files::env("FO3COOP_PLAYER_NAME").empty() ? files::env("FO3COOP_PLAYER_NAME") : files::env("USERNAME");
  const std::string id = !o.id.empty() ? o.id : !files::env("FO3COOP_PLAYER_ID").empty() ? files::env("FO3COOP_PLAYER_ID") : "local-" + name;
  const std::string color = !o.color.empty() ? o.color : files::env("FO3COOP_PLAYER_COLOR");

  std::vector<std::pair<std::wstring, std::wstring>> vars = {
      {L"FO3COOP_ROLE", o.role == Role::Host ? L"host" : L"guest"},
      {L"FO3COOP_PLAYER_NAME", files::widen(name)},
      {L"FO3COOP_PLAYER_ID", files::widen(id)},
      {L"FO3COOP_EVENTS", events.wstring()},
  };
  if (!color.empty()) vars.push_back({L"FO3COOP_PLAYER_COLOR", files::widen(color)});
  if (o.devMulti) vars.push_back({L"FO3COOP_DEV_MULTI", L"1"});
  if (!o.input.empty()) vars.push_back({L"FO3COOP_INPUT", files::widen(o.input)});

  // The server lives in a job that closes with this process: no orphan servers, ever.
  HANDLE job = CreateJobObjectW(nullptr, nullptr);
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
  limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
  SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof limits);
  PROCESS_INFORMATION server{};

  if (o.role == Role::Host) {
    const std::string token = randomHex(16);
    const std::wstring args = L"--port " + std::to_wstring(o.port) + L" --bind " + (o.localOnly ? L"127.0.0.1" : L"0.0.0.0") +
                              L" --host-token " + files::widen(token);
    server = spawn(selfDir() / "fo3coop-server.exe", args, selfDir(), nullptr);
    if (!server.hProcess) {
      std::printf("Could not start fo3coop-server.exe (error %lu).\n", GetLastError());
      return 4;
    }
    AssignProcessToJobObject(job, server.hProcess);
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    if (WaitForSingleObject(server.hProcess, 0) == WAIT_OBJECT_0) {
      std::printf("fo3coop-server.exe stopped right away: is UDP port %u in use? See its log in Documents\\My Games\\Fallout3\\FO3Coop\\logs.\n", o.port);
      return 4;
    }
    vars.push_back({L"FO3COOP_SERVER", L"127.0.0.1:" + std::to_wstring(o.port)});
    vars.push_back({L"FO3COOP_HOST_TOKEN", files::widen(token)});
    std::printf("Hosting on UDP %u. Friends join with: fo3coop join --server <your address>:%u\n", o.port, o.port);
  } else {
    vars.push_back({L"FO3COOP_SERVER", files::widen(o.server)});
    std::printf("Joining %s\n", o.server.c_str());
  }

  const std::wstring env = environmentWith(vars);
  PROCESS_INFORMATION gameProc = spawn(game / "Fallout3.exe", L"", game, &env);
  if (!gameProc.hProcess) {
    std::printf("Could not start Fallout3.exe (error %lu).\n", GetLastError());
    writeEvent(events, "error", "Fallout 3 did not start");
    CloseHandle(job);
    return 5;
  }
  std::printf("Fallout 3 started (pid %lu). This window closes the session when the game exits.\n", gameProc.dwProcessId);
  WaitForSingleObject(gameProc.hProcess, INFINITE);
  DWORD code = 0;
  GetExitCodeProcess(gameProc.hProcess, &code);
  CloseHandle(gameProc.hProcess);
  CloseHandle(gameProc.hThread);
  if (server.hProcess) {
    CloseHandle(server.hProcess);
    CloseHandle(server.hThread);
  }
  CloseHandle(job);  // takes the server with it
  std::printf("Fallout 3 exited (%lu). Session closed.\n", code);
  return 0;
}

void usage() {
  std::puts(
      "fo3coop doctor [--fix] [--json] [--game-dir DIR]\n"
      "fo3coop host [--port 7850] [--name NAME] [--id ID] [--color RRGGBB] [--local-only] [--game-dir DIR]\n"
      "fo3coop join --server HOST[:PORT] [--name NAME] [--id ID] [--color RRGGBB] [--game-dir DIR]\n"
      "With FO3COOP_NET=host|client and FO3COOP_NET_PORT set, no command is needed.\n"
      "--dev-multi (host/join): allow a second Fallout 3 on this PC, for testing.\n"
      "--input keyboard|gamepad (host/join): testing two windows at once, keyboard and mouse in one\n"
      "  (it ignores the gamepad), the gamepad in the other.");
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
  std::vector<std::wstring> args(argv + 1, argv + argc);
  std::wstring cmd = args.empty() ? L"" : args[0];

  // Environment-driven launch mode for external launchers or scripts.
  if (cmd.empty()) {
    const std::string netMode = files::env("FO3COOP_NET");
    const int port = std::atoi(files::env("FO3COOP_NET_PORT").c_str());
    if ((netMode == "host" || netMode == "client") && port > 0 && port < 65536) {
      SessionOptions o;
      o.role = netMode == "host" ? Role::Host : Role::Guest;
      o.port = static_cast<uint16_t>(port);
      o.server = "127.0.0.1:" + std::to_string(port);
      return runSession(o);
    }
    usage();
    return 1;
  }

  bool fix = false, json = false;
  SessionOptions o;
  for (size_t i = 1; i < args.size(); ++i) {
    const std::wstring& a = args[i];
    const bool v = i + 1 < args.size();
    if (a == L"--fix") fix = true;
    else if (a == L"--json") json = true;
    else if (a == L"--local-only") o.localOnly = true;
    else if (a == L"--dev-multi") o.devMulti = true;
    else if (a == L"--input" && v && (args[i + 1] == L"keyboard" || args[i + 1] == L"gamepad")) o.input = files::narrow(args[++i]);
    else if (a == L"--port" && v) o.port = static_cast<uint16_t>(_wtoi(args[++i].c_str()));
    else if (a == L"--server" && v) o.server = files::narrow(args[++i]);
    else if (a == L"--name" && v) o.name = files::narrow(args[++i]);
    else if (a == L"--id" && v) o.id = files::narrow(args[++i]);
    else if (a == L"--color" && v) o.color = files::narrow(args[++i]);
    else if (a == L"--game-dir" && v) o.gameDir = fs::path(args[++i]);
    else {
      usage();
      return 1;
    }
  }

  if (cmd == L"doctor") return printReport(doctor(fix, o.gameDir), json);
  if (cmd == L"host") {
    o.role = Role::Host;
    return runSession(o);
  }
  if (cmd == L"join") {
    std::string host;
    uint16_t port = 0;
    if (!parseAddress(o.server, host, port, kDefaultPort)) {
      std::puts("join needs --server HOST[:PORT]");
      return 1;
    }
    o.role = Role::Guest;
    o.server = host + ":" + std::to_string(port);
    return runSession(o);
  }
  usage();
  return 1;
}
