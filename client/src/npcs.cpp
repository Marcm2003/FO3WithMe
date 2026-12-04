#include "npcs.h"

#include <algorithm>
#include <cmath>

#include "combat.h"
#include "fo3coop/log.h"

using namespace fo3coop;

namespace {

constexpr uint64_t kSendIntervalMs = 80;
constexpr uint64_t kExpireMs = 1800;
constexpr uint64_t kAnimRefreshMs = 1800;
constexpr float kPi = 3.14159265358979f;
constexpr float kSnapDist = 260.0f;

float wrapPi(float a) {
  while (a > kPi) a -= 2.0f * kPi;
  while (a < -kPi) a += 2.0f * kPi;
  return a;
}

uint32_t chooseNpcAnim(uint16_t flags) {
  const bool running = (flags & move::kRunning) != 0;
  if (flags & move::kForward) return running ? game::anim::kFastForward : game::anim::kForward;
  if (flags & move::kBackward) return running ? game::anim::kFastBackward : game::anim::kBackward;
  if (flags & move::kLeft) return running ? game::anim::kFastLeft : game::anim::kLeft;
  if (flags & move::kRight) return running ? game::anim::kFastRight : game::anim::kRight;
  return game::anim::kIdle;
}

}  // namespace

void NpcSync::onBatch(const NpcBatch& batch, uint64_t nowMs) {
  for (const auto& pose : batch.npcs) {
    if (pose.refId == 0 || pose.refId >= 0xFF000000u || pose.refId == 0x00000014u) continue;
    TrackedNpc& t = npcs_[pose.refId];
    t.cell = batch.cell;
    t.worldspace = batch.worldspace;
    for (int i = 0; i < 3; ++i) t.targetPos[i] = pose.pos[i];
    t.targetPitch = pose.rotX;
    t.targetYaw = pose.rotZ;
    t.moveFlags = pose.moveFlags;
    t.weaponState = pose.weaponState;
    t.updatedAt = nowMs;
    if (pose.flags & npcflag::kDead) {
      if (!t.dead) {
        t.dead = true;
        t.killer = pose.killer;
      }
    } else if (!t.dead) {
      // Alive on the host: compare with ours on every batch, so whatever moved ours (a burn, a
      // poison, a refused write) is corrected too. (Dead here and alive there: a reload on the
      // host; nothing to undo here.)
      t.health = pose.health;
      t.healthDirty = true;
    }
  }
}

void NpcSync::releaseOne(uint32_t refId, TrackedNpc& t) {
  if (!t.controlled) return;
  if (void* ref = game::findRef(refId)) {
    game::clearPuppetMoveOverride(ref);
    game::setActorRestrained(ref, false);
    if (t.appliedAnim != game::anim::kIdle && !t.dead) game::playAnimGroup(ref, game::anim::kIdle, 1);
  }
  t.controlled = false;
  t.appliedAnim = game::anim::kIdle;
  t.appliedAlert = false;
  t.lastAnimAt = 0;
}

void NpcSync::releaseAll() {
  for (auto& [refId, t] : npcs_) releaseOne(refId, t);
  npcs_.clear();
  authoritative_.clear();
  steered_.clear();
  lastSendAt_ = 0;
  lastFrameAt_ = 0;
  loggedCell_ = 0;
}

void NpcSync::reset() {
  releaseAll();
  seenAlive_.clear();
  combat::forgetAttackers();
}

