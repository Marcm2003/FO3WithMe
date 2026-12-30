#include <doctest/doctest.h>

#include <limits>

#include "fo3coop/compat.h"
#include "fo3coop/crc32.h"
#include "fo3coop/protocol.h"

using namespace fo3coop;

TEST_CASE("crc32 matches the reference value") {
  const char* s = "123456789";
  CHECK(crc32(s, 9) == 0xCBF43926u);
  // Continuing a running CRC equals one pass.
  CHECK(crc32(s + 4, 5, crc32(s, 4)) == 0xCBF43926u);
}

TEST_CASE("byte reader refuses truncated, oversized and non-finite fields") {
  ByteWriter w;
  w.u16(5);
  w.raw("abc", 3);  // says 5 bytes, has 3
  ByteReader r(w.data());
  std::string s;
  CHECK_FALSE(r.str(s, 100));
  CHECK_FALSE(r.ok());

  ByteWriter w2;
  w2.str("toolong");
  ByteReader r2(w2.data());
  CHECK_FALSE(r2.str(s, 3));

  ByteWriter w3;
  w3.f32(std::numeric_limits<float>::quiet_NaN());
  ByteReader r3(w3.data());
  float f = 0;
  CHECK_FALSE(r3.f32(f));

  ByteWriter w4;
  w4.u8(2);  // not a bool
  ByteReader r4(w4.data());
  bool b = false;
  CHECK_FALSE(r4.boolean(b));
}

