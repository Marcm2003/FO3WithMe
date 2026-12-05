#include "combat.h"

#include <windows.h>

#include <mutex>

#include "game.h"

using namespace fo3coop;

namespace combat {
namespace {

constexpr size_t kMaxQueued = 256;
constexpr uint64_t kSenseIntervalMs = 100;
constexpr uint64_t kLimbWindowMs = 800;     // a crippled limb shows up right after its hit
constexpr uint64_t kEffectWindowMs = 15000;  // burning and poison keep hurting for a while

std::mutex gMu;  // never held while calling into the game: a hit could re-enter the filter
View gView;
std::vector<CombatMsg> gOutgoing;
std::unordered_map<uint32_t, uint8_t> gLastAttacker;

// The last hit we sent each remote player through their puppet: what explains what the puppet
// shows afterwards.
struct SentHit {
  uint64_t at = 0;
  uint32_t ref = 0;  // the attacking NPC, 0 for us (PvP)
};
std::unordered_map<uint8_t, SentHit> gSentHits;
uint64_t gLastSense = 0;

float clampDamage(float v) {
  if (!(v > 0.0f)) return 0.0f;
  return v > kMaxHitDamage ? kMaxHitDamage : v;
}

void queue(CombatOp op, uint8_t from, uint8_t target, uint32_t ref, float health, float fatigue, uint8_t flags = 0) {
  if (gOutgoing.size() >= kMaxQueued) return;
  CombatMsg m;
  m.op = op;
  m.fromSlot = from;
  m.targetSlot = target;
  m.ref = ref;
  m.health = health;
  m.fatigue = fatigue;
  m.flags = flags;
  gOutgoing.push_back(m);
  if (op == CombatOp::PlayerHit) gSentHits[target] = SentHit{GetTickCount64(), ref};
}

// Called by the game for every hit, before any damage. False drops the hit.
bool filter(void* victim, void* attacker, float health, float fatigue) {
  std::lock_guard<std::mutex> lock(gMu);
  const View& v = gView;
  if (!v.active) return true;
  const uint32_t victimId = game::refIdOf(victim);
  const uint32_t attackerId = attacker ? game::refIdOf(attacker) : 0;
  void* const me = game::playerRef();
  const bool attackerIsMe = attacker != nullptr && attacker == me;
  const float h = clampDamage(health);
  const float f = clampDamage(fatigue);

  // Puppets never deal damage: whatever they seem to hit is only a picture of the other world.
  if (attackerId && v.puppetSlots.count(attackerId)) return false;

  // A hit on a puppet becomes a hit on its player, or nothing.
  if (const auto it = v.puppetSlots.find(victimId); it != v.puppetSlots.end()) {
    const uint8_t slot = it->second;
    if (h <= 0.0f && f <= 0.0f) return false;
    if (attackerIsMe) {
      if (v.myPvp && v.pvpSlots.count(slot)) queue(CombatOp::PlayerHit, v.mySlot, slot, 0, h, f);
    } else if (v.isHost && attackerId && v.authoritative.count(attackerId)) {
      queue(CombatOp::PlayerHit, v.mySlot, slot, attackerId, h, f);
    }
    return false;
  }

  if (!v.isHost) {
    // The NPCs the host steers for us fight in the host's world: their hits on us come from there.
    if (victim == me) return !(attackerId && v.steered.count(attackerId));
    // Their health is the host's too: our hits go there, and come back in the NPC stream. So do
    // our companions' (they are ours: the host has no Dogmeat of ours), with no kill credit.
    if (v.steered.count(victimId)) {
      if (h > 0.0f || f > 0.0f) {
        if (attackerIsMe)
          queue(CombatOp::NpcHit, v.mySlot, kNoSlot, victimId, h, f);
        else if (attacker && !v.steered.count(attackerId) && game::isPlayerTeammate(attacker))
          queue(CombatOp::NpcHit, v.mySlot, kNoSlot, victimId, h, f, hitflag::kCompanion);
      }
      return false;
    }
    return true;
  }

  // Host: who hit a streamed NPC last gets the kill (a companion's or another NPC's hit: nobody).
  if (v.authoritative.count(victimId)) gLastAttacker[victimId] = attackerIsMe ? v.mySlot : kNoSlot;
  return true;
}

}  // namespace

bool install() { return game::installCombatHooks(&filter); }

void setView(View view) {
  std::lock_guard<std::mutex> lock(gMu);
  gView = std::move(view);
  if (!gView.active) gOutgoing.clear();
}

std::vector<CombatMsg> takeOutgoing() {
  std::lock_guard<std::mutex> lock(gMu);
  std::vector<CombatMsg> out;
  out.swap(gOutgoing);
  return out;
}

void queueHit(const CombatMsg& m) {
  std::lock_guard<std::mutex> lock(gMu);
  if (!gView.active || gOutgoing.size() >= kMaxQueued) return;
  gOutgoing.push_back(m);
}

void sensePuppets(uint64_t nowMs) {
  if (nowMs - gLastSense < kSenseIntervalMs) return;
  gLastSense = nowMs;
  std::unordered_map<uint32_t, uint8_t> puppets;
  std::unordered_map<uint8_t, SentHit> sent;
  uint8_t mySlot = kNoSlot;
  {
    std::lock_guard<std::mutex> lock(gMu);
    if (!gView.active) return;
    puppets = gView.puppetSlots;
    sent = gSentHits;
    mySlot = gView.mySlot;
  }
  // The game is called with the lock released: restoring a puppet must not deadlock the filter.
  std::vector<CombatMsg> found;
  for (const auto& [refId, slot] : puppets) {
    void* ref = game::findRef(refId);
    if (!ref || game::isActorDead(ref)) continue;
    float limbs[kLimbCount];
    float cur = 0, max = 0;
    if (!game::readLimbs(ref, limbs) || !game::actorHealthPoints(ref, cur, max)) continue;
    bool hurt = cur < max - 0.5f;
    for (float l : limbs) hurt = hurt || l < 0.995f;
    if (!hurt) continue;
    const auto it = sent.find(slot);
    const uint64_t since = it == sent.end() ? UINT64_MAX : nowMs - it->second.at;
    const uint32_t attacker = it == sent.end() ? 0 : it->second.ref;
    if (since <= kLimbWindowMs) {
      for (uint8_t i = 0; i < kLimbCount; ++i) {
        if (limbs[i] >= 0.995f) continue;
        CombatMsg m;
        m.op = CombatOp::PlayerHit;
        m.fromSlot = mySlot;
        m.targetSlot = slot;
        m.ref = attacker;
        m.limb = i;
        m.limbDamage = 1.0f - limbs[i];
        found.push_back(m);
      }
    }
    if (since <= kEffectWindowMs && cur < max - 0.5f) {
      CombatMsg m;
      m.op = CombatOp::PlayerHit;
      m.fromSlot = mySlot;
      m.targetSlot = slot;
      m.ref = attacker;
      m.health = clampDamage(max - cur);
      found.push_back(m);
    }
    game::restoreActor(ref);  // a puppet only shows its player; it keeps no wounds of its own
  }
  if (found.empty()) return;
  std::lock_guard<std::mutex> lock(gMu);
  for (const auto& m : found)
    if (gOutgoing.size() < kMaxQueued) gOutgoing.push_back(m);
}

void noteAttacker(uint32_t npcRef, uint8_t slot) {
  std::lock_guard<std::mutex> lock(gMu);
  gLastAttacker[npcRef] = slot;
}

uint8_t lastAttacker(uint32_t npcRef) {
  std::lock_guard<std::mutex> lock(gMu);
  const auto it = gLastAttacker.find(npcRef);
  return it == gLastAttacker.end() ? kNoSlot : it->second;
}

void forgetAttackers() {
  std::lock_guard<std::mutex> lock(gMu);
  gLastAttacker.clear();
  gSentHits.clear();
}

}  // namespace combat