void NpcSync::applyDeath(uint32_t refId, TrackedNpc& t, void* ref, uint64_t nowMs, uint8_t mySlot, const PuppetRefFn& puppetRefOf) {
  releaseOne(refId, t);  // a corpse is the ragdoll's, not ours
  if (t.killApplied) return;
  if (game::isActorDead(ref)) {
    t.killApplied = true;
    return;
  }
  if (t.killTries >= 3 || (t.killTriedAt && nowMs - t.killTriedAt < 1000)) return;
  ++t.killTries;
  t.killTriedAt = nowMs;
  // The kill is ours (XP, karma) when we landed the last hit; a teammate's puppet's otherwise.
  void* killer = nullptr;
  const bool mine = t.killer != kNoSlot && t.killer == mySlot;
  if (mine)
    killer = game::playerRef();
  else if (t.killer != kNoSlot && puppetRefOf)
    killer = game::findRef(puppetRefOf(t.killer));
  t.killApplied = game::killActor(ref, killer);
  LOG_INFO("npcs: %08X died on the host (killer: %s): %s", refId,
           mine ? "us" : (t.killer == kNoSlot ? "nobody" : (killer ? "a teammate" : "a teammate not here")),
           t.killApplied ? "dead here too" : "could not kill it here");
}

void NpcSync::frame(uint64_t nowMs, bool active, bool isHost, bool inCutscene, const game::PlayerSnapshot& me, uint32_t localDialogNpc,
                    uint8_t mySlot, const PuppetRefFn& puppetRefOf, const SendFn& sendFn) {
  // Never restrain or override NPCs while the player is in a cutscene/scripted sequence
  // (e.g. Broken Steel Metro ride, Anchorage VR pod, Zeta abduction, Vault 101 intro).
  if (!active || inCutscene) {
    if (!npcs_.empty() || !authoritative_.empty()) releaseAll();
    return;
  }

  if (isHost) {
    if (!npcs_.empty()) releaseAll();
    if (nowMs - lastSendAt_ < kSendIntervalMs) return;
    lastSendAt_ = nowMs;

    // Twice the batch: corpses we never saw alive are skipped, and must not crowd out real news.
    NpcPose poses[kMaxNpcBatch * 2];
    const size_t found = game::readCellNpcs(me.pos, poses, kMaxNpcBatch * 2);
    NpcBatch batch;
    batch.timeMs = static_cast<uint32_t>(nowMs);
    batch.worldspace = me.worldspaceId;
    batch.cell = me.cellId;
    authoritative_.clear();
    for (size_t i = 0; i < found && batch.npcs.size() < kMaxNpcBatch; ++i) {
      NpcPose& p = poses[i];
      if (p.flags & npcflag::kDead) {
        // Only deaths that happened while we watched: older corpses in our save are not the guests'.
        if (!seenAlive_.count(p.refId)) continue;
        p.killer = combat::lastAttacker(p.refId);
      } else {
        seenAlive_.insert(p.refId);
        authoritative_.insert(p.refId);
      }
      batch.npcs.push_back(p);
    }
    if (batch.npcs.empty()) return;
    if (loggedCell_ != me.cellId) {
      loggedCell_ = me.cellId;
      LOG_INFO("npcs: host syncing %zu NPC(s) in cell %08X", batch.npcs.size(), me.cellId);
    }
    if (sendFn) sendFn(batch);
    return;
  }

  // Guest side: steer matching NPCs in the same cell smoothly toward Host's authoritative pose.
  const float dt = lastFrameAt_ && nowMs > lastFrameAt_ ? (std::min)(0.1f, static_cast<float>(nowMs - lastFrameAt_) * 0.001f) : 0.016f;
  lastFrameAt_ = nowMs;
  const float posAlpha = (std::min)(1.0f, dt * 12.0f);
  const float rotAlpha = (std::min)(1.0f, dt * 14.0f);

  steered_.clear();
  for (auto it = npcs_.begin(); it != npcs_.end();) {
    const uint32_t refId = it->first;
    TrackedNpc& t = it->second;

    const bool expired = nowMs - t.updatedAt > kExpireMs;
    const bool sameSpace = (t.worldspace == 0 && me.worldspaceId == 0) ? (t.cell == me.cellId) : (t.worldspace == me.worldspaceId);
    if (expired || !sameSpace) {
      releaseOne(refId, t);
      it = npcs_.erase(it);
      continue;
    }

    void* ref = game::findRef(refId);
    game::RefState cur;
    if (!ref || !game::readRef(ref, cur) || cur.disabled) {
      t.controlled = false;
      ++it;
      continue;
    }

    if (t.dead) {
      applyDeath(refId, t, ref, nowMs, mySlot, puppetRefOf);
      ++it;
      continue;
    }
    // Alive there, dead here (it died in our save before the session): a corpse is not steered.
    if (game::isActorDead(ref)) {
      releaseOne(refId, t);
      ++it;
      continue;
    }
    steered_.insert(refId);

    // Health follows the host's: hits on it are dealt there (combat.h).
    if (t.healthDirty) {
      t.healthDirty = false;
      const float target = static_cast<float>(t.health) / static_cast<float>(kFullHealth);
      const float local = game::actorHealthPct(ref);
      if (local >= 0.0f && std::fabs(local - target) > 0.01f) game::setActorHealthPct(ref, target);
    }

    // Do not fight local dialogue if the Guest is directly speaking to this NPC.
    if (refId == localDialogNpc) {
      releaseOne(refId, t);
      ++it;
      continue;
    }

    if (!t.controlled) {
      game::setActorRestrained(ref, true);
      t.controlled = true;
      if (loggedCell_ != me.cellId) {
        loggedCell_ = me.cellId;
        LOG_INFO("npcs: guest steering %zu NPC(s) from host in cell %08X", npcs_.size(), me.cellId);
      }
    }

    const float dx = t.targetPos[0] - cur.pos[0];
    const float dy = t.targetPos[1] - cur.pos[1];
    const float dz = t.targetPos[2] - cur.pos[2];
    const float distSq = dx * dx + dy * dy + dz * dz;

    float nextPos[3] = {cur.pos[0], cur.pos[1], cur.pos[2]};
    if (distSq > kSnapDist * kSnapDist) {
      for (int i = 0; i < 3; ++i) nextPos[i] = t.targetPos[i];
    } else if (distSq > 0.25f) {
      for (int i = 0; i < 3; ++i) nextPos[i] = cur.pos[i] + (t.targetPos[i] - cur.pos[i]) * posAlpha;
    }

    const float yawErr = wrapPi(t.targetYaw - cur.rotZ);
    const float nextYaw = (std::fabs(yawErr) > 0.015f) ? wrapPi(cur.rotZ + yawErr * rotAlpha) : cur.rotZ;
    const float pitchErr = t.targetPitch - cur.rotX;
    const float nextPitch = (std::fabs(pitchErr) > 0.015f) ? (cur.rotX + pitchErr * rotAlpha) : cur.rotX;

    if (distSq > 0.25f || std::fabs(yawErr) > 0.015f || std::fabs(pitchErr) > 0.015f) {
      game::moveRef(ref, nextPos, nextYaw, nextPitch);
    }

    // Drive movement flags & animation so synced NPCs walk smoothly instead of sliding.
    uint16_t effectiveFlags = t.moveFlags;
    const float horizDist = std::sqrt(dx * dx + dy * dy);
    if ((effectiveFlags & 0x000Fu) == 0 && horizDist > 6.0f && horizDist < kSnapDist) {
      effectiveFlags |= move::kForward | (horizDist > 45.0f ? move::kRunning : move::kWalking);
    }
    game::setPuppetMoveOverride(ref, effectiveFlags);

    const bool wantAlert = (t.weaponState & 1u) != 0;
    bool stanceChanged = false;
    if (wantAlert != t.appliedAlert) {
      game::setActorAlert(ref, wantAlert);
      t.appliedAlert = wantAlert;
      stanceChanged = true;
    }

    const uint32_t wantAnim = chooseNpcAnim(effectiveFlags);
    const bool changed = wantAnim != t.appliedAnim || stanceChanged;
    const bool refresh = wantAnim != game::anim::kIdle && (nowMs - t.lastAnimAt >= kAnimRefreshMs);
    if (changed || refresh) {
      game::playAnimGroup(ref, wantAnim, wantAnim == game::anim::kIdle ? 1u : 2u);
      t.appliedAnim = wantAnim;
      t.lastAnimAt = nowMs;
    }

    ++it;
  }
}
