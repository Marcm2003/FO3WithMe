#include "combat.h"

#include <mutex>

#include "game.h"

using namespace fo3coop;

namespace combat {
namespace {

constexpr size_t kMaxQueued = 256;

std::mutex gMu;  // never held while calling into the game: a hit could re-enter the filter
View gView;
std::vector<CombatMsg> gOutgoing;
std::unordered_map<uint32_t, uint8_t> gLastAttacker;

float clampDamage(float v) {
  if (!(v > 0.0f)) return 0.0f;
  return v > kMaxHitDamage ? kMaxHitDamage : v;
}

void queue(CombatOp op, uint8_t from, uint8_t target, uint32_t ref, float health, float fatigue) {
  if (gOutgoing.size() >= kMaxQueued) return;
  CombatMsg m;
  m.op = op;
  m.fromSlot = from;
  m.targetSlot = target;
  m.ref = ref;
  m.health = health;
  m.fatigue = fatigue;
  gOutgoing.push_back(m);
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
    // Their health is the host's too: our hits go there, and come back in the NPC stream.
    if (v.steered.count(victimId)) {
      if (attackerIsMe && (h > 0.0f || f > 0.0f)) queue(CombatOp::NpcHit, v.mySlot, kNoSlot, victimId, h, f);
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
}

}  // namespace combat
