// The server and the client session together, over an in-memory network with no timing:
// every join path, rejection and handover, deterministic.
#include <doctest/doctest.h>

#include <deque>
#include <filesystem>
#include <map>
#include <memory>
#include <set>

#include "fo3coop/session.h"
#include "server_core.h"

using namespace fo3coop;
using namespace fo3coop::server;

namespace {

struct Packet {
  Channel ch;
  std::vector<uint8_t> bytes;
};

struct FakeTransport final : Transport {
  std::map<PeerId, std::deque<Packet>> toClient;
  std::set<PeerId> kicked;
  void send(PeerId p, Channel ch, std::vector<uint8_t> b) override { toClient[p].push_back({ch, std::move(b)}); }
  void disconnect(PeerId p) override { kicked.insert(p); }
  uint32_t queuedBytes(PeerId) const override { return 0; }
};

struct FakeLink final : ClientLink {
  std::deque<Packet> toServer;
  void send(Channel ch, std::vector<uint8_t> b) override { toServer.push_back({ch, std::move(b)}); }
  uint32_t queuedBytes() const override { return 0; }
};

struct Player final : SessionHooks {
  explicit Player(std::string n) : name(std::move(n)) {}
  std::string name;
  PeerId peer = 0;
  bool gone = false;
  FakeLink link;
  ClientSession session{link, *this};

  // What happened to this player.
  std::vector<std::string> joined, left;
  std::string rejectDetail;
  RejectReason rejectReason{};
  std::string lastDetail;
  std::vector<EventCommit> events;
  std::vector<PlayerState> states;
  std::vector<PlayerLook> looks;
  std::vector<Talk> talks;
  std::vector<PartyMsg> partyMsgs;
  std::map<uint8_t, uint8_t> partyMap;
  std::vector<ContainerGrant> grants;
  std::vector<CombatMsg> hits;
  std::vector<WorldClock> clocks;
  std::map<uint32_t, uint8_t> owners;
  bool gotSnapshot = false;
  std::vector<uint8_t> snapshot;

  // Host behavior.
  std::vector<uint8_t> world = {1, 2, 3, 4, 5};
  int abortsLeft = 0;

  void onRejected(RejectReason r, const std::string& d) override {
    rejectReason = r;
    rejectDetail = d;
  }
  void onPlayerJoined(const PlayerInfo& p) override { joined.push_back(p.name); }
  void onPlayerLeft(const PlayerInfo& p) override { left.push_back(p.name); }
  void onPhase(Phase, const std::string& d) override { lastDetail = d; }
  void onEvent(const EventCommit& e) override { events.push_back(e); }
  void onPlayerState(const PlayerState& s) override { states.push_back(s); }
  void onPlayerLook(const PlayerLook& l) override { looks.push_back(l); }
  void onTalk(const Talk& t) override { talks.push_back(t); }
  void onParty(const PartyMsg& m) override {
    partyMsgs.push_back(m);
    if (m.op == PartyOp::Sync) {
      partyMap.clear();
      for (const auto& e : m.members) partyMap[e.slot] = e.partyId;
    }
  }
  void onContainerGrant(const ContainerGrant& g) override { grants.push_back(g); }
  void onCombat(const CombatMsg& m) override { hits.push_back(m); }
  void onWorldClock(const WorldClock& c) override { clocks.push_back(c); }
  void onCellOwner(uint32_t cell, uint8_t owner) override { owners[cell] = owner; }
  void onSnapshotRequested(uint32_t id) override {
    if (abortsLeft > 0) {
      --abortsLeft;
      session.abortSnapshot(id, "disk full");
      return;
    }
    session.provideSnapshot(id, world, session.appliedSeq());
  }
  void onSnapshotReady(std::vector<uint8_t> data, uint64_t) override {
    gotSnapshot = true;
    snapshot = std::move(data);
    session.snapshotLoaded();
  }
};

CompatProfile vanilla() {
  CompatProfile p;
  p.exeCrc = 7;
  p.exeSize = 7;
  p.foseVersion = kFoseMinVersion;
  p.plugins = {{"Fallout3.esm", 1, 1}, {"Anchorage.esm", 2, 2}};
  return p;
}

struct Net {
  FakeTransport transport;
  std::unique_ptr<ServerCore> core;
  std::vector<Player*> players;
  PeerId nextPeer = 1;
  uint64_t now = 0;

