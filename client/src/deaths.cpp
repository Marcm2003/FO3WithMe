#include "deaths.h"

#include <cmath>

#include "combat.h"
#include "fo3coop/log.h"
#include "game.h"

using namespace fo3coop;

namespace {

// A corpse is announced within this long of falling; an announced death happens here on the next
// frame.
constexpr uint64_t kScanIntervalMs = 100;
constexpr uint64_t kRetryMs = 1000;
constexpr uint8_t kMaxTries = 3;
constexpr size_t kScanMax = 512;
// A copy this close to where the corpse fell elsewhere is left where it is.
constexpr float kMoveUnits = 64.0f;
// Dragged corpses: how often the bodies are compared with their references, how far apart counts,
// and how many lines the log gets.
constexpr uint64_t kCorpseWatchMs = 2000;
constexpr float kCorpseApartUnits = 150.0f;
constexpr uint32_t kMaxCorpseLogs = 40;

float distance(const float* a, const float* b) {
  const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
  return std::sqrt(dx * dx + dy * dy + dz * dz);
}

bool samePlace(const game::RefState& here, const PropPlace& there) {
  if (here.worldspaceId != there.worldspace) return false;
  return here.worldspaceId != 0 || here.cellId == there.cell;  // outside, the cell does not matter
}

}  // namespace

void SharedDeaths::frame(uint64_t nowMs, bool active, uint8_t mySlot, uint32_t localDialogNpc, const PuppetRefFn& puppetRefOf,
                         const ProposeFn& propose) {
  if (!active) return;
  if (nowMs - lastScanAt_ >= kScanIntervalMs) {
    lastScanAt_ = nowMs;
    scan(nowMs, propose);
  }
  if (!tracker_.pending().empty()) enforce(nowMs, mySlot, localDialogNpc, puppetRefOf);
}

void SharedDeaths::scan(uint64_t nowMs, const ProposeFn& propose) {
  static uint32_t dead[kScanMax];  // main thread only
  const size_t found = game::readCellDead(dead, kScanMax);
  if (nowMs - lastCorpseWatchAt_ >= kCorpseWatchMs) {
    lastCorpseWatchAt_ = nowMs;
    watchCorpses(dead, found);
  }
  for (size_t i = 0; i < found; ++i) {
    if (!tracker_.observeDead(dead[i])) continue;
    // The host knows who landed the last hit on the NPCs it drives; elsewhere nobody is credited.
    ActorDeadEvent ev{dead[i], combat::lastAttacker(dead[i])};
    game::RefState st;
    if (void* ref = game::findRef(dead[i]); ref && game::readRef(ref, st)) {
      ev.hasPlace = true;
      ev.place.cell = st.cellId;
      ev.place.worldspace = st.worldspaceId;
      for (int k = 0; k < 3; ++k) ev.place.pos[k] = st.pos[k];
      ev.place.rot[0] = st.rotX;
      ev.place.rot[2] = st.rotZ;
    }
    LOG_INFO("deaths: %08X is dead here (killer: slot %u) at (%.0f, %.0f, %.0f): announcing it", dead[i], ev.killer, ev.place.pos[0],
             ev.place.pos[1], ev.place.pos[2]);
    if (propose) propose(EventKind::ActorDead, ev.encode());
  }
}

// Before dragged corpses can be shared like props: does a body's reference follow the body when
// someone drags it, or stay where it fell? Logs a corpse whose body (its head bone) is away from
// its reference, each time the body has moved again.
void SharedDeaths::watchCorpses(const uint32_t* dead, size_t count) {
  if (corpseLogs_ >= kMaxCorpseLogs) return;
  for (size_t i = 0; i < count && corpseLogs_ < kMaxCorpseLogs; ++i) {
    void* ref = game::findRef(dead[i]);
    game::RefState st;
    float body[3];
    if (!ref || !game::readRef(ref, st) || !st.loaded || !game::readRefHeadPos(ref, body)) continue;
    if (distance(body, st.pos) < kCorpseApartUnits) continue;
    const auto it = corpseLogged_.find(dead[i]);
    if (it != corpseLogged_.end() && distance(body, it->second.data()) < kMoveUnits) continue;
    corpseLogged_[dead[i]] = {body[0], body[1], body[2]};
    ++corpseLogs_;
    LOG_INFO("corpses: %08X body at (%.0f, %.0f, %.0f), its reference at (%.0f, %.0f, %.0f): %.0f units apart", dead[i], body[0], body[1],
             body[2], st.pos[0], st.pos[1], st.pos[2], distance(body, st.pos));
  }
}

