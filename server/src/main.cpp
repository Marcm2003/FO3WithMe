// fo3coop-server — the session authority, started by `fo3coop host` next to the host's game
// or standalone on a Windows/Linux dedicated server.
//
//   fo3coop-server --port 7850 [--bind 0.0.0.0] --host-token <secret> [--data <dir>] [--max-players 8]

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

#include "enet_server.h"
#include "fo3coop/game_files.h"
#include "fo3coop/log.h"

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

void usage() {
  std::puts("usage: fo3coop-server --port <udp port> --host-token <secret> [--bind <ip>] [--data <dir>] [--max-players <2-8>]");
}

int runMain(const std::vector<std::string>& args) {
  using namespace fo3coop;
  server::ServerConfig config;
  std::string bind = "0.0.0.0";
  uint16_t port = kDefaultPort;
  config.dataDir = files::coopDir();

  for (size_t i = 0; i < args.size(); ++i) {
    const std::string& a = args[i];
    const bool hasValue = i + 1 < args.size();
    if (a == "--port" && hasValue) {
      port = static_cast<uint16_t>(std::atoi(args[++i].c_str()));
    } else if (a == "--bind" && hasValue) {
      bind = args[++i];
    } else if (a == "--host-token" && hasValue) {
      config.hostToken = args[++i];
    } else if (a == "--data" && hasValue) {
#ifdef _WIN32
      config.dataDir = files::widen(args[++i]);
#else
      config.dataDir = args[++i];
#endif
    } else if (a == "--max-players" && hasValue) {
      const int n = std::atoi(args[++i].c_str());
      config.maxPlayers = static_cast<uint8_t>(n < 2 ? 2 : n > kMaxPlayers ? kMaxPlayers : n);
    } else {
      usage();
      return 1;
    }
  }
  if (config.hostToken.empty()) {
    usage();
    std::puts("--host-token is required: it is how the server knows which game is the host's.");
    return 1;
  }

  log::open(config.dataDir / "logs" / "server.log");
  log::echoToStdout(true);
#ifdef _WIN32
  SetConsoleCtrlHandler(onConsoleSignal, TRUE);
#else
  std::signal(SIGINT, onPosixSignal);
  std::signal(SIGTERM, onPosixSignal);
#endif
  return server::runServer(config, bind, port, gStop);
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