  explicit Net(size_t maxLogBytes = 32u << 20) {
    ServerConfig cfg;
    cfg.hostToken = "token";
    cfg.dataDir = std::filesystem::temp_directory_path() / "fo3coop-test-flow";
    cfg.maxLogBytes = maxLogBytes;
    std::filesystem::remove_all(cfg.dataDir);
    core = std::make_unique<ServerCore>(cfg, transport);
  }

  void connect(Player& p, Role role, std::string token = {}, CompatProfile compat = vanilla(), uint16_t protocol = kProtocolVersion) {
    p.peer = nextPeer++;
    players.push_back(&p);
    core->onConnect(p.peer);
    Hello h;
    h.protocol = protocol;
    h.modVersion = kModVersion;
    h.role = role;
    h.hostToken = std::move(token);
    h.playerId = "id-" + p.name;
    h.playerName = p.name;
    h.compat = std::move(compat);
    p.session.onConnected(h);
    pump();
  }

  void hostEnters(Player& host, bool worldSync = true, bool acceptsGuests = true, std::string worldId = "w1") {
    host.session.setHostStatus({true, acceptsGuests, worldSync, std::move(worldId)});
    pump();
  }

  void drop(Player& p) {
    p.gone = true;
    p.session.onDisconnected();
    core->onDisconnect(p.peer);
    pump();
  }

  // Deliver everything until the network is quiet.
  void pump() {
    for (int guard = 0; guard < 10000; ++guard) {
      bool moved = false;
      for (Player* p : players) {
        if (p->gone) continue;
        p->session.update();
        while (!p->link.toServer.empty()) {
          Packet pk = std::move(p->link.toServer.front());
          p->link.toServer.pop_front();
          core->onReceive(p->peer, pk.ch, pk.bytes);
          moved = true;
        }
      }
      now += 10;
      core->tick(now);
      for (Player* p : players) {
        auto& q = transport.toClient[p->peer];
        while (!q.empty()) {
          Packet pk = std::move(q.front());
          q.pop_front();
          if (!p->gone) p->session.onMessage(pk.bytes);
          moved = true;
        }
        if (transport.kicked.count(p->peer) && !p->gone) {
          p->gone = true;
          p->session.onDisconnected();
          core->onDisconnect(p->peer);
          moved = true;
        }
      }
      if (!moved) return;
    }
    FAIL("network never went quiet");
  }

  // Let the server's retry timer run.
  void advance(uint64_t ms) {
    now += ms;
    core->tick(now);
    pump();
  }
};

}  // namespace

TEST_CASE("host hosts, guest joins through snapshot and catch-up") {
  Net net;
  Player host("Marc"), guest("Pau");
  net.connect(host, Role::Host, "token");
  CHECK(host.session.slot() == 1);
  CHECK(host.session.phase() == Phase::Waiting);

  net.hostEnters(host);
  CHECK(host.session.phase() == Phase::Live);

  // World events before anyone joins.
  host.session.proposeEvent(EventKind::QuestStage, {10});
  host.session.proposeEvent(EventKind::DoorOpen, {11});
  net.pump();
  CHECK(host.session.appliedSeq() == 2);

  net.connect(guest, Role::Guest);
  CHECK(guest.session.slot() == 2);
  CHECK(host.joined == std::vector<std::string>{"Pau"});
  CHECK(guest.gotSnapshot);
  CHECK(guest.snapshot == host.world);
  CHECK(guest.session.phase() == Phase::Live);
  CHECK(guest.session.appliedSeq() == 2);
  CHECK(guest.events.empty());  // both events were already inside the snapshot

  // Live from here: everyone gets every event, in one order, including the proposer.
  guest.session.proposeEvent(EventKind::RefEnabled, {12});
  net.pump();
  REQUIRE(host.events.size() == 3);
  REQUIRE(guest.events.size() == 1);
  CHECK(guest.events[0].seq == 3);
  CHECK(guest.events[0].origin == 2);
  CHECK(host.events[2].payload == std::vector<uint8_t>{12});
  CHECK(net.core->stats().snapshotsRequested == 1);
}