TEST_CASE("every message survives a round trip") {
  Hello h;
  h.modVersion = "0.1.0";
  h.role = Role::Host;
  h.hostToken = "secret";
  h.playerId = "player-42";
  h.playerName = "Marc";
  h.compat.exeCrc = 1;
  h.compat.exeSize = 2;
  h.compat.foseVersion = kFoseMinVersion;
  h.compat.plugins = {{"Fallout3.esm", 10, 20}, {"Zeta.esm", 30, 40}};
  Hello h2;
  REQUIRE(decode(encode(h), h2));
  CHECK(h2.playerName == "Marc");
  CHECK(h2.role == Role::Host);
  CHECK(h2.compat.plugins.size() == 2);
  CHECK(h2.compat.plugins[1].name == "Zeta.esm");
  CHECK(compatDiff(h.compat, h2.compat).empty());

  PlayerState s;
  s.slot = 3;
  s.timeMs = 77;
  s.cell = 0xABCDEF;
  s.pos[0] = 1.5f;
  s.pos[2] = -9.25f;
  s.rotZ = 3.14f;
  s.moveFlags = 0x1234;
  s.health = 200;
  PlayerState s2;
  REQUIRE(decode(encode(s), s2));
  CHECK(s2.pos[2] == -9.25f);
  CHECK(s2.moveFlags == 0x1234);

  EventCommit e{99, 2, 5, {1, 2, 3}};
  EventCommit e2;
  REQUIRE(decode(encode(e), e2));
  CHECK(e2.seq == 99);
  CHECK(e2.payload == std::vector<uint8_t>{1, 2, 3});

  CellPresence c{true, {1, 2, 3}};
  CellPresence c2;
  REQUIRE(decode(encode(c), c2));
  CHECK(c2.paused);
  CHECK(c2.cells.size() == 3);

  PlayerLook look;
  look.slot = 2;
  look.female = true;
  look.race = 0x00000019;
  look.hair = 0x00022E4E;
  look.eyes = 0x00004252;
  look.hairColor = 0xFF332211;
  look.hairLength = 0.75f;
  look.height = 1.02f;
  look.weight = 48.5f;
  look.scale = 0.85f;
  look.headParts = {0x00027F9D};
  look.faceGeometry = {0.1f, -0.2f, 0.3f};
  look.faceAsymmetry = {0.05f};
  look.faceTexture = {0.5f, 0.25f};
  look.equipped = {0x0001CBDC, 0x0000434F};
  look.pillColor = 0x0041DCFF;
  PlayerLook look2;
  REQUIRE(decode(encode(look), look2));
  CHECK(look2 == look);
  CHECK(look2.pillColor == 0x0041DCFF);

  Talk t;
  t.slot = 1;
  t.kind = TalkKind::Line;
  t.npc = 0x00003B3D;
  t.speaker = 1;
  t.npcName = "Lucas Simms";
  t.text = "Tell me about Megaton.";
  Talk t2;
  REQUIRE(decode(encode(t), t2));
  CHECK(t2.kind == TalkKind::Line);
  CHECK(t2.npc == 0x00003B3D);
  CHECK(t2.speaker == 1);
  CHECK(t2.npcName == "Lucas Simms");
  CHECK(t2.text == "Tell me about Megaton.");

  QuestStageEvent qs{0x00014E96, 20};
  QuestStageEvent qs2;
  REQUIRE(QuestStageEvent::decode(qs.encode(), qs2));
  CHECK(qs2.questId == 0x00014E96);
  CHECK(qs2.stage == 20);

  QuestObjectiveEvent qo{0x00014E96, 10, QuestObjectiveOp::Completed, true};
  QuestObjectiveEvent qo2;
  REQUIRE(QuestObjectiveEvent::decode(qo.encode(), qo2));
  CHECK(qo2.questId == 0x00014E96);
  CHECK(qo2.index == 10);
  CHECK(qo2.op == QuestObjectiveOp::Completed);
  CHECK(qo2.value);

  ActorDeadEvent ad{0x00004E6Fu, 2};
  ActorDeadEvent ad2;
  REQUIRE(ActorDeadEvent::decode(ad.encode(), ad2));
  CHECK(ad2.refId == 0x00004E6Fu);
  CHECK(ad2.killer == 2);
  CHECK_FALSE(ad2.hasPlace);
  CHECK_FALSE(ActorDeadEvent::decode({1, 2, 3, 4}, ad2));        // short
  CHECK_FALSE(ActorDeadEvent::decode({1, 2, 3, 4, 5, 6}, ad2));  // not a place flag
  CHECK_FALSE(ActorDeadEvent::decode({1, 2, 3, 4, 5, 0, 7}, ad2));  // trailing bytes

  ActorDeadEvent fell{0x000B0732u, 1};
  fell.hasPlace = true;
  fell.place.worldspace = 0x0000003Cu;
  fell.place.cell = 0x00001243u;
  fell.place.pos[0] = -4339.5f;
  fell.place.pos[2] = 12128.0f;
  fell.place.rot[2] = 1.5f;
  ActorDeadEvent fell2;
  REQUIRE(ActorDeadEvent::decode(fell.encode(), fell2));
  CHECK(fell2.hasPlace);
  CHECK(fell2.place.worldspace == 0x0000003Cu);
  CHECK(fell2.place.cell == 0x00001243u);
  CHECK(fell2.place.pos[0] == -4339.5f);
  CHECK(fell2.place.pos[2] == 12128.0f);
  CHECK(fell2.place.rot[2] == 1.5f);
  auto cut = fell.encode();
  cut.pop_back();
  CHECK_FALSE(ActorDeadEvent::decode(cut, fell2));

  DoorOpenEvent door{0x0002A1B3u, true};
  DoorOpenEvent door2;
  REQUIRE(DoorOpenEvent::decode(door.encode(), door2));
  CHECK(door2.refId == 0x0002A1B3u);
  CHECK(door2.open);
  REQUIRE(DoorOpenEvent::decode(DoorOpenEvent{0x0002A1B3u, false}.encode(), door2));
  CHECK_FALSE(door2.open);
  CHECK_FALSE(DoorOpenEvent::decode({1, 2, 3, 4}, door2));           // short
  CHECK_FALSE(DoorOpenEvent::decode({1, 2, 3, 4, 2}, door2));        // neither open nor closed
  CHECK_FALSE(DoorOpenEvent::decode({1, 2, 3, 4, 1, 0}, door2));     // trailing bytes

  LockEvent lock{0x0001F0E3u};
  LockEvent lock2;
  REQUIRE(LockEvent::decode(lock.encode(), lock2));
  CHECK(lock2.refId == 0x0001F0E3u);
  CHECK_FALSE(LockEvent::decode({1, 2, 3}, lock2));                 // short
  CHECK_FALSE(LockEvent::decode({1, 2, 3, 4, 0}, lock2));           // trailing bytes

  LeveledPickEvent pick{0x0006C48Eu, 0x0001D8D8u};
  LeveledPickEvent pick2;
  REQUIRE(LeveledPickEvent::decode(pick.encode(), pick2));
  CHECK(pick2.refId == 0x0006C48Eu);
  CHECK(pick2.pick == 0x0001D8D8u);
  CHECK_FALSE(LeveledPickEvent::decode({1, 2, 3, 4, 5, 6, 7}, pick2));        // short
  CHECK_FALSE(LeveledPickEvent::decode({1, 2, 3, 4, 5, 6, 7, 8, 9}, pick2));  // trailing bytes

  PropRestEvent prop;
  prop.refId = 0x0001D0DDu;  // Tire01
  prop.place.cell = 0x0000A1B2u;
  prop.place.worldspace = 0x0000003Cu;
  prop.place.pos[0] = 1024.5f;
  prop.place.pos[1] = -2048.25f;
  prop.place.pos[2] = 7.0f;
  prop.place.rot[0] = 1.5f;
  prop.place.rot[2] = -3.0f;
  PropRestEvent prop2;
  const auto propBytes = prop.encode();
  CHECK(propBytes.size() == 36);
  REQUIRE(PropRestEvent::decode(propBytes, prop2));
  CHECK(prop2.refId == 0x0001D0DDu);
  CHECK(prop2.place.cell == 0x0000A1B2u);
  CHECK(prop2.place.worldspace == 0x0000003Cu);
  CHECK(prop2.place.pos[1] == -2048.25f);
  CHECK(prop2.place.rot[0] == 1.5f);
  CHECK(prop2.place.rot[2] == -3.0f);
  CHECK_FALSE(PropRestEvent::decode({propBytes.begin(), propBytes.end() - 1}, prop2));  // short
  auto longer = propBytes;
  longer.push_back(0);
  CHECK_FALSE(PropRestEvent::decode(longer, prop2));  // trailing bytes
  auto nan = propBytes;
  nan[12] = 0x00; nan[13] = 0x00; nan[14] = 0xC0; nan[15] = 0x7F;  // pos[0] = NaN
  CHECK_FALSE(PropRestEvent::decode(nan, prop2));

  NpcBatch nb;
  nb.timeMs = 12345;
  nb.worldspace = 0;
  nb.cell = 0x0001EA54;
  nb.npcs.push_back(NpcPose{0x00019FD9, {10.5f, -20.25f, 3.0f}, -0.15f, 1.57f, move::kForward | move::kRunning, 1, 0});
  NpcPose raider{0x0002A3B1, {1, 2, 3}, 0, 0, 0, 1, npcflag::kDead | npcflag::kInCombat, 0, 2};
  nb.npcs.push_back(raider);
  NpcPose gunner;
  gunner.refId = 0x0003BEEF;
  gunner.weaponAction = 32;  // AttackRight
  gunner.weaponActionSeq = 7;
  gunner.limbs[4] = 0;  // left leg crippled
  gunner.limbs[0] = 128;
  nb.npcs.push_back(gunner);
  NpcBatch nb2;
  REQUIRE(decode(encode(nb), nb2));
  CHECK(nb2.timeMs == 12345);
  CHECK(nb2.cell == 0x0001EA54);
  REQUIRE(nb2.npcs.size() == 3);
  CHECK(nb2.npcs[0].refId == 0x00019FD9);
  CHECK(nb2.npcs[0].rotX == doctest::Approx(-0.15f));
  CHECK(nb2.npcs[0].moveFlags == (move::kForward | move::kRunning));
  CHECK(nb2.npcs[0].weaponState == 1);
  CHECK(nb2.npcs[0].health == kFullHealth);  // default: alive and unhurt
  CHECK(nb2.npcs[0].killer == kNoSlot);
  CHECK(nb2.npcs[1].flags == (npcflag::kDead | npcflag::kInCombat));
  CHECK(nb2.npcs[1].health == 0);
  CHECK(nb2.npcs[1].killer == 2);
  CHECK(nb2.npcs[0].weaponAction == kNoWeaponAction);  // default: nothing started yet
  CHECK(nb2.npcs[0].limbs[6] == 255);                  // default: every limb whole
  CHECK(nb2.npcs[2].weaponAction == 32);
  CHECK(nb2.npcs[2].weaponActionSeq == 7);
  CHECK(nb2.npcs[2].limbs[0] == 128);
  CHECK(nb2.npcs[2].limbs[4] == 0);
  CHECK(nb2.npcs[2].limbs[5] == 255);

  PlayerState ps;
  ps.health = 128;
  ps.flags = pstate::kPvp;
  ps.weaponAction = 142;  // ReloadA
  ps.weaponActionSeq = 255;
  PlayerState ps2;
  REQUIRE(decode(encode(ps), ps2));
  CHECK(ps2.health == 128);
  CHECK(ps2.flags == pstate::kPvp);
  CHECK(ps2.weaponAction == 142);
  CHECK(ps2.weaponActionSeq == 255);
  CHECK(PlayerState{}.weaponAction == kNoWeaponAction);

  CombatMsg cm;
  cm.op = CombatOp::PlayerHit;
  cm.fromSlot = 1;
  cm.targetSlot = 3;
  cm.ref = 0x0002A3B1;
  cm.health = 12.5f;
  cm.fatigue = 4.0f;
  CombatMsg cm2;
  REQUIRE(decode(encode(cm), cm2));
  CHECK(cm2.op == CombatOp::PlayerHit);
  CHECK(cm2.fromSlot == 1);
  CHECK(cm2.targetSlot == 3);
  CHECK(cm2.ref == 0x0002A3B1);
  CHECK(cm2.health == doctest::Approx(12.5f));
  CHECK(cm2.fatigue == doctest::Approx(4.0f));
  CHECK(cm2.limb == kNoLimb);
  CHECK(cm2.flags == 0);

  CombatMsg limbHit;
  limbHit.op = CombatOp::NpcHit;
  limbHit.ref = 0x0003BEEF;
  limbHit.limb = 5;
  limbHit.limbDamage = 0.25f;
  limbHit.flags = hitflag::kCompanion;
  CombatMsg limbHit2;
  REQUIRE(decode(encode(limbHit), limbHit2));
  CHECK(limbHit2.limb == 5);
  CHECK(limbHit2.limbDamage == doctest::Approx(0.25f));
  CHECK(limbHit2.flags == hitflag::kCompanion);
  CHECK(limbHit2.health == 0.0f);

  InteractMsg im;
  im.op = InteractOp::TradeOffer;
  im.fromSlot = 1;
  im.targetSlot = 2;
  im.tradeId = 42;
  im.caps = -75;
  im.giveItems = {{0x00015169, 3}};
  im.takeItems = {{0x00004333, 1}, {0x0002937E, 24}};
  InteractMsg im2;
  REQUIRE(decode(encode(im), im2));
  CHECK(im2.op == InteractOp::TradeOffer);
  CHECK(im2.fromSlot == 1);
  CHECK(im2.targetSlot == 2);
  CHECK(im2.tradeId == 42);
  CHECK(im2.caps == -75);
  CHECK(im2.giveItems == im.giveItems);
  CHECK(im2.takeItems == im.takeItems);

  PartyMsg pm;
  pm.op = PartyOp::Sync;
  pm.fromSlot = 1;
  pm.targetSlot = 2;
  pm.members = {{1, 1}, {2, 1}, {3, 3}};
  PartyMsg pm2;
  REQUIRE(decode(encode(pm), pm2));
  CHECK(pm2.op == PartyOp::Sync);
  CHECK(pm2.fromSlot == 1);
  CHECK(pm2.targetSlot == 2);
  REQUIRE(pm2.members.size() == 3);
  CHECK(pm2.members[1].slot == 2);
  CHECK(pm2.members[1].partyId == 1);
}

