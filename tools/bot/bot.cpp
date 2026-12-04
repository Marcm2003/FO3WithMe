#include "bot.h"

#include <chrono>
#include <cmath>
#include <thread>

#include "fo3coop/crc32.h"
#include "fo3coop/log.h"
#include "fo3coop/net_client.h"
#include "fo3coop/session.h"

namespace fo3coop::bot {

int64_t nowUs() {
  return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

CompatProfile fakeCompat() {
  CompatProfile p;
  p.exeCrc = 0xB07B07u;
  p.exeSize = 16855040;
  p.foseVersion = kFoseMinVersion;
  p.plugins = {{"Fallout3.esm", 288771262, 0x11111111}, {"Anchorage.esm", 13880961, 0x22222222}};
  return p;
}

std::vector<uint8_t> fakeWorld(uint32_t size) {
  std::vector<uint8_t> v(size);
  uint32_t x = 0x9E3779B9u;
  for (auto& b : v) {
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    b = static_cast<uint8_t>(x);
  }
  return v;
}

namespace {

class Bot final : public SessionHooks {
public:
  Bot(const BotOptions& o, BotResult& r) : o_(o), r_(r), session_(net_, *this) {}

  void run(const std::atomic<bool>& stop) {
    std::string error;
    if (!net_.start(o_.server, o_.port, &error)) {
      LOG_ERROR("[%s] %s", o_.name.c_str(), error.c_str());
      return;
    }
    const int64_t start = nowUs();
    while (!stop && !r_.rejected && session_.phase() != Phase::Ended) {
      if (o_.durationMs && nowUs() - start > static_cast<int64_t>(o_.durationMs) * 1000) break;
      for (auto& e : net_.poll()) {
        switch (e.type) {
          case NetEvent::Type::Connected: {
            r_.connected = true;
            Hello h;
            h.modVersion = kModVersion;
            h.role = o_.role;
            h.hostToken = o_.hostToken;
            h.playerId = o_.id.empty() ? "bot-" + o_.name : o_.id;
            h.playerName = o_.name;
            h.compat = o_.compat.plugins.empty() && o_.compat.exeCrc == 0 ? fakeCompat() : o_.compat;
            session_.onConnected(h);
            if (o_.role == Role::Host) session_.setHostStatus({true, true, o_.worldSync, "bot-world"});
            break;
          }
          case NetEvent::Type::Message:
            session_.onMessage(e.data);
            break;
          case NetEvent::Type::Disconnected:
            session_.onDisconnected();
            break;
        }
      }
      session_.update();
      if (session_.phase() == Phase::Live) play();
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    if (holding_) release();
    r_.finalPhase = session_.phase();
    r_.gaps = session_.gaps();
    r_.malformed = session_.malformed();
    net_.stop();
  }

  void onWelcome(uint8_t slot, const std::vector<PlayerInfo>&) override {
    r_.slot = slot;
    if (o_.welcomedSlot) *o_.welcomedSlot = slot;
  }
  void onRejected(RejectReason reason, const std::string& detail) override {
    r_.rejected = true;
    r_.rejectReason = reason;
    r_.rejectDetail = detail;
  }
  void onPhase(Phase phase, const std::string&) override {
    if (phase == Phase::Live) r_.reachedLive = true;
  }
  void onPlayerState(const PlayerState&) override { ++r_.playerStates; }
  void onEvent(const EventCommit& e) override {
    uint32_t h = crc32(&e.origin, 1);
    h = crc32(&e.kind, 2, h);
    h = crc32(e.payload.data(), e.payload.size(), h);
    r_.events[e.seq] = h;
  }
  void onContainerGrant(const ContainerGrant& g) override {
    waitingGrant_ = false;
    if (!g.granted) return;
    holding_ = true;
    holdFrom_ = nowUs();
    releaseAt_ = holdFrom_ + 30'000;
  }
  void onSnapshotRequested(uint32_t transferId) override {
    session_.provideSnapshot(transferId, fakeWorld(o_.snapshotBytes), session_.appliedSeq());
  }
  void onSnapshotReady(std::vector<uint8_t> data, uint64_t seq) override {
    r_.snapshotOk = data == fakeWorld(static_cast<uint32_t>(data.size()));
    r_.snapshotSeq = seq;
    session_.snapshotLoaded();
  }

private:
  void play() {
    const int64_t now = nowUs();
    if (now - lastState_ >= 50'000) {
      lastState_ = now;
      PlayerState s;
      s.timeMs = static_cast<uint32_t>(now / 1000);
      ++tick_;
      s.cell = 0x0001ABCD;
      const float t = static_cast<float>(tick_) * 0.05f;
      s.pos[0] = std::cos(t) * 500.f;
      s.pos[1] = std::sin(t) * 500.f;
      s.rotZ = t;
      s.health = 255;
      session_.sendPlayerState(s);
    }
    if (o_.eventEveryMs && now - lastEvent_ >= static_cast<int64_t>(o_.eventEveryMs) * 1000) {
      lastEvent_ = now;
      std::vector<uint8_t> payload = {session_.slot(), static_cast<uint8_t>(r_.proposed), static_cast<uint8_t>(r_.proposed >> 8)};
      session_.proposeEvent(EventKind::Test, std::move(payload));
      ++r_.proposed;
    }
    if (!o_.useContainers) return;
    if (holding_ && now >= releaseAt_) release();
    if (!holding_ && !waitingGrant_ && now - lastOpen_ >= 40'000) {
      lastOpen_ = now;
      waitingGrant_ = true;
      session_.openContainer(o_.containerRef);
    }
  }

  void release() {
    r_.holds.push_back({o_.containerRef, holdFrom_, nowUs()});  // stamped before the close leaves
    session_.closeContainer(o_.containerRef);
    holding_ = false;
  }

  const BotOptions& o_;
  BotResult& r_;
  NetClient net_;
  ClientSession session_;
  uint32_t tick_ = 0;
  int64_t lastState_ = 0, lastEvent_ = 0, lastOpen_ = 0;
  bool holding_ = false, waitingGrant_ = false;
  int64_t holdFrom_ = 0, releaseAt_ = 0;
};

}  // namespace

BotResult runBot(const BotOptions& options, const std::atomic<bool>& stop) {
  BotResult result;
  Bot bot(options, result);
  bot.run(stop);
  return result;
}

}  // namespace fo3coop::bot