TEST_CASE("events committed while a guest loads are replayed to it") {
  Net net;
  Player host("Marc"), guest("Pau");
  net.connect(host, Role::Host, "token");
  net.hostEnters(host);
  host.session.proposeEvent(EventKind::QuestStage, {1});
  net.pump();

  // Hold the guest in Loading: take the snapshot, but don't report it loaded yet.
  struct Lazy final : SessionHooks {
    ClientSession* s = nullptr;
    bool ready = false;
    std::vector<EventCommit> events;
    void onSnapshotReady(std::vector<uint8_t>, uint64_t) override { ready = true; }
    void onEvent(const EventCommit& e) override { events.push_back(e); }
  };
  Lazy lazy;
  FakeLink link;
  ClientSession session(link, lazy);
  const PeerId peer = net.nextPeer++;
  net.core->onConnect(peer);
  Hello h;
  h.modVersion = kModVersion;
  h.playerId = "id-lazy";
  h.playerName = "Lazy";
  h.compat = vanilla();
  session.onConnected(h);

  auto exchange = [&] {
    for (int i = 0; i < 50; ++i) {
      while (!link.toServer.empty()) {
        net.core->onReceive(peer, link.toServer.front().ch, link.toServer.front().bytes);
        link.toServer.pop_front();
      }
      net.pump();
      net.core->tick(net.now += 10);
      auto& q = net.transport.toClient[peer];
      while (!q.empty()) {
        session.onMessage(q.front().bytes);
        q.pop_front();
      }
    }
  };
  exchange();
  REQUIRE(lazy.ready);
  CHECK(session.phase() == Phase::Loading);

  // The world moves on while the guest loads.
  host.session.proposeEvent(EventKind::DoorOpen, {2});
  host.session.proposeEvent(EventKind::DoorOpen, {3});
  net.pump();
  CHECK(lazy.events.empty());

  session.snapshotLoaded();
  exchange();
  CHECK(session.phase() == Phase::Live);
  REQUIRE(lazy.events.size() == 2);
  CHECK(lazy.events[0].seq == 2);
  CHECK(lazy.events[1].seq == 3);
  CHECK(session.gaps() == 0);
}

TEST_CASE("incompatible guests are refused with the reason") {
  Net net;
  Player host("Marc"), guest("Pau");
  net.connect(host, Role::Host, "token");
  auto noPitt = vanilla();
  noPitt.plugins.push_back({"ThePitt.esm", 3, 3});
  net.connect(guest, Role::Guest, {}, noPitt);
  CHECK(guest.session.rejected());
  CHECK(guest.rejectReason == RejectReason::Incompatible);
  CHECK(guest.rejectDetail.find("ThePitt.esm") != std::string::npos);
  CHECK(net.core->playerCount() == 1);
}

TEST_CASE("a guest who arrived before the host is checked when the host arrives") {
  Net net;
  Player guest("Pau"), host("Marc");
  auto other = vanilla();
  other.exeCrc = 99;
  net.connect(guest, Role::Guest, {}, other);
  CHECK(guest.session.phase() == Phase::Waiting);
  CHECK(guest.lastDetail.find("host") != std::string::npos);
  net.connect(host, Role::Host, "token");
  CHECK(guest.session.rejected());
  CHECK(host.left == std::vector<std::string>{"Pau"});
}