void SharedDeaths::enforce(uint64_t nowMs, uint8_t mySlot, uint32_t localDialogNpc, const PuppetRefFn& puppetRefOf) {
  const auto& pending = tracker_.pending();
  for (auto it = pending.begin(); it != pending.end();) {
    const uint32_t refId = *it++;  // settle() erases the current element
    void* ref = game::findRef(refId);
    game::RefState cur;
    if (!ref || !game::readRef(ref, cur) || cur.disabled || !cur.loaded) continue;  // when it loads
    if (game::isActorDead(ref)) {
      tracker_.settle(refId);
      attempts_.erase(refId);
      continue;
    }
    if (game::isPlayerTeammate(ref)) {
      tracker_.settle(refId);
      LOG_INFO("deaths: %08X is dead in another world but our companion here: left alive", refId);
      continue;
    }
    if (refId == localDialogNpc) continue;  // not in the middle of our conversation
    Attempt& a = attempts_[refId];
    if (a.at && nowMs - a.at < kRetryMs) continue;
    ++a.tries;
    a.at = nowMs;
    // The kill is ours (XP, karma) when we landed the last hit; that teammate's puppet's otherwise.
    const uint8_t killerSlot = tracker_.killer(refId);
    void* killer = nullptr;
    if (killerSlot != kNoSlot && killerSlot == mySlot)
      killer = game::playerRef();
    else if (killerSlot != kNoSlot && puppetRefOf)
      killer = game::findRef(puppetRefOf(killerSlot));
    // It falls where it fell in the world that announced it, when that is here too.
    bool moved = false;
    if (const auto f = fellAt_.find(refId); f != fellAt_.end() && samePlace(cur, f->second)) {
      const float dx = f->second.pos[0] - cur.pos[0], dy = f->second.pos[1] - cur.pos[1], dz = f->second.pos[2] - cur.pos[2];
      if (dx * dx + dy * dy + dz * dz > kMoveUnits * kMoveUnits) moved = game::moveRef(ref, f->second.pos, f->second.rot[2], 0.0f);
    }
    const bool killed = game::killActor(ref, killer);
    if (killed || a.tries >= kMaxTries) {
      tracker_.settle(refId);
      attempts_.erase(refId);
    }
    if (moved) LOG_INFO("deaths: %08X moved to where it fell in the other world", refId);
    LOG_INFO("deaths: %08X is dead in another world (killer: %s): %s", refId,
             killerSlot == kNoSlot ? "nobody" : (killerSlot == mySlot ? "us" : (killer ? "a teammate" : "a teammate not here")),
             killed ? "dead here too" : (a.tries >= kMaxTries ? "could not kill it here, giving up" : "could not kill it here yet"));
  }
}

void SharedDeaths::onEvent(const EventCommit& e, uint8_t mySlot) {
  ActorDeadEvent d;
  if (!ActorDeadEvent::decode(e.payload, d)) return;
  if (tracker_.committed(d.refId, e.origin == mySlot, d.killer) && e.origin != mySlot) {
    if (d.hasPlace) fellAt_[d.refId] = d.place;
    LOG_INFO("deaths: %08X died in slot %u's world", d.refId, e.origin);
  }
}

void SharedDeaths::worldChanged() {
  tracker_.worldChanged();
  attempts_.clear();
}

void SharedDeaths::reset() {
  tracker_.reset();
  attempts_.clear();
  fellAt_.clear();
  lastScanAt_ = 0;
  corpseLogged_.clear();
  lastCorpseWatchAt_ = 0;
  corpseLogs_ = 0;
}
