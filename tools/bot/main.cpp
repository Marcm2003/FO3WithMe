// fo3coop-bot — a headless player for trying the server without the game.
//
//   fo3coop-bot --server 127.0.0.1:7850 [--role host --host-token T] [--name Bot] [--no-sync]
//               [--world-mb 2] [--duration 10]

#ifdef _WIN32
#include <windows.h>
#else
#include <csignal>
#endif

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "bot.h"
#include "fo3coop/game_files.h"
#include "fo3coop/log.h"
#include "fo3coop/net_client.h"

namespace {
std::atomic<bool> gStop{false};
#ifdef _WIN32
BOOL WINAPI onConsoleSignal(DWORD) {
  gStop = true;
  return TRUE;
}
#else
void onPosixSignal(int) { gStop = true; }
#endif

int runMain(const std::vector<std::string>& args) {
  using namespace fo3coop;
  bot::BotOptions o;
  for (size_t i = 0; i < args.size(); ++i) {
    const std::string& a = args[i];
    const bool v = i + 1 < args.size();
    if (a == "--server" && v) {
      if (!parseAddress(args[++i], o.server, o.port, kDefaultPort)) return 1;
    } else if (a == "--role" && v) {
      o.role = args[++i] == "host" ? Role::Host : Role::Guest;
    } else if (a == "--host-token" && v) {
      o.hostToken = args[++i];
    } else if (a == "--name" && v) {
      o.name = args[++i];
    } else if (a == "--no-sync") {
      o.worldSync = false;
    } else if (a == "--world-mb" && v) {
      o.snapshotBytes = static_cast<uint32_t>(std::atoi(args[++i].c_str())) << 20;
    } else if (a == "--duration" && v) {
      o.durationMs = static_cast<uint32_t>(std::atoi(args[++i].c_str())) * 1000;
    } else {
      std::puts("usage: fo3coop-bot --server host[:port] [--role host --host-token T] [--name N] [--no-sync] [--world-mb N] [--duration S]");
      return 1;
    }
  }
  log::echoToStdout(true);
#ifdef _WIN32
  SetConsoleCtrlHandler(onConsoleSignal, TRUE);
#else
  std::signal(SIGINT, onPosixSignal);
  std::signal(SIGTERM, onPosixSignal);
#endif
  const auto r = bot::runBot(o, gStop);
  std::printf("slot %u | live %s | snapshot %s | %zu events | %u player states | gaps %u | malformed %u%s%s\n", r.slot,
              r.reachedLive ? "yes" : "no", r.snapshotOk ? "ok" : "-", r.events.size(), r.playerStates, r.gaps, r.malformed,
              r.rejected ? " | rejected: " : "", r.rejected ? r.rejectDetail.c_str() : "");
  return r.rejected ? 2 : 0;
}
}  // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
  std::vector<std::string> args;
  args.reserve(argc > 1 ? static_cast<size_t>(argc - 1) : 0);
  for (int i = 1; i < argc; ++i) args.push_back(fo3coop::files::narrow(argv[i]));
  return runMain(args);
}
#else
int main(int argc, char** argv) {
  std::vector<std::string> args;
  args.reserve(argc > 1 ? static_cast<size_t>(argc - 1) : 0);
  for (int i = 1; i < argc; ++i) args.emplace_back(argv[i]);
  return runMain(args);
}
#endif