TEST_CASE("only the host's own game can host, once, at the same protocol") {
  Net net;
  Player impostor("Eve"), host("Marc"), second("Marc2"), old("Old");
  net.connect(impostor, Role::Host, "wrong");
  CHECK(impostor.rejectReason == RejectReason::BadHostToken);
  net.connect(host, Role::Host, "token");
  net.connect(second, Role::Host, "token");
  CHECK(second.rejectReason == RejectReason::HostAlreadyPresent);
  net.connect(old, Role::Guest, {}, vanilla(), kProtocolVersion + 1);
  CHECK(old.rejectReason == RejectReason::ProtocolMismatch);
}

TEST_CASE("guests wait while the host is in Vault 101") {
  Net net;
  Player host("Marc"), guest("Pau");
  net.connect(host, Role::Host, "token");
  net.hostEnters(host, true, /*acceptsGuests*/ false);
  net.connect(guest, Role::Guest);
  CHECK(guest.session.phase() == Phase::Waiting);
  CHECK(guest.lastDetail.find("Vault 101") != std::string::npos);
  net.hostEnters(host, true, true);
  CHECK(guest.session.phase() == Phase::Live);
}

TEST_CASE("without world sync guests go live at once and see each other move") {
  Net net;
  Player host("Marc"), guest("Pau");
  net.connect(host, Role::Host, "token");
  net.hostEnters(host, /*worldSync*/ false);
  net.connect(guest, Role::Guest);
  CHECK(guest.session.phase() == Phase::Live);
  CHECK_FALSE(guest.gotSnapshot);

  PlayerState s;
  s.slot = 7;  // lies are overwritten by the server
  s.pos[0] = 42;
  guest.session.sendPlayerState(s);
  net.pump();
  REQUIRE(host.states.size() == 1);
  CHECK(host.states[0].slot == 2);
  CHECK(host.states[0].pos[0] == 42);
  CHECK(guest.states.empty());  // never echoed back
}

TEST_CASE("snapshot failures retry, then tell the guest why") {
  Net net;
  Player host("Marc"), guest("Pau");
  host.abortsLeft = 3;
  net.connect(host, Role::Host, "token");
  net.hostEnters(host);
  net.connect(guest, Role::Guest);
  CHECK(guest.session.phase() == Phase::Transfer);
  net.advance(3000);
  net.advance(3000);
  CHECK(guest.session.phase() == Phase::Waiting);
  CHECK(guest.lastDetail.find("disk full") != std::string::npos);
  CHECK(net.core->stats().snapshotsRequested == 3);
}

TEST_CASE("a guest whose snapshot fell out of the log gets a fresh one") {
  Net net(/*maxLogBytes*/ 64);
  Player host("Marc");
  net.connect(host, Role::Host, "token");
  net.hostEnters(host);

  struct Slow final : SessionHooks {
    bool ready = false;
    void onSnapshotReady(std::vector<uint8_t>, uint64_t) override { ready = true; }
  } slow;
  FakeLink link;
  ClientSession session(link, slow);
  const PeerId peer = net.nextPeer++;
  net.core->onConnect(peer);
  Hello h;
  h.modVersion = kModVersion;
  h.playerId = "id-slow";
  h.playerName = "Slow";
  h.compat = vanilla();
  session.onConnected(h);
  auto exchange = [&] {
    for (int i = 0; i < 50; ++i) {
      while (!link.toServer.empty()) {
        net.core->onReceive(peer, link.toServer.front().ch, link.toServer.front().bytes);
        link.toServer.pop_front();
      }
      net.pump();
      net.core->tick(net.now += 10);
      auto& q = net.transport.toClient[peer];
      while (!q.empty()) {
        session.onMessage(q.front().bytes);
        q.pop_front();
      }
    }
  };
  exchange();
  REQUIRE(slow.ready);
  for (int i = 0; i < 10; ++i) host.session.proposeEvent(EventKind::Test, std::vector<uint8_t>(20, 1));
  net.pump();
  session.snapshotLoaded();
  exchange();
  CHECK(net.core->stats().snapshotsRequested == 2);
  CHECK(session.phase() == Phase::Loading);  // loading the fresh one now
}

