#pragma once
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "fo3coop/protocol.h"

struct _ENetHost;
struct _ENetPeer;

namespace fo3coop {

struct NetEvent {
  enum class Type { Connected, Disconnected, Message };
  Type type = Type::Message;
  Channel channel = Channel::Control;
  std::vector<uint8_t> data;
};

// What a client session sends through. NetClient is the ENet one; tests use an in-memory one.
class ClientLink {
public:
  virtual ~ClientLink() = default;
  virtual void send(Channel ch, std::vector<uint8_t> bytes) = 0;
  // Bytes handed to the link and not yet acknowledged; bulk senders pause while it is high.
  virtual uint32_t queuedBytes() const = 0;
};

// An ENet connection to the server, serviced on its own thread. The owner sends with send()
// from any thread and drains what arrived with poll() (typically once per frame).
class NetClient final : public ClientLink {
public:
  NetClient() = default;
  ~NetClient() override;
  NetClient(const NetClient&) = delete;
  NetClient& operator=(const NetClient&) = delete;

  bool start(const std::string& host, uint16_t port, std::string* error);
  void stop();

  void send(Channel ch, std::vector<uint8_t> bytes) override;
  uint32_t queuedBytes() const override { return queued_.load(); }
  std::vector<NetEvent> poll();
  uint32_t rttMs() const { return rtt_.load(); }

private:
  void run();

  struct Out {
    Channel ch;
    std::vector<uint8_t> data;
  };

  std::thread thread_;
  std::atomic<bool> stop_{false};
  std::mutex mutex_;
  std::vector<Out> outbox_;
  std::vector<NetEvent> inbox_;
  std::atomic<uint32_t> queued_{0};
  std::atomic<uint32_t> rtt_{0};
  _ENetHost* host_ = nullptr;
  _ENetPeer* peer_ = nullptr;
  bool connected_ = false;  // worker thread only
};

// enet_initialize once per process (thread-safe).
void ensureEnet();
// "host:port" or "host" (then defaultPort).
bool parseAddress(const std::string& text, std::string& host, uint16_t& port, uint16_t defaultPort);

}  // namespace fo3coop