TEST_CASE("prop motion: poses survive, rides the state channel, and refuses too many") {
  PropMotion pm;
  pm.slot = 2;
  pm.timeMs = 987654;
  pm.worldspace = 0x3C;
  pm.cell = 0x1243;
  pm.props.push_back(PropPose{0x0001D0DD, {-651.5f, -2188.0f, 11780.25f}, {0.1f, -1.2f, 3.0f}});
  pm.props.push_back(PropPose{0x000CAF5A, {1, 2, 3}, {0, 0, 0}});
  PropMotion pm2;
  REQUIRE(decode(encode(pm), pm2));
  CHECK(pm2.slot == 2);
  CHECK(pm2.timeMs == 987654);
  CHECK(pm2.worldspace == 0x3C);
  CHECK(pm2.cell == 0x1243);
  REQUIRE(pm2.props.size() == 2);
  CHECK(pm2.props[0].refId == 0x0001D0DD);
  CHECK(pm2.props[0].pos[2] == doctest::Approx(11780.25f));
  CHECK(pm2.props[0].rot[1] == doctest::Approx(-1.2f));
  CHECK(pm2.props[1].refId == 0x000CAF5A);
  CHECK(channelOf(Msg::PropMotion) == Channel::State);

  // Over the cap the sender drops the rest; a list that says more is refused.
  for (uint32_t i = 0; i < kMaxPropMotion + 4; ++i) pm.props.push_back(PropPose{0x00100000u + i});
  REQUIRE(decode(encode(pm), pm2));
  CHECK(pm2.props.size() == kMaxPropMotion);
  ByteWriter w;
  w.u8(static_cast<uint8_t>(Msg::PropMotion));
  w.u8(1);
  w.u32(0);
  w.u32(0x3C);
  w.u32(0);
  w.u8(static_cast<uint8_t>(kMaxPropMotion + 1));
  for (size_t i = 0; i <= kMaxPropMotion; ++i) {
    w.u32(static_cast<uint32_t>(0x00100000u + i));
    for (int k = 0; k < 6; ++k) w.f32(0.0f);
  }
  CHECK_FALSE(decode(w.data(), pm2));
}

