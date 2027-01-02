// fo3coop-bot — a headless player for trying the server without the game.
//
//   fo3coop-bot --server 127.0.0.1:7850 [--role host --host-token T] [--name Bot] [--no-sync]
//               [--world-mb 2] [--duration 10]
//   fo3coop-bot --companion --server 127.0.0.1:7850 [--name N] [--index 0..6] [--color RRGGBB]
//
// A companion joins a real game on this PC (same Fallout 3, same plugins), follows the host and
// shoots at hostile NPCs. Orders on standard input: follow, stay, fire, hold, quit.

#ifdef _WIN32
#include <windows.h>
#else
#include <csignal>
#endif

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

#include "bot.h"
#include "companion.h"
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
  bool companion = false;
  bot::CompanionOptions c;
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
    } else if (a == "--companion") {
      companion = true;
    } else if (a == "--index" && v) {
      c.index = std::atoi(args[++i].c_str());
    } else if (a == "--color" && v) {
      c.pillColor = static_cast<uint32_t>(std::strtoul(args[++i].c_str(), nullptr, 16));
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
  if (companion) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);  // the DevKit reads it live
    c.server = o.server;
    c.port = o.port;
    c.name = o.name;
    std::string error;
    const auto game = files::findGameDir();
    const auto profile = game ? files::buildCompatProfile(*game, kFoseMinVersion, &error) : std::nullopt;
    if (!profile) {
      LOG_ERROR("Fallout 3 not found or unreadable: %s", error.c_str());
      return 1;
    }
    c.compat = *profile;
    static bot::CompanionOrders orders;  // outlives the reader thread
    std::thread([] {
      for (std::string line; std::getline(std::cin, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line == "follow" || line == "stay") orders.follow = line == "follow";
        else if (line == "fire" || line == "hold") orders.fire = line == "fire";
        else if (line == "quit") break;
      }
      orders.quit = true;  // also when whoever started it is gone
    }).detach();
    std::thread([] {
      while (!gStop) std::this_thread::sleep_for(std::chrono::milliseconds(50));
      orders.quit = true;
    }).detach();
    c.report = [](const char* doing, int health, int kills) { std::printf("state %s %d %d\n", doing, health, kills); };
    // The server may still be coming up: keep trying until it was in the game once.
    for (int attempt = 0; attempt < 60 && !orders.quit; ++attempt) {
      const auto r = bot::runCompanion(c, orders);
      if (r.rejected) return 2;
      if (r.reachedLive) return 0;
      for (int i = 0; i < 20 && !orders.quit; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    return orders.quit ? 0 : 1;
  }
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
