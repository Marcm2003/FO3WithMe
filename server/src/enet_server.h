#pragma once
#include <atomic>
#include <cstdint>
#include <map>
#include <string>

#include "server_core.h"

struct _ENetHost;
struct _ENetPeer;

namespace fo3coop::server {

// ServerCore's transport over ENet. Single-threaded: whoever calls service() owns it.
class EnetServer final : public Transport {
public:
  ~EnetServer() override;

  bool listen(const std::string& bindAddress, uint16_t port, uint8_t maxPlayers, std::string* error);
  uint16_t port() const { return port_; }
  // Wait up to timeoutMs for network events and hand them to `core`.
  void service(ServerCore& core, uint32_t timeoutMs);

  void send(PeerId peer, Channel ch, std::vector<uint8_t> bytes) override;
  void disconnect(PeerId peer) override;
  uint32_t queuedBytes(PeerId peer) const override;

private:
  _ENetHost* host_ = nullptr;
  std::map<PeerId, _ENetPeer*> peers_;
  PeerId next_ = 1;
  uint16_t port_ = 0;
};

// The whole server loop: listen, service, tick, until `stop` turns true. Returns the exit code.
// `boundPort` (optional) receives the real port once listening (useful with port 0 in tests).
int runServer(const ServerConfig& config, const std::string& bindAddress, uint16_t port, const std::atomic<bool>& stop,
              std::atomic<uint16_t>* boundPort = nullptr);

}  // namespace fo3coop::server
