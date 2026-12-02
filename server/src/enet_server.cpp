#include "enet_server.h"

#include <enet/enet.h>

#include <chrono>

#include "fo3coop/log.h"
#include "fo3coop/net_client.h"

namespace fo3coop::server {

EnetServer::~EnetServer() {
  if (host_) enet_host_destroy(host_);
}

bool EnetServer::listen(const std::string& bindAddress, uint16_t port, uint8_t maxPlayers, std::string* error) {
  ensureEnet();
  ENetAddress address{};
  if (bindAddress.empty() || bindAddress == "0.0.0.0") {
    address.host = ENET_HOST_ANY;
  } else if (enet_address_set_host_ip(&address, bindAddress.c_str()) != 0) {
    if (error) *error = "bad bind address " + bindAddress;
    return false;
  }
  address.port = port;
  // A few spare peer slots so a full session can still answer "full" instead of timing out.
  host_ = enet_host_create(&address, static_cast<size_t>(maxPlayers) + 4, kChannelCount, 0, 0);
  if (!host_) {
    if (error) *error = "cannot listen on UDP port " + std::to_string(port) + " (in use?)";
    return false;
  }
  host_->mtu = kMtu;
  ENetAddress bound{};
  enet_socket_get_address(host_->socket, &bound);
  port_ = bound.port;
  return true;
}

void EnetServer::service(ServerCore& core, uint32_t timeoutMs) {
  ENetEvent ev;
  int r = enet_host_service(host_, &ev, timeoutMs);
  while (r > 0) {
    switch (ev.type) {
      case ENET_EVENT_TYPE_CONNECT: {
        const PeerId id = next_++;
        ev.peer->data = reinterpret_cast<void*>(static_cast<uintptr_t>(id));
        enet_peer_timeout(ev.peer, 32, 5000, 15000);
        peers_[id] = ev.peer;
        core.onConnect(id);
        break;
      }
      case ENET_EVENT_TYPE_RECEIVE: {
        const auto id = static_cast<PeerId>(reinterpret_cast<uintptr_t>(ev.peer->data));
        if (ev.channelID < kChannelCount)
          core.onReceive(id, static_cast<Channel>(ev.channelID), std::vector<uint8_t>(ev.packet->data, ev.packet->data + ev.packet->dataLength));
        enet_packet_destroy(ev.packet);
        break;
      }
      case ENET_EVENT_TYPE_DISCONNECT: {
        const auto id = static_cast<PeerId>(reinterpret_cast<uintptr_t>(ev.peer->data));
        peers_.erase(id);
        if (id != 0) core.onDisconnect(id);
        break;
      }
      default:
        break;
    }
    r = enet_host_check_events(host_, &ev);
  }
  enet_host_flush(host_);
}

void EnetServer::send(PeerId peer, Channel ch, std::vector<uint8_t> bytes) {
  auto it = peers_.find(peer);
  if (it == peers_.end()) return;
  const enet_uint32 flags = ch == Channel::State ? 0 : ENET_PACKET_FLAG_RELIABLE;
  ENetPacket* p = enet_packet_create(bytes.data(), bytes.size(), flags);
  if (enet_peer_send(it->second, static_cast<enet_uint8>(ch), p) < 0) enet_packet_destroy(p);
}

void EnetServer::disconnect(PeerId peer) {
  auto it = peers_.find(peer);
  if (it != peers_.end()) enet_peer_disconnect_later(it->second, 0);
}

uint32_t EnetServer::queuedBytes(PeerId peer) const {
  auto it = peers_.find(peer);
  if (it == peers_.end()) return 0;
  ENetPeer* p = it->second;
  uint32_t pending = p->reliableDataInTransit;
  for (ENetListIterator i = enet_list_begin(&p->outgoingCommands); i != enet_list_end(&p->outgoingCommands); i = enet_list_next(i))
    pending += reinterpret_cast<ENetOutgoingCommand*>(i)->fragmentLength;
  for (ENetListIterator i = enet_list_begin(&p->outgoingSendReliableCommands); i != enet_list_end(&p->outgoingSendReliableCommands);
       i = enet_list_next(i))
    pending += reinterpret_cast<ENetOutgoingCommand*>(i)->fragmentLength;
  return pending;
}

int runServer(const ServerConfig& config, const std::string& bindAddress, uint16_t port, const std::atomic<bool>& stop,
              std::atomic<uint16_t>* boundPort) {
  EnetServer net;
  std::string error;
  if (!net.listen(bindAddress, port, config.maxPlayers, &error)) {
    LOG_ERROR("%s", error.c_str());
    return 2;
  }
  if (boundPort) *boundPort = net.port();
  LOG_INFO("FO3 Co-op server %s (protocol %u) listening on %s:%u", kModVersion, kProtocolVersion,
           bindAddress.empty() ? "0.0.0.0" : bindAddress.c_str(), net.port());

  ServerCore core(config, net);
  const auto start = std::chrono::steady_clock::now();
  while (!stop) {
    net.service(core, 5);
    core.tick(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count()));
  }
  LOG_INFO("server stopping");
  return 0;
}

}  // namespace fo3coop::server