TEST_CASE("containers: one holder at a time, freed when the holder leaves") {
  Net net;
  Player host("Marc"), a("Pau"), b("Laia");
  net.connect(host, Role::Host, "token");
  net.hostEnters(host, false);
  net.connect(a, Role::Guest);
  net.connect(b, Role::Guest);

  a.session.openContainer(0x55);
  net.pump();
  b.session.openContainer(0x55);
  net.pump();
  REQUIRE(a.grants.size() == 1);
  REQUIRE(b.grants.size() == 1);
  CHECK(a.grants[0].granted);
  CHECK_FALSE(b.grants[0].granted);
  CHECK(b.grants[0].holder == a.session.slot());

  b.session.closeContainer(0x55);  // not the holder: ignored
  net.pump();
  CHECK(net.core->containerHolder(0x55) == a.session.slot());

  net.drop(a);
  CHECK(net.core->containerHolder(0x55) == kNoSlot);
  CHECK(host.left == std::vector<std::string>{"Pau"});
  b.session.openContainer(0x55);
  net.pump();
  CHECK(b.grants.back().granted);
}

TEST_CASE("cell owners are announced to the players in the cell") {
  Net net;
  Player host("Marc"), guest("Pau");
  net.connect(host, Role::Host, "token");
  net.hostEnters(host, false);
  net.connect(guest, Role::Guest);
  guest.session.setCellPresence(false, {0x77});
  net.pump();
  CHECK(guest.owners[0x77] == guest.session.slot());
  host.session.setCellPresence(false, {0x77});
  net.pump();
  CHECK(host.owners[0x77] == guest.session.slot());  // sticky: the guest keeps it
  guest.session.setCellPresence(true, {0x77});      // guest opens the Pip-Boy
  net.pump();
  CHECK(host.owners[0x77] == host.session.slot());
  CHECK(guest.owners[0x77] == host.session.slot());
}

TEST_CASE("when the host leaves, the session ends for everyone") {
  Net net;
  Player host("Marc"), guest("Pau");
  net.connect(host, Role::Host, "token");
  net.hostEnters(host);
  net.connect(guest, Role::Guest);
  REQUIRE(guest.session.phase() == Phase::Live);
  net.drop(host);
  CHECK(guest.session.phase() == Phase::Ended);
  CHECK(guest.lastDetail.find("host left") != std::string::npos);
  CHECK(guest.gone);
}

TEST_CASE("the host returning to the main menu sends guests back to waiting") {
  Net net;
  Player host("Marc"), guest("Pau");
  net.connect(host, Role::Host, "token");
  net.hostEnters(host);
  net.connect(guest, Role::Guest);
  host.session.setHostStatus({false, false, true, ""});
  net.pump();
  CHECK(guest.session.phase() == Phase::Waiting);
  CHECK(guest.lastDetail.find("main menu") != std::string::npos);
  // Back in a world: the guest joins again from a fresh snapshot.
  net.hostEnters(host, true, true, "w2");
  CHECK(guest.session.phase() == Phase::Live);
  CHECK(net.core->stats().snapshotsRequested == 2);
}

