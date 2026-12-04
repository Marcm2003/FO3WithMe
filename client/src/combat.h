#pragma once
#include <cstdint>
#include <set>
#include <unordered_map>
#include <vector>

#include "fo3coop/protocol.h"

// Combat between the players' worlds, host-authoritative for the NPCs the host streams:
//  - Guest: a hit on an NPC the host steers for us is not dealt here; it goes to the host
//    (NpcHit), and the NPC's health comes back in the host's NPC stream.
//  - Host: one of our NPCs hitting a remote player's puppet sends that player the hit
//    (PlayerHit, with the NPC's ref), and the puppet takes nothing.
//  - PvP: with PvP on for both players, hitting a puppet sends its player the hit (PlayerHit,
//    ref 0). Otherwise puppets never take damage.
// The filter runs inside the game's damage function, possibly on a worker thread: it reads the
// View under a lock and queues messages; the main thread drains them every frame.
namespace combat {

struct View {
  bool active = false;
  bool isHost = false;
  uint8_t mySlot = fo3coop::kNoSlot;
  bool myPvp = false;
  std::unordered_map<uint32_t, uint8_t> puppetSlots;  // puppet ref id -> remote player's slot
  std::set<uint8_t> pvpSlots;                         // remote players with PvP on
  std::set<uint32_t> steered;                         // guest: NPCs the host drives for us
  std::set<uint32_t> authoritative;                   // host: NPCs we stream to the guests
};

// Hooks Actor::DamageHealthAndFatigue. Once, at plugin start.
bool install();

// Main thread, every frame (or whenever the inputs change).
void setView(View view);

// Hits to send, in order. Main thread.
std::vector<fo3coop::CombatMsg> takeOutgoing();

// Host: who last hit each streamed NPC (for the kill credit in the NPC stream).
void noteAttacker(uint32_t npcRef, uint8_t slot);
uint8_t lastAttacker(uint32_t npcRef);
void forgetAttackers();

}  // namespace combat
