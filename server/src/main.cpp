// fo3coop-server — the session authority, started by `fo3coop host` next to the host's game.
//
//   fo3coop-server --port 7850 [--bind 127.0.0.1] --host-token <secret> [--data <dir>] [--max-players 8]

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <string>

#include "enet_server.h"
#include "fo3coop/game_files.h"
#include "fo3coop/log.h"

namespace {

std::atomic<bool> gStop{false};

BOOL WINAPI onConsoleSignal(DWORD) {
  gStop = true;
  return TRUE;
}

void usage() {
  std::puts("usage: fo3coop-server --port <udp port> --host-token <secret> [--bind <ip>] [--data <dir>] [--max-players <2-8>]");
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
  using namespace fo3coop;
  server::ServerConfig config;
  std::string bind = "0.0.0.0";
  uint16_t port = kDefaultPort;
  config.dataDir = files::coopDir();

  for (int i = 1; i < argc; ++i) {
    const std::wstring a = argv[i];
    const bool hasValue = i + 1 < argc;
    if (a == L"--port" && hasValue) {
      port = static_cast<uint16_t>(_wtoi(argv[++i]));
    } else if (a == L"--bind" && hasValue) {
      bind = files::narrow(argv[++i]);
    } else if (a == L"--host-token" && hasValue) {
      config.hostToken = files::narrow(argv[++i]);
    } else if (a == L"--data" && hasValue) {
      config.dataDir = argv[++i];
    } else if (a == L"--max-players" && hasValue) {
      const int n = _wtoi(argv[++i]);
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
  SetConsoleCtrlHandler(onConsoleSignal, TRUE);
  return server::runServer(config, bind, port, gStop);
}