TEST_CASE("combat hits go to the NPCs' authority or to their victim, never back") {
  Net net;
  Player host("Marc"), a("Pau"), b("Laia");
  net.connect(host, Role::Host, "token");
  net.hostEnters(host, false);
  net.connect(a, Role::Guest);
  net.connect(b, Role::Guest);

  // A guest's hit on a host-synced NPC reaches the host only, stamped with the guest's slot.
  CombatMsg npcHit;
  npcHit.op = CombatOp::NpcHit;
  npcHit.fromSlot = 7;  // lies are overwritten by the server
  npcHit.ref = 0x0002A3B1;
  npcHit.health = 15;
  a.session.sendCombat(npcHit);
  net.pump();
  REQUIRE(host.hits.size() == 1);
  CHECK(host.hits[0].fromSlot == a.session.slot());
  CHECK(host.hits[0].ref == 0x0002A3B1);
  CHECK(host.hits[0].health == doctest::Approx(15.0f));
  CHECK(a.hits.empty());
  CHECK(b.hits.empty());

  // The host is the authority: its own NpcHit goes nowhere.
  host.session.sendCombat(npcHit);
  net.pump();
  CHECK(host.hits.size() == 1);

  // A hit on a player goes to that player only.
  CombatMsg playerHit;
  playerHit.op = CombatOp::PlayerHit;
  playerHit.targetSlot = b.session.slot();
  playerHit.ref = 0x0002A3B1;
  playerHit.health = 8;
  host.session.sendCombat(playerHit);
  net.pump();
  REQUIRE(b.hits.size() == 1);
  CHECK(b.hits[0].fromSlot == host.session.slot());
  CHECK(b.hits[0].op == CombatOp::PlayerHit);
  CHECK(a.hits.empty());

  // Hitting yourself or nobody is dropped.
  playerHit.targetSlot = a.session.slot();
  a.session.sendCombat(playerHit);
  playerHit.targetSlot = kNoSlot;
  a.session.sendCombat(playerHit);
  net.pump();
  CHECK(a.hits.empty());
  CHECK(b.hits.size() == 1);
  CHECK(host.hits.size() == 1);
}

TEST_CASE("player appearance is relayed and cached for late joiners") {
  Net net;
  Player host("Marc"), late("Pau");
  net.connect(host, Role::Host, "token");
  net.hostEnters(host, false);

  PlayerLook look;
  look.slot = 9;  // server overwrites with sender's slot
  look.race = 0x19;
  look.equipped = {0x1CBDC};
  host.session.sendPlayerLook(look);
  net.pump();
  CHECK(host.looks.empty());  // never echoed back

  net.connect(late, Role::Guest);
  REQUIRE(late.looks.size() == 1);
  CHECK(late.looks[0].slot == host.session.slot());
  CHECK(late.looks[0].race == 0x19);
  CHECK(late.looks[0].equipped == std::vector<uint32_t>{0x1CBDC});
}

TEST_CASE("NPC dialogue: one player at a time, lines relayed, busy rejected, released on disconnect") {
  Net net;
  Player host("Marc"), a("Pau"), b("Laia");
  net.connect(host, Role::Host, "token");
  net.hostEnters(host, false);
  net.connect(a, Role::Guest);
  net.connect(b, Role::Guest);

  constexpr uint32_t kNpc = 0x00003B3D;
  a.session.sendTalk({0, TalkKind::Begin, kNpc, 0, "Lucas Simms", ""});
  net.pump();
  CHECK(net.core->talkHolder(kNpc) == a.session.slot());
  REQUIRE(host.talks.size() == 1);
  CHECK(host.talks[0].kind == TalkKind::Begin);
  CHECK(host.talks[0].slot == a.session.slot());
  CHECK(host.talks[0].npcName == "Lucas Simms");

  // Second player tries to talk to the same NPC -> Busy.
  b.session.sendTalk({0, TalkKind::Begin, kNpc, 0, "Lucas Simms", ""});
  net.pump();
  REQUIRE(b.talks.size() == 2);  // Begin from Pau, then Busy for Laia
  CHECK(b.talks[1].kind == TalkKind::Busy);
  CHECK(b.talks[1].slot == a.session.slot());
  CHECK(b.talks[1].npc == kNpc);

  // Lines from holder are relayed; lines from non-holder are ignored.
  a.session.sendTalk({0, TalkKind::Line, kNpc, 0, "", "Welcome to Megaton."});
  b.session.sendTalk({0, TalkKind::Line, kNpc, 1, "", "Spoofed"});
  net.pump();
  REQUIRE(host.talks.size() == 2);
  CHECK(host.talks[1].kind == TalkKind::Line);
  CHECK(host.talks[1].speaker == 0);
  CHECK(host.talks[1].text == "Welcome to Megaton.");

  // Holder disconnects -> lock released and End broadcast.
  net.drop(a);
  CHECK(net.core->talkHolder(kNpc) == kNoSlot);
  REQUIRE(host.talks.size() == 3);
  CHECK(host.talks[2].kind == TalkKind::End);
  CHECK(host.talks[2].npc == kNpc);

  // Now b can talk to the NPC.
  b.session.sendTalk({0, TalkKind::Begin, kNpc, 0, "Lucas Simms", ""});
  net.pump();
  CHECK(net.core->talkHolder(kNpc) == b.session.slot());
}