TEST_CASE("world clock: the host's hour and sky survive, ride the state channel, and refuse nonsense") {
  WorldClock c;
  c.gameHour = 13.75f;
  c.daysPassed = 42.5f;
  c.timeScale = 30.0f;
  c.worldspace = 0x3C;
  c.weather = 0x0004A0DE;
  WorldClock c2;
  REQUIRE(decode(encode(c), c2));
  CHECK(c2.gameHour == doctest::Approx(13.75f));
  CHECK(c2.daysPassed == doctest::Approx(42.5f));
  CHECK(c2.timeScale == doctest::Approx(30.0f));
  CHECK(c2.worldspace == 0x3C);
  CHECK(c2.weather == 0x0004A0DE);
  CHECK(channelOf(Msg::WorldClock) == Channel::State);

  WorldClock bad = c;
  bad.gameHour = 25.0f;
  CHECK_FALSE(decode(encode(bad), c2));
  bad = c;
  bad.gameHour = -1.0f;
  CHECK_FALSE(decode(encode(bad), c2));
  bad = c;
  bad.daysPassed = -3.0f;
  CHECK_FALSE(decode(encode(bad), c2));
  bad = c;
  bad.timeScale = 1e6f;
  CHECK_FALSE(decode(encode(bad), c2));
  bad = c;
  bad.gameHour = std::numeric_limits<float>::quiet_NaN();
  CHECK_FALSE(decode(encode(bad), c2));
}

