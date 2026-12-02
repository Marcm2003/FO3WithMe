#include "fo3coop/net_client.h"

#include <enet/enet.h>

#include <mutex>

#include "fo3coop/log.h"

namespace fo3coop {

void ensureEnet() {
  static std::once_flag once;
  std::call_once(once, [] {
    if (enet_initialize() != 0) LOG_ERROR("enet_initialize failed");
  });
}

bool parseAddress(const std::string& text, std::string& host, uint16_t& port, uint16_t defaultPort) {
  const auto colon = text.rfind(':');
  if (colon == std::string::npos) {
    host = text;
    port = defaultPort;
    return !host.empty();
  }
  host = text.substr(0, colon);
  const std::string p = text.substr(colon + 1);
  if (host.empty() || p.empty() || p.size() > 5 || p.find_first_not_of("0123456789") != std::string::npos) return false;
  const unsigned long v = std::stoul(p);
  if (v == 0 || v > 65535) return false;
  port = static_cast<uint16_t>(v);
  return true;
}

NetClient::~NetClient() { stop(); }

bool NetClient::start(const std::string& host, uint16_t port, std::string* error) {
  ensureEnet();
  ENetAddress address{};
  if (enet_address_set_host(&address, host.c_str()) != 0) {
    if (error) *error = "cannot resolve " + host;
    return false;
  }
  address.port = port;
  host_ = enet_host_create(nullptr, 1, kChannelCount, 0, 0);
  if (!host_) {
    if (error) *error = "cannot create a UDP socket";
    return false;
  }
  host_->mtu = kMtu;
  peer_ = enet_host_connect(host_, &address, kChannelCount, 0);
  if (!peer_) {
    enet_host_destroy(host_);
    host_ = nullptr;
    if (error) *error = "cannot start connecting";
    return false;
  }
  // Declare the server gone after 15 s without acknowledgements (loading screens don't count:
  // this thread keeps servicing the connection while the game thread is busy).
  enet_peer_timeout(peer_, 32, 5000, 15000);
  stop_ = false;
  thread_ = std::thread([this] { run(); });
  return true;
}

void NetClient::stop() {
  if (!thread_.joinable()) return;
  stop_ = true;
  thread_.join();
}

void NetClient::send(Channel ch, std::vector<uint8_t> bytes) {
  queued_ += static_cast<uint32_t>(bytes.size());
  std::lock_guard lock(mutex_);
  outbox_.push_back({ch, std::move(bytes)});
}

std::vector<NetEvent> NetClient::poll() {
  std::lock_guard lock(mutex_);
  std::vector<NetEvent> out;
  out.swap(inbox_);
  return out;
}

void NetClient::run() {
  auto push = [this](NetEvent e) {
    std::lock_guard lock(mutex_);
    inbox_.push_back(std::move(e));
  };

  while (!stop_) {
    std::vector<Out> out;
    {
      std::lock_guard lock(mutex_);
      out.swap(outbox_);
    }
    for (auto& o : out) {
      if (!connected_) continue;  // the session only sends after Connected; anything else is stale
      const enet_uint32 flags = o.ch == Channel::State ? 0 : ENET_PACKET_FLAG_RELIABLE;
      ENetPacket* p = enet_packet_create(o.data.data(), o.data.size(), flags);
      if (enet_peer_send(peer_, static_cast<enet_uint8>(o.ch), p) < 0) enet_packet_destroy(p);
    }

    ENetEvent ev;
    int r = enet_host_service(host_, &ev, 5);
    while (r > 0) {
      switch (ev.type) {
        case ENET_EVENT_TYPE_CONNECT:
          connected_ = true;
          push({NetEvent::Type::Connected, Channel::Control, {}});
          break;
        case ENET_EVENT_TYPE_RECEIVE:
          if (ev.channelID < kChannelCount)
            push({NetEvent::Type::Message, static_cast<Channel>(ev.channelID),
                  std::vector<uint8_t>(ev.packet->data, ev.packet->data + ev.packet->dataLength)});
          enet_packet_destroy(ev.packet);
          break;
        case ENET_EVENT_TYPE_DISCONNECT:
          connected_ = false;
          push({NetEvent::Type::Disconnected, Channel::Control, {}});
          break;
        default:
          break;
      }
      r = enet_host_check_events(host_, &ev);
    }

    // Pending = still in our outbox + queued in ENet + sent and not yet acknowledged.
    uint32_t pending = 0;
    {
      std::lock_guard lock(mutex_);
      for (const auto& o : outbox_) pending += static_cast<uint32_t>(o.data.size());
    }
    if (connected_) {
      for (ENetListIterator it = enet_list_begin(&peer_->outgoingCommands); it != enet_list_end(&peer_->outgoingCommands); it = enet_list_next(it))
        pending += reinterpret_cast<ENetOutgoingCommand*>(it)->fragmentLength;
      for (ENetListIterator it = enet_list_begin(&peer_->outgoingSendReliableCommands); it != enet_list_end(&peer_->outgoingSendReliableCommands);
           it = enet_list_next(it))
        pending += reinterpret_cast<ENetOutgoingCommand*>(it)->fragmentLength;
      pending += peer_->reliableDataInTransit;
      rtt_ = peer_->roundTripTime;
    }
    queued_ = pending;
  }

  if (connected_) {
    enet_peer_disconnect(peer_, 0);
    ENetEvent ev;
    const auto deadline = enet_time_get() + 300;
    bool gone = false;
    while (!gone && enet_time_get() < deadline && enet_host_service(host_, &ev, 20) >= 0) {
      if (ev.type == ENET_EVENT_TYPE_RECEIVE) enet_packet_destroy(ev.packet);
      if (ev.type == ENET_EVENT_TYPE_DISCONNECT) gone = true;
    }
    if (!gone) enet_peer_reset(peer_);
    connected_ = false;
  }
  enet_host_destroy(host_);
  host_ = nullptr;
  peer_ = nullptr;
}

}  // namespace fo3coop