TEST_CASE("party system: create, invite, accept, kick, leave, leader promotion") {
  Net net;
  Player host("Host"), a("Alice"), b("Bob");
  net.connect(host, Role::Host, "token");
  net.hostEnters(host, false);
  net.connect(a, Role::Guest);
  net.connect(b, Role::Guest);

  // Inviting while solo automatically creates a party and invites the target.
  host.session.sendParty({PartyOp::Invite, 0, a.session.slot(), {}});
  net.pump();
  CHECK(host.partyMap[host.session.slot()] == host.session.slot());
  REQUIRE_FALSE(a.partyMsgs.empty());
  bool gotInvite = false;
  for (const auto& m : a.partyMsgs)
    if (m.op == PartyOp::Invite && m.fromSlot == host.session.slot()) gotInvite = true;
  CHECK(gotInvite);

  // Alice accepts -> Host and Alice are in the same party; Bob remains Solo.
  a.session.sendParty({PartyOp::Accept, 0, host.session.slot(), {}});
  net.pump();
  CHECK(host.partyMap[a.session.slot()] == host.session.slot());
  CHECK(a.partyMap[a.session.slot()] == host.session.slot());
  CHECK(b.partyMap.count(b.session.slot()) == 0);

  // Host invites Bob -> Bob accepts -> Host leaves -> Alice is promoted to party leader!
  host.session.sendParty({PartyOp::Invite, 0, b.session.slot(), {}});
  net.pump();
  b.session.sendParty({PartyOp::Accept, 0, host.session.slot(), {}});
  net.pump();
  CHECK(b.partyMap[b.session.slot()] == host.session.slot());

  host.session.sendParty({PartyOp::Leave, 0, 0, {}});
  net.pump();
  CHECK(a.partyMap.count(host.session.slot()) == 0);
  CHECK(a.partyMap[a.session.slot()] == a.session.slot());
  CHECK(a.partyMap[b.session.slot()] == a.session.slot());

  // New leader Alice kicks Bob.
  a.session.sendParty({PartyOp::Kick, 0, b.session.slot(), {}});
  net.pump();
  CHECK(a.partyMap.count(b.session.slot()) == 0);
  CHECK(b.partyMap.count(b.session.slot()) == 0);
}

TEST_CASE("the host's clock reaches every guest; a guest's is dropped") {
  Net net;
  Player host("Marc"), a("Pau"), b("Joan");
  net.connect(host, Role::Host, "token");
  net.hostEnters(host, false);
  net.connect(a, Role::Guest);
  net.connect(b, Role::Guest);
  WorldClock c;
  c.gameHour = 21.5f;
  c.weather = 0x0004A0DE;
  c.worldspace = 0x3C;
  host.session.sendWorldClock(c);
  net.pump();
  REQUIRE(a.clocks.size() == 1);
  REQUIRE(b.clocks.size() == 1);
  CHECK(a.clocks[0].gameHour == doctest::Approx(21.5f));
  CHECK(b.clocks[0].weather == 0x0004A0DE);
  CHECK(host.clocks.empty());  // never echoed back

  a.session.sendWorldClock(c);  // a guest's session does not send it
  a.link.send(Channel::State, encode(c));  // nor does the server relay one that does
  net.pump();
  CHECK(host.clocks.empty());
  CHECK(b.clocks.size() == 1);
}