TEST_CASE("combat hits refuse negative, huge and unknown damage") {
  CombatMsg out;
  CombatMsg bad;
  bad.health = -1.0f;
  CHECK_FALSE(decode(encode(bad), out));
  bad.health = kMaxHitDamage * 2;
  CHECK_FALSE(decode(encode(bad), out));
  bad.health = 1.0f;
  bad.fatigue = -0.5f;
  CHECK_FALSE(decode(encode(bad), out));

  auto bytes = encode(CombatMsg{});
  bytes[1] = 2;  // no such CombatOp
  CHECK_FALSE(decode(bytes, out));

  CombatMsg limb;
  limb.limb = static_cast<uint8_t>(kLimbCount);  // no such limb
  limb.limbDamage = 0.5f;
  CHECK_FALSE(decode(encode(limb), out));
  limb.limb = 2;
  limb.limbDamage = 1.5f;  // more than the whole limb
  CHECK_FALSE(decode(encode(limb), out));
  limb.limbDamage = -0.1f;
  CHECK_FALSE(decode(encode(limb), out));
  limb.limbDamage = 1.0f;
  CHECK(decode(encode(limb), out));
}

TEST_CASE("decode refuses the wrong type and trailing bytes") {
  auto bytes = encode(Loaded{5});
  CatchUpDone wrong;
  CHECK_FALSE(decode(bytes, wrong));
  bytes.push_back(0);
  Loaded l;
  CHECK_FALSE(decode(bytes, l));
}

