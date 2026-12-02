// fo3coop-bot — a headless player for trying the server without the game.
//
//   fo3coop-bot --server 127.0.0.1:7850 [--role host --host-token T] [--name Bot] [--no-sync]
//               [--world-mb 2] [--duration 10]

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <string>

#include "bot.h"
#include "fo3coop/game_files.h"
#include "fo3coop/log.h"
#include "fo3coop/net_client.h"

namespace {
std::atomic<bool> gStop{false};
BOOL WINAPI onConsoleSignal(DWORD) {
  gStop = true;
  return TRUE;
}
}  // namespace

int wmain(int argc, wchar_t** argv) {
  using namespace fo3coop;
  bot::BotOptions o;
  for (int i = 1; i < argc; ++i) {
    const std::wstring a = argv[i];
    const bool v = i + 1 < argc;
    if (a == L"--server" && v) {
      if (!parseAddress(files::narrow(argv[++i]), o.server, o.port, kDefaultPort)) return 1;
    } else if (a == L"--role" && v) {
      o.role = std::wstring(argv[++i]) == L"host" ? Role::Host : Role::Guest;
    } else if (a == L"--host-token" && v) {
      o.hostToken = files::narrow(argv[++i]);
    } else if (a == L"--name" && v) {
      o.name = files::narrow(argv[++i]);
    } else if (a == L"--no-sync") {
      o.worldSync = false;
    } else if (a == L"--world-mb" && v) {
      o.snapshotBytes = static_cast<uint32_t>(_wtoi(argv[++i])) << 20;
    } else if (a == L"--duration" && v) {
      o.durationMs = static_cast<uint32_t>(_wtoi(argv[++i])) * 1000;
    } else {
      std::puts("usage: fo3coop-bot --server host[:port] [--role host --host-token T] [--name N] [--no-sync] [--world-mb N] [--duration S]");
      return 1;
    }
  }
  log::echoToStdout(true);
  SetConsoleCtrlHandler(onConsoleSignal, TRUE);
  const auto r = bot::runBot(o, gStop);
  std::printf("slot %u | live %s | snapshot %s | %zu events | %u player states | gaps %u | malformed %u%s%s\n", r.slot,
              r.reachedLive ? "yes" : "no", r.snapshotOk ? "ok" : "-", r.events.size(), r.playerStates, r.gaps, r.malformed,
              r.rejected ? " | rejected: " : "", r.rejected ? r.rejectDetail.c_str() : "");
  return r.rejected ? 2 : 0;
}