TEST_CASE("decode refuses oversize collections") {
  ByteWriter w;
  w.u8(static_cast<uint8_t>(Msg::CellPresence));
  w.boolean(false);
  w.u8(static_cast<uint8_t>(kMaxCells + 1));
  for (size_t i = 0; i <= kMaxCells; ++i) w.u32(static_cast<uint32_t>(i));
  CellPresence c;
  CHECK_FALSE(decode(w.data(), c));
}

TEST_CASE("compatibility differences are named") {
  CompatProfile host;
  host.exeCrc = 1;
  host.exeSize = 1;
  host.foseVersion = kFoseMinVersion;
  host.plugins = {{"Fallout3.esm", 1, 1}, {"Anchorage.esm", 1, 1}, {"ThePitt.esm", 1, 1}, {"Mod.esp", 1, 1}};

  CompatProfile missing = host;
  missing.plugins.erase(missing.plugins.begin() + 2);
  auto d = compatDiff(host, missing);
  REQUIRE(d.size() == 1);
  CHECK(d[0].find("ThePitt.esm") != std::string::npos);

  CompatProfile changed = host;
  changed.plugins[3].crc = 2;
  d = compatDiff(host, changed);
  REQUIRE(d.size() == 1);
  CHECK(d[0].find("Mod.esp") != std::string::npos);

  // Official masters in another language (or cleaned) differ byte for byte but share their
  // records: still compatible. Missing one, or another load order, still is not.
  CompatProfile spanish = host;
  spanish.plugins[0] = {"FALLOUT3.ESM", 7, 7};
  spanish.plugins[1].size = 2;
  CHECK(compatDiff(host, spanish).empty());
  CHECK(isOfficialMaster("brokensteel.esm"));
  CHECK_FALSE(isOfficialMaster("Mod.esp"));

  CompatProfile reordered = host;
  std::swap(reordered.plugins[1], reordered.plugins[2]);
  d = compatDiff(host, reordered);
  REQUIRE(d.size() == 1);
  CHECK(d[0].find("load order") != std::string::npos);

  CompatProfile exe = host;
  exe.exeCrc = 9;
  CHECK(compatDiff(host, exe).size() == 1);

  // Plugin names compare case-insensitively, like Windows.
  CompatProfile cased = host;
  cased.plugins[0].name = "FALLOUT3.ESM";
  CHECK(compatDiff(host, cased).empty());
}
