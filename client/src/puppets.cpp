#include "puppets.h"

#include <algorithm>
#include <cmath>

#include "fo3coop/log.h"

using namespace fo3coop;

namespace {

constexpr uint64_t kRetryMs = 2000;          // after a failed spawn
constexpr uint64_t kAnimRefreshMs = 1800;    // keep looping locomotion/talking animations alive
constexpr uint64_t kAnimCheckMs = 400;       // how often to check the engine still plays ours
constexpr uint64_t kAnimRetryMs = 250;       // after the engine refused an animation (no 3D yet)
constexpr uint64_t kWeaponDiagMs = 1500;     // after a draw, check (and log) what the engine made of it
// How long a draw, a shot or a reload we started holds the weapon slot before the aim takes it back:
// a clamped sequence stays "animating" on its last frame. Draws run about a second; the longest
// reloads under four.
constexpr uint64_t kDrawHoldMs = 1500;
constexpr uint64_t kActionHoldMs = 4500;
constexpr uint8_t kMaxAimLogs = 12;
constexpr uint8_t kMaxActionLogs = 60;
constexpr uint8_t kMaxShotLogs = 20;
constexpr uint8_t kMaxLostLogs = 30;
// An automatic weapon's player sends its firing loop once: its copy fires on its own meanwhile.
constexpr uint64_t kLoopShotMs = 100;

bool isAttackGroup(uint32_t g) { return g >= game::anim::kAttackFirst && g <= game::anim::kAttackLast; }
bool isAttackLoop(uint32_t g) { return g >= game::anim::kAttackLoopFirst && g <= game::anim::kAttackLoopLast; }
bool runningState(int state) { return state != -1 && state != 0 && state != 3; }
constexpr uint8_t kMaxWeaponFixes = 3;
// While the weapon is out, check it this often: a player who keeps it out never draws again, so a
// weapon the engine puts away (a respawn, a 3D reload) would stay away. Fixes spent, try again after
// a while.
constexpr uint64_t kWeaponWatchMs = 2000;
constexpr uint64_t kWeaponFixesRefillMs = 30000;
constexpr float kPi = 3.14159265358979f;
// A puppet of a player who is down (0.2.3).
constexpr uint64_t kKnockRetryMs = 1000;    // knocked down again while it is not (Kill may be queued)
constexpr uint8_t kMaxKnockLogs = 3;
constexpr uint64_t kDownLogMs = 2000;
constexpr uint64_t kWakeAfterMs = 1500;     // still down this long after its timer ran out: up at once
constexpr uint64_t kStandUpGiveUpMs = 8000; // not standing this long after: spawned again instead

bool bodyLookEqual(const PlayerLook& a, const PlayerLook& b) {
  return a.female == b.female && a.race == b.race && a.hair == b.hair && a.eyes == b.eyes && a.hairColor == b.hairColor &&
         a.hairLength == b.hairLength && a.height == b.height && a.weight == b.weight && a.headParts == b.headParts &&
         a.faceGeometry == b.faceGeometry && a.faceAsymmetry == b.faceAsymmetry && a.faceTexture == b.faceTexture;
}

float wrapPi(float a) {
  while (a > kPi) a -= 2.0f * kPi;
  while (a < -kPi) a += 2.0f * kPi;
  return a;
}

uint32_t chooseLocomotionAnim(uint16_t flags, bool stale) {
  if (stale) return game::anim::kIdle;
  const bool running = (flags & move::kRunning) != 0;
  if (flags & move::kForward) return running ? game::anim::kFastForward : game::anim::kForward;
  if (flags & move::kBackward) return running ? game::anim::kFastBackward : game::anim::kBackward;
  if (flags & move::kLeft) return running ? game::anim::kFastLeft : game::anim::kLeft;
  if (flags & move::kRight) return running ? game::anim::kFastRight : game::anim::kRight;
  return game::anim::kIdle;
}

}  // namespace

void Puppets::onState(const PlayerState& s, uint64_t nowMs) {
  Puppet& p = puppets_[s.slot];
  MotionSample m;
  m.senderMs = s.timeMs;
  m.worldspace = s.worldspace;
  m.cell = s.cell;
  for (int i = 0; i < 3; ++i) m.pos[i] = s.pos[i];
  m.pitch = s.rotX;
  m.yaw = s.rotZ;
  m.moveFlags = s.moveFlags;
  m.weaponState = s.weaponState;
  p.loc.push(m, nowMs);
  const bool pvp = (s.flags & pstate::kPvp) != 0;
  if (pvp != p.pvp) LOG_INFO("puppet %u (%s): PvP %s", s.slot, p.name.c_str(), pvp ? "on" : "off");
  p.pvp = pvp;
  const bool down = (s.flags & pstate::kDowned) != 0;
  if (down != p.down) LOG_INFO("puppet %u (%s): %s", s.slot, p.name.c_str(), down ? "down" : "up again");
  p.down = down;
  p.health = s.health;
  p.weaponAction = s.weaponAction;
  p.weaponActionSeq = s.weaponActionSeq;
}

void Puppets::onLook(const PlayerLook& look) {
  Puppet& p = puppets_[look.slot];
  const bool bodyChanged = !p.hasLook || !bodyLookEqual(p.look, look);
  const bool equipChanged = !p.hasLook || p.look.equipped != look.equipped;
  p.look = look;
  p.hasLook = true;
  if (bodyChanged) p.appearanceDirty = true;
  if (equipChanged) p.equipmentDirty = true;
  LOG_INFO("puppet %u (%s): received look (female=%d race=%08X hair=%08X scale=%.2f equipped=%zu)", look.slot, p.name.c_str(),
           look.female ? 1 : 0, look.race, look.hair, look.scale, look.equipped.size());
}

void Puppets::setName(uint8_t slot, const std::string& name) {
  Puppet& p = puppets_[slot];
  p.name = name;
  if (p.clonedBaseId) game::applyNpcName(p.clonedBaseId, p.name.c_str());
}

void Puppets::setTalkingNpc(uint8_t slot, uint32_t npcRefId, const std::string& npcName) {
  Puppet& p = puppets_[slot];
  if (p.npcLookingRefId && p.npcLookingRefId != npcRefId) {
    if (void* oldNpc = game::findRef(p.npcLookingRefId)) game::actorStopLook(oldNpc);
    p.npcLookingRefId = 0;
  }
  p.talkingNpcId = npcRefId;
  p.talkingNpcName = npcRefId ? npcName : std::string{};
  if (npcRefId == 0 && p.refId) {
    if (void* ref = game::findRef(p.refId)) game::actorStopLook(ref);
  }
}

void Puppets::onPlayerLeft(uint8_t slot) {
  auto it = puppets_.find(slot);
  if (it == puppets_.end()) return;
  despawn(slot, it->second, "left the game");
  puppets_.erase(it);
}

bool Puppets::sameSpace(const MotionFrame& f, const game::PlayerSnapshot& me) const {
  return fo3coop::isSameSpace(f, me.worldspaceId, me.cellId, me.pos);
}

uint32_t Puppets::ensureBaseForm(uint8_t slot, Puppet& p) {
  if (!p.clonedBaseId) {
    p.clonedBaseId = game::cloneNpcBase(kBaseForm);
    if (p.clonedBaseId) {
      LOG_INFO("puppet %u (%s): cloned temp TESNPC base %08X", slot, p.name.c_str(), p.clonedBaseId);
      if (!p.name.empty()) game::applyNpcName(p.clonedBaseId, p.name.c_str());
      if (p.hasLook) p.appearanceDirty = true;
    } else {
      LOG_WARN("puppet %u (%s): cloneNpcBase failed; falling back to template %08X", slot, p.name.c_str(), kBaseForm);
      return kBaseForm;
    }
  }
  if (p.appearanceDirty && p.hasLook) {
    game::applyNpcAppearance(p.clonedBaseId, p.look, p.name.c_str());
    p.appearanceDirty = false;
  }
  return p.clonedBaseId;
}

bool Puppets::syncEquipment(uint8_t slot, Puppet& p, void* ref) {
  if (!p.hasLook || !p.equipmentDirty) return false;
  // A weapon for a weapon: the new one first, as the game swaps them (equipping one takes the other
  // out of the hands), then the old one leaves the inventory. Taking the old one off first, mid
  // holster, left it in the hands for good.
  bool newWeapon = false;
  for (uint32_t newItem : p.look.equipped)
    if (game::isWeaponForm(newItem) &&
        std::find(p.appliedEquipped.begin(), p.appliedEquipped.end(), newItem) == p.appliedEquipped.end())
      newWeapon = true;
  // Unequip items no longer worn (an old weapon waits for the new one).
  std::vector<uint32_t> oldWeapons;
  for (uint32_t oldItem : p.appliedEquipped) {
    if (std::find(p.look.equipped.begin(), p.look.equipped.end(), oldItem) == p.look.equipped.end()) {
      if (newWeapon && game::isWeaponForm(oldItem))
        oldWeapons.push_back(oldItem);
      else
        game::unequipActorItem(ref, oldItem);
    }
  }
  // Add & equip newly worn items.
  for (uint32_t newItem : p.look.equipped) {
    if (std::find(p.appliedEquipped.begin(), p.appliedEquipped.end(), newItem) == p.appliedEquipped.end()) {
      game::equipActorItem(ref, newItem);
    }
  }
  for (uint32_t oldItem : oldWeapons) {
    if (game::actorWeaponInHand(ref) == oldItem)
      game::dropHeldWeapon(ref, oldItem);
    else
      game::removeActorItem(ref, oldItem);
  }
  p.appliedEquipped = p.look.equipped;
  p.equipmentDirty = false;
  LOG_INFO("puppet %u (%s): synced %zu equipped item(s)", slot, p.name.c_str(), p.appliedEquipped.size());
  return true;
}

void Puppets::updateAnimation(Puppet& p, void* ref, const MotionFrame& f, float yaw, bool equipChanged, uint64_t nowMs) {
  uint16_t effectiveFlags = (f.stale || p.talkingNpcId != 0) ? uint16_t{0} : f.moveFlags;

  // Velocity-based locomotion fallback: if moveFlags direction bits were missed on the sender,
  // derive walk/run direction from actual frame-to-frame world displacement.
  if (!f.stale && p.talkingNpcId == 0 && (effectiveFlags & 0x000Fu) == 0 && p.hasPrevPos && nowMs > p.prevPosAt) {
    const float dt = static_cast<float>(nowMs - p.prevPosAt) * 0.001f;
    if (dt >= 0.004f && dt <= 0.5f) {
      const float vx = (f.pos[0] - p.prevPos[0]) / dt;
      const float vy = (f.pos[1] - p.prevPos[1]) / dt;
      const float spd = std::sqrt(vx * vx + vy * vy);
      if (spd > 18.0f) {
        const float fwd = vx * std::sin(yaw) + vy * std::cos(yaw);
        const float lat = vx * std::cos(yaw) - vy * std::sin(yaw);
        if (std::fabs(fwd) >= std::fabs(lat))
          effectiveFlags |= (fwd >= 0.0f) ? move::kForward : move::kBackward;
        else
          effectiveFlags |= (lat >= 0.0f) ? move::kRight : move::kLeft;
        effectiveFlags |= (spd > 110.0f) ? move::kRunning : move::kWalking;
      }
    }
  }
  for (int i = 0; i < 3; ++i) p.prevPos[i] = f.pos[i];
  p.prevPosAt = nowMs;
  p.hasPrevPos = true;

  // Feed effectiveFlags into ActorMover::GetMovementFlags hook BEFORE AnimData updates so the
  // engine keeps slot-1 locomotion alive instead of cancelling it back to Idle every frame.
  game::setPuppetMoveOverride(ref, effectiveFlags);
  p.appliedMoveFlags = effectiveFlags;

  // A late packet (stale) is no news: hold the stance instead of standing up and holstering until
  // the stream catches up.
  const bool wantSneak = f.stale ? p.appliedSneak : (effectiveFlags & move::kSneaking) != 0 && p.talkingNpcId == 0;
  const bool wantAlert = f.stale ? p.appliedAlert : (f.weaponState & 1u) != 0 && p.talkingNpcId == 0;
  bool stanceChanged = false;

  if (wantSneak != p.appliedSneak) {
    game::setActorSneak(ref, wantSneak);
    p.appliedSneak = wantSneak;
    stanceChanged = true;
  }
  bool weaponChanged = false;
  if (wantAlert != p.appliedAlert || (wantAlert && equipChanged)) {
    game::setActorAlert(ref, wantAlert);
    p.appliedAlert = wantAlert;
    stanceChanged = true;
    weaponChanged = true;
  }

  const uint32_t wantAnim = p.talkingNpcId ? game::anim::kTalking : chooseLocomotionAnim(effectiveFlags, f.stale);
  const bool changed = wantAnim != p.appliedAnim || stanceChanged;
  const bool refresh = wantAnim != game::anim::kIdle && (nowMs - p.lastAnimAt >= kAnimRefreshMs);
  const bool retry = !p.animOk && nowMs - p.lastAnimAt >= kAnimRetryMs;
  // Did the engine cut ours (a stagger, a 3D reload, its own idle)? Then it plays again at once
  // instead of waiting for the refresh, or forever when the player stands still.
  bool lost = false;
  if (!changed && !retry && p.animOk && nowMs - p.lastAnimCheckAt >= kAnimCheckMs) {
    p.lastAnimCheckAt = nowMs;
    void* seq = game::animSequenceFor(ref, p.appliedAnim);
    void* moveSeq = game::animSequenceFor(ref, game::anim::kForward);
    if (p.appliedAnim == game::anim::kIdle)
      lost = seq != p.playedSeq || (moveSeq != nullptr && moveSeq != p.playedMoveSeq);  // still walking
    else
      lost = seq != p.playedSeq;
    // The pose follows the weapon: an idle or walk started before a draw is the one without it, and
    // holds the weapon where its holster is (a pistol at the waist, a bat through the body) until it
    // is picked again. Not during the draw itself, and once per mismatch.
    // Still ours but stopped: a hit can stop it, and with nothing else playing the body stands in its
    // bind pose (arms out).
    uint8_t slotGroup = 0xFF;
    const int slotState = game::animSlotState(ref, game::animSlotOf(p.appliedAnim), slotGroup);
    const bool stopped = !lost && seq != nullptr && seq == p.playedSeq && slotState == 0;
    if (stopped) lost = true;
    if (lost && p.lostLogs < kMaxLostLogs) {
      ++p.lostLogs;
      LOG_INFO("puppet %s: anim %u %s (its slot plays group %u, state %d): playing it again", p.name.c_str(), p.appliedAnim,
               stopped ? "stopped" : "replaced", slotGroup, slotState);
    }
    uint16_t playing = 0, wanted = 0;
    if (!lost && !p.weaponDiagAt && !p.weaponAnimPending && game::animVariantStale(ref, p.appliedAnim, playing, wanted)) {
      const uint32_t mismatch = (static_cast<uint32_t>(playing) << 16) | wanted;
      if (mismatch != p.variantTried) {
        p.variantTried = mismatch;
        lost = true;
        LOG_INFO("puppet %s: anim %04X plays, the weapon wants %04X: playing it again", p.name.c_str(), playing, wanted);
      }
    }
  }
  if (changed || refresh || retry || lost) {
    const uint32_t playFlags = wantAnim == game::anim::kIdle ? 1u : 2u;
    p.animOk = game::playAnimGroup(ref, wantAnim, playFlags);
    p.appliedAnim = wantAnim;
    p.lastAnimAt = nowMs;
    p.lastAnimCheckAt = nowMs;
    p.playedSeq = p.animOk ? game::animSequenceFor(ref, wantAnim) : nullptr;
    p.playedMoveSeq = p.animOk ? game::animSequenceFor(ref, game::anim::kForward) : nullptr;
    if (lost) ++p.animRestarts;
  }

  // The weapon in hand: the engine shows it only through the draw animation, which also runs the
  // equip action. Last, so the locomotion above does not overwrite that action.
  if (weaponChanged || (p.weaponAnimPending && nowMs >= p.weaponRetryAt)) {
    const bool ok = game::playAnimGroup(ref, p.appliedAlert ? game::anim::kEquip : game::anim::kUnequip, 2);
    if (weaponChanged || ok)
      LOG_INFO("puppet %s: %s weapon (%s)", p.name.c_str(), p.appliedAlert ? "drawing" : "holstering", ok ? "animated" : "no animation yet");
    if (weaponChanged) p.weaponFixes = 0;
    p.weaponAnimPending = !ok;  // no 3D yet, right after a spawn: again shortly
    p.weaponRetryAt = nowMs + kAnimRetryMs;
    if (ok && p.appliedAlert) p.weaponDiagAt = nowMs + kWeaponDiagMs;
    if (ok) {
      p.actionStartedAt = nowMs;
      // The engine's own draws move the weapon bone into the hand (and its holsters onto the back or
      // the pelvis) at the animation's "Attach"/"Detach" key; ours do it here.
      float atSec = 0.0f;
      std::string bone;
      if (game::weaponSlotBoneMove(ref, bone, atSec)) {
        p.boneTarget = bone;
        p.boneMoveAt = nowMs + 1 + static_cast<uint64_t>(atSec * 1000.0f);
        if (p.appliedAlert) p.drawnBone = bone;
      } else {
        p.boneMoveAt = 0;
        LOG_INFO("puppet %s: the %s names no bone for the weapon", p.name.c_str(), p.appliedAlert ? "draw" : "holster");
      }
    }
  }
  if (p.boneMoveAt && nowMs >= p.boneMoveAt) {
    p.boneMoveAt = 0;
    const std::string from = game::weaponBoneParent(ref);
    if (from != p.boneTarget) {
      const bool moved = game::moveWeaponBone(ref, p.boneTarget);
      LOG_INFO("puppet %s: weapon bone moved from %s to %s%s", p.name.c_str(), from.empty() ? "?" : from.c_str(), p.boneTarget.c_str(),
               moved ? "" : " (FAILED)");
    }
  }
  // After a draw, and every so often while the weapon is out: is it out, the right one, and does its
  // model hang in the hand? A draw can leave the process with another weapon, or with the weapon put
  // away (an equip the engine ran late holsters it), and in the 0.2.2 Megaton session a 10mm pistol
  // equipped as the puppet spawned never showed: the hands then hold nothing, or the weapon sits
  // wrong. Equip it again and draw again.
  const bool afterDraw = p.weaponDiagAt && nowMs >= p.weaponDiagAt;
  const bool watch = p.appliedAlert && !p.weaponDiagAt && !p.weaponAnimPending && p.talkingNpcId == 0 &&
                     nowMs - p.weaponCheckAt >= kWeaponWatchMs;
  if (afterDraw || watch) {
    p.weaponDiagAt = 0;
    p.weaponCheckAt = nowMs;
    if (afterDraw) LOG_INFO("puppet %s: weapon after draw: %s", p.name.c_str(), game::weaponDiag(ref).c_str());
    uint32_t weapon = 0;
    for (uint32_t item : p.appliedEquipped)
      if (game::isWeaponForm(item)) weapon = item;
    const bool inHand = weapon == 0 || game::actorWeaponInHand(ref) == weapon;
    const bool out = game::actorWeaponOut(ref);
    const bool shown = weapon == 0 || !inHand || !out || game::weaponModels(ref) != 0;  // -1: no 3D to tell
    // The bone it hangs from: the hand the draw put it in, unless something moved it since.
    const std::string boneNow = p.drawnBone.empty() || p.boneMoveAt ? std::string() : game::weaponBoneParent(ref);
    const bool boneOk = boneNow.empty() || boneNow == p.drawnBone;
    if (p.weaponFixes >= kMaxWeaponFixes && nowMs - p.weaponFixedAt >= kWeaponFixesRefillMs) p.weaponFixes = 0;
    if (inHand && out && shown && boneOk) {
      p.weaponFixes = 0;
    } else if (p.appliedAlert && p.weaponFixes < kMaxWeaponFixes) {
      ++p.weaponFixes;
      p.weaponFixedAt = nowMs;
      const char* when = afterDraw ? "after the draw" : "while drawn";
      if (!afterDraw) LOG_INFO("puppet %s: weapon %s: %s", p.name.c_str(), when, game::weaponDiag(ref).c_str());
      if (!inHand) {
        const uint32_t held = game::actorWeaponInHand(ref);
        LOG_INFO("puppet %s: %08X not in hand %s (it holds %08X): equipping it again", p.name.c_str(), weapon, when, held);
        if (held && held != weapon) game::dropHeldWeapon(ref, held);
        game::unequipActorItem(ref, weapon);
        game::equipActorItem(ref, weapon);
      } else if (!shown) {
        LOG_INFO("puppet %s: %08X drawn %s but no model in the hand: equipping it again", p.name.c_str(), weapon, when);
        game::unequipActorItem(ref, weapon);
        game::equipActorItem(ref, weapon);
      } else if (!out) {
        LOG_INFO("puppet %s: weapon put away %s: drawing again", p.name.c_str(), when);
      } else {
        const bool moved = game::moveWeaponBone(ref, p.drawnBone);
        LOG_INFO("puppet %s: weapon bone under %s %s: moving it to %s%s", p.name.c_str(), boneNow.c_str(), when, p.drawnBone.c_str(),
                 moved ? "" : " (FAILED)");
      }
      if (!inHand || !shown || !out) {
        game::setActorAlert(ref, true);
        p.weaponAnimPending = true;
        p.weaponRetryAt = nowMs;
      }
    }
  }

  // Weapon out and nothing else to do with it: hold it. FO3 has no idle with a weapon: the weapon
  // slot's Aim (2hmaim, 1hpaim) holds the arms and the weapon, its Holster (2hmholster) hangs the
  // weapon at the hip or on the back from the hand. Left with Holster, or with a draw ended on its
  // last frame, the drawn bat goes through the body. Not over a draw, shot or reload of ours still
  // playing out.
  if (p.appliedAlert && !weaponChanged && !p.weaponAnimPending && !p.weaponDiagAt && p.talkingNpcId == 0 &&
      nowMs - p.aimCheckAt >= kAnimCheckMs) {
    p.aimCheckAt = nowMs;
    uint16_t slotId = 0xFFFF;
    const int state = game::weaponSlot(ref, slotId);
    const uint32_t group = slotId & 0xFFu;
    const bool running = runningState(state);
    const bool aiming = running && (group == game::anim::kAim || group == game::anim::kAimIS);
    // Up and down: the aim's variants beside it, weighted by the pitch every frame below.
    if (aiming) {
      uint8_t up = 0xFF, down = 0xFF;
      const int upState = game::animSlotState(ref, 5, up);
      const int downState = game::animSlotState(ref, 6, down);
      if (up != group + 1 || down != group + 2 || !runningState(upState) || !runningState(downState)) {
        const int n = game::playAimVariants(ref, group);
        if (p.aimLogs < kMaxAimLogs) {
          ++p.aimLogs;
          LOG_INFO("puppet %s: aim up/down were %u (state %d) and %u (state %d): %d played", p.name.c_str(), up, upState, down,
                   downState, n);
        }
      }
    }
    const bool drawing = running && group == game::anim::kEquip && nowMs - p.actionStartedAt < kDrawHoldMs;
    const bool acting = running && group >= game::anim::kAttackFirst && group <= game::anim::kWeaponActionLast &&
                        nowMs < p.actionEndsAt;
    if (!aiming && !drawing && !acting) {
      const bool ok = game::playAnimGroup(ref, game::anim::kAim, 2);
      if (ok) game::playAimVariants(ref, game::anim::kAim);
      if (p.aimLogs < kMaxAimLogs) {
        ++p.aimLogs;
        uint16_t nowId = 0xFFFF;
        const int nowState = game::weaponSlot(ref, nowId);
        LOG_INFO("puppet %s: weapon slot %04X (state %d): aim %04X %s, slot now %04X (state %d)", p.name.c_str(), slotId,
                 state, game::animIdFor(ref, game::anim::kAim), ok ? "played" : "REFUSED", nowId, nowState);
      }
    }
  }

  // An automatic weapon keeps firing while its loop plays.
  if (p.nextShotAt && nowMs >= p.nextShotAt) {
    uint8_t g = 0xFF;
    const int st = game::animSlotState(ref, 4, g);
    if (p.appliedAlert && g == p.playedAction && isAttackLoop(g) && runningState(st) && game::fireWeapon(ref) == 1)
      p.nextShotAt = nowMs + kLoopShotMs;
    else
      p.nextShotAt = 0;
  }

  // Firing, reloading, a jam: what the player's weapon just did, once per start, weapon in hand.
  if (!p.actionSeqKnown) {
    p.actionSeqKnown = true;
    p.appliedActionSeq = p.weaponActionSeq;
  } else if (p.weaponActionSeq != p.appliedActionSeq) {
    p.appliedActionSeq = p.weaponActionSeq;
    const bool wanted = game::shouldReplayWeaponAction(p.weaponAction, p.playedAction);
    const bool can = p.appliedAlert && !weaponChanged && !p.weaponAnimPending && p.talkingNpcId == 0;
    bool ok = false;
    if (wanted && can) {
      ok = game::playAnimGroup(ref, p.weaponAction, 2);
      if (ok) {
        p.playedAction = p.weaponAction;
        p.actionStartedAt = nowMs;
        // A clamped sequence stays "animating" on its last frame: it holds the slot for its length.
        const float seconds = game::weaponSlotSeconds(ref);
        p.actionEndsAt = nowMs + (seconds > 0.0f ? static_cast<uint64_t>(seconds * 1000.0f) + 100 : kActionHoldMs);
        game::playAimVariants(ref, p.weaponAction);
        // The shot itself: bullet, tracer, muzzle flash. A puppet's shots hurt nobody (the hit
        // filter drops them): what the player hit is decided in the player's own world.
        if (isAttackGroup(p.weaponAction)) {
          const int fired = game::fireWeapon(ref);
          p.nextShotAt = fired == 1 && isAttackLoop(p.weaponAction) ? nowMs + kLoopShotMs : 0;
          if (fired != 0 && p.shotLogs < kMaxShotLogs) {
            ++p.shotLogs;
            LOG_INFO("puppet %s: %s with %08X", p.name.c_str(), fired == 1 ? "fired" : "could not fire now", game::actorWeaponInHand(ref));
          }
        }
      }
    }
    if (wanted && p.actionLogs < kMaxActionLogs) {
      ++p.actionLogs;
      uint16_t slotId = 0xFFFF;
      const int state = game::weaponSlot(ref, slotId);
      LOG_INFO("puppet %s: weapon action %u (anim %04X): %s, weapon slot %04X (state %d, %.2f s)", p.name.c_str(), p.weaponAction,
               game::animIdFor(ref, p.weaponAction), !can ? "not now (weapon away or busy)" : ok ? "played" : "REFUSED", slotId,
               state, game::weaponSlotSeconds(ref));
    }
  }

  // Up or down with the player's look (the puppet's pitch), every frame, as the high process does.
  if (p.appliedAlert && !p.weaponAnimPending && p.talkingNpcId == 0) game::updateAimBlend(ref);
}

void Puppets::despawn(uint8_t slot, Puppet& p, const char* why) {
  if (p.npcLookingRefId) {
    if (void* npc = game::findRef(p.npcLookingRefId)) game::actorStopLook(npc);
    p.npcLookingRefId = 0;
  }
  if (p.refId == 0) return;
  if (void* ref = game::findRef(p.refId)) {
    game::clearPuppetMoveOverride(ref);
    game::unpreparePuppet(ref);
    const bool ok = game::removeRef(ref);
    LOG_INFO("puppet %u (%s) ref %08X removed: %s%s", slot, p.name.c_str(), p.refId, why, ok ? "" : " (remove FAILED)");
  }
  p.refId = 0;
  resetApplied(p);
  if (p.hasLook) p.equipmentDirty = true;
}

void Puppets::resetApplied(Puppet& p) {
  p.appliedEquipped.clear();
  p.appliedAnim = game::anim::kIdle;
  p.appliedMoveFlags = 0;
  p.appliedSneak = false;
  p.appliedAlert = false;
  p.lastAnimAt = 0;
  p.animOk = false;
  p.playedSeq = nullptr;
  p.playedMoveSeq = nullptr;
  p.lastAnimCheckAt = 0;
  p.variantTried = 0;
  p.aimCheckAt = 0;
  p.actionStartedAt = 0;
  p.actionEndsAt = 0;
  p.boneTarget.clear();
  p.boneMoveAt = 0;
  p.drawnBone.clear();
  p.aimLogs = 0;
  p.actionLogs = 0;
  p.nextShotAt = 0;
  p.shotLogs = 0;
  p.lostLogs = 0;
  p.weaponDiagAt = 0;
  p.weaponCheckAt = 0;
  p.weaponFixes = 0;
  p.weaponFixedAt = 0;
  p.weaponAnimPending = false;
  p.actionSeqKnown = false;
  p.playedAction = fo3coop::kNoWeaponAction;
  p.hasPrevPos = false;
  p.hasHeadPos = false;
  p.appliedDown = false;
  p.raising = false;
  p.knockedAt = 0;
  p.raisedAt = 0;
}

void Puppets::despawnAll(const char* why) {
  for (auto& [slot, p] : puppets_) despawn(slot, p, why);
}

void Puppets::worldChanged() {
  game::clearAllPuppetMoveOverrides();
  for (auto& [slot, p] : puppets_) {
    p.refId = 0;          // freed with the old world: never touch them again
    p.clonedBaseId = 0;   // temp base forms are recreated cleanly in the new world
    p.npcLookingRefId = 0;
    resetApplied(p);
    if (p.hasLook) {
      p.appearanceDirty = true;
      p.equipmentDirty = true;
    }
  }
  purgePending_ = true;
}

void Puppets::purgeLeftovers() {
  uint32_t ids[32];
  const size_t found = game::refsInPlayerCell(kBaseForm, ids, 32);
  size_t removed = 0;
  for (size_t i = 0; i < found && i < 32; ++i) {
    bool ours = false;
    for (const auto& [slot, p] : puppets_)
      if (p.refId == ids[i]) ours = true;
    if (ours) continue;
    if (void* ref = game::findRef(ids[i]); ref && game::removeRef(ref)) ++removed;
  }
  if (found)
    LOG_WARN("purged %zu leftover puppet(s) of %zu found in this cell", removed, found);
  else
    LOG_INFO("no leftover puppets in this cell");
}

void Puppets::frame(uint64_t nowMs, bool inWorld, const game::PlayerSnapshot& me) {
  if (inWorld && purgePending_) {
    purgePending_ = false;
    purgeLeftovers();
  }

  for (auto& [slot, p] : puppets_) {
    if (!p.loc.update(nowMs)) {
      despawn(slot, p, "no updates");
      p.shown = {};
      continue;
    }
    const MotionFrame f = p.loc.latest();
    const bool want = inWorld && f.valid && sameSpace(f, me);

    void* ref = p.refId ? game::findRef(p.refId) : nullptr;
    if (p.refId && !ref) {
      LOG_INFO("puppet %u (%s) ref %08X is gone (cell unloaded?)", slot, p.name.c_str(), p.refId);
      p.refId = 0;
      resetApplied(p);
      if (p.hasLook) p.equipmentDirty = true;
    }
    if (!want) {
      if (ref) despawn(slot, p, "not in the same place");
      p.shown = {};
      continue;
    }

    // If the remote player's face/race/hair/gender changed while spawned, respawn so Gamebryo
    // builds a fresh 3D model + FaceGen head cleanly.
    if (ref && p.appearanceDirty) {
      despawn(slot, p, "appearance updated");
      ref = nullptr;
    }

    if (!ref) {
      if (nowMs < p.retryAt) continue;
      const uint32_t baseForm = ensureBaseForm(slot, p);
      p.refId = game::spawnAtPlayer(baseForm);
      ref = game::findRef(p.refId);
      if (!ref || !game::freezeActor(ref)) {
        LOG_ERROR("puppet %u (%s): spawn failed (ref %08X); retrying in %llu ms", slot, p.name.c_str(), p.refId,
                  static_cast<unsigned long long>(kRetryMs));
        if (ref) game::removeRef(ref);
        p.refId = 0;
        p.retryAt = nowMs + kRetryMs;
        continue;
      }
      if (p.hasLook) p.equipmentDirty = true;
      LOG_INFO("puppet %u (%s) spawned as ref %08X (base %08X) in cell %08X", slot, p.name.c_str(), p.refId, baseForm, me.cellId);
    }

    // Apply scale (child/teen/adult) and equipment changes in-place without respawning.
    if (p.hasLook) game::setRefScale(ref, p.look.scale);
    const bool equipChanged = p.appliedDown ? false : syncEquipment(slot, p, ref);  // gear waits until it stands again

    // If talking to an NPC in this cell, face the NPC and have both look at each other.
    float yaw = f.yaw;
    float pitch = f.pitch;
    if (p.talkingNpcId) {
      if (void* npcRef = game::findRef(p.talkingNpcId)) {
        game::RefState npcState;
        if (game::readRef(npcRef, npcState)) {
          const float dx = npcState.pos[0] - f.pos[0];
          const float dy = npcState.pos[1] - f.pos[1];
          if (dx * dx + dy * dy > 1.0f) {
            // Fallout 3 yaw: 0 = +Y (north), +pi/2 = +X (east).
            yaw = std::atan2(dx, dy);
            pitch = 0.0f;
          }
        }
        if (p.npcLookingRefId != p.talkingNpcId) {
          game::actorLookAt(ref, npcRef);
          game::actorLookAt(npcRef, ref);
          p.npcLookingRefId = p.talkingNpcId;
        }
      }
    }

    // Down (0.2.3): on the ground where they fell, knocked out like an essential NPC, until they
    // are up; then up from the ground, and a puppet again once standing. Neither moved nor
    // animated by us meanwhile.
    if (p.down) {
      if (!p.appliedDown) {
        game::moveRef(ref, f.pos, yaw, 0.0f);
        p.appliedDown = true;
        p.knockedAt = 0;
        p.knockTries = 0;
      }
      p.raising = false;  // down again while getting up: knocked down again below
      uint32_t life = game::holdPuppetDown(ref, false);
      if (life != game::kLifeEssentialDown && nowMs - p.knockedAt >= kKnockRetryMs) {
        p.knockedAt = nowMs;
        life = game::holdPuppetDown(ref, true);
        if (p.knockTries < kMaxKnockLogs) {
          ++p.knockTries;
          LOG_INFO("puppet %u (%s): knocked down, life state %u, knock state %d", slot, p.name.c_str(), life, game::knockState(ref));
        }
      }
      if (nowMs - p.downLogAt >= kDownLogMs) {
        p.downLogAt = nowMs;
        LOG_INFO("puppet %u (%s): down, life state %u, knock state %d", slot, p.name.c_str(), life, game::knockState(ref));
      }
      p.hasHeadPos = game::readRefHeadPos(ref, p.headPos);
      p.shown = f;
      continue;
    }
    if (p.appliedDown) {
      if (!p.raising) {
        p.raising = true;
        p.raisedAt = nowMs;
        game::raisePuppet(ref, false);
        LOG_INFO("puppet %u (%s): getting up, life state %u, knock state %d", slot, p.name.c_str(), game::lifeState(ref), game::knockState(ref));
      }
      uint32_t life = game::lifeState(ref);
      if (life == game::kLifeEssentialDown && nowMs - p.raisedAt >= kWakeAfterMs && game::raisePuppet(ref, true)) {
        life = game::lifeState(ref);
        LOG_INFO("puppet %u (%s): not up by the game; up now, life state %u, knock state %d", slot, p.name.c_str(), life, game::knockState(ref));
      }
      const int knock = game::knockState(ref);
      const bool standing = life != game::kLifeEssentialDown && life != game::kNoLifeState && knock <= 0;
      if (!standing && nowMs - p.raisedAt < kStandUpGiveUpMs) {
        p.hasHeadPos = game::readRefHeadPos(ref, p.headPos);
        p.shown = f;
        continue;
      }
      game::unessentialPuppet(ref);
      if (!standing) {
        LOG_WARN("puppet %u (%s): still not standing (life state %u, knock state %d): spawning it again", slot, p.name.c_str(), life, knock);
        despawn(slot, p, "stuck on the ground");
        p.shown = {};
        continue;
      }
      const bool ok = game::freezeActor(ref);
      resetApplied(p);  // animations and gear start over from standing
      p.equipmentDirty = p.hasLook;
      LOG_INFO("puppet %u (%s): up again%s, life state %u", slot, p.name.c_str(), ok ? "" : " (freeze FAILED)", game::lifeState(ref));
    }

    if (!game::moveRef(ref, f.pos, yaw, pitch)) LOG_WARN("puppet %u: move failed", slot);
    updateAnimation(p, ref, f, yaw, equipChanged, nowMs);
    p.hasHeadPos = game::readRefHeadPos(ref, p.headPos);
    p.shown = f;
  }
}

std::vector<Puppets::TagInfo> Puppets::overlayTags(const game::PlayerSnapshot& me) const {
  std::vector<TagInfo> out;
  for (const auto& [slot, p] : puppets_) {
    const MotionFrame& f = p.loc.latest();
    if (!f.valid) continue;
    TagInfo t;
    t.slot = slot;
    t.refId = p.refId;
    t.name = p.name.empty() ? ("Player " + std::to_string(slot)) : p.name;
    t.talkingTo = p.talkingNpcName;
    for (int i = 0; i < 3; ++i) t.worldPos[i] = f.pos[i];
    t.hasHeadPos = (p.refId != 0) && p.hasHeadPos;
    for (int i = 0; i < 3; ++i) t.headPos[i] = p.headPos[i];
    t.scale = p.hasLook ? p.look.scale : 1.0f;
    t.pillColor = p.hasLook ? p.look.pillColor : 0u;
    t.pvp = p.pvp;
    t.samePlace = sameSpace(f, me);
    const float dx = f.pos[0] - me.pos[0];
    const float dy = f.pos[1] - me.pos[1];
    const float dz = f.pos[2] - me.pos[2];
    t.distance = std::sqrt(dx * dx + dy * dy + dz * dz);
    // Fallout 3 heading: 0 = +Y (North), clockwise toward +X (East).
    const float bearingTo = std::atan2(dx, dy);
    t.relativeBearing = wrapPi(bearingTo - me.rot[2]);
    out.push_back(std::move(t));
  }
  return out;
}

bool Puppets::teleportTarget(uint8_t slot, uint32_t& worldspace, uint32_t& cell, float pos[3], float& yaw, std::string& name) const {
  auto it = puppets_.find(slot);
  if (it == puppets_.end() || !it->second.loc.hasLatest()) return false;
  const auto& f = it->second.loc.latest();
  worldspace = f.worldspace;
  cell = f.cell;
  for (int i = 0; i < 3; ++i) pos[i] = f.pos[i];
  yaw = f.yaw;
  name = it->second.name.empty() ? ("Player " + std::to_string(slot)) : it->second.name;
  return true;
}

bool Puppets::isSlotNearby(uint8_t slot, const game::PlayerSnapshot& me) const {
  auto it = puppets_.find(slot);
  if (it == puppets_.end() || !it->second.loc.hasLatest()) return false;
  return sameSpace(it->second.loc.latest(), me);
}

bool Puppets::isPuppetRef(uint32_t refId) const { return slotForPuppetRef(refId) != kNoSlot; }

std::vector<uint32_t> Puppets::downRefIds() const {
  std::vector<uint32_t> out;
  for (const auto& [slot, p] : puppets_)
    if (p.down && p.appliedDown && p.refId) out.push_back(p.refId);
  return out;
}

uint8_t Puppets::slotForPuppetRef(uint32_t refId) const {
  if (!refId) return kNoSlot;
  for (const auto& [slot, p] : puppets_)
    if (p.refId == refId) return slot;
  return kNoSlot;
}

uint32_t Puppets::refIdForSlot(uint8_t slot) const {
  const auto it = puppets_.find(slot);
  return it == puppets_.end() ? 0u : it->second.refId;
}

void Puppets::combatView(std::unordered_map<uint32_t, uint8_t>& puppetSlots, std::set<uint8_t>& pvpSlots) const {
  for (const auto& [slot, p] : puppets_) {
    if (p.refId) puppetSlots[p.refId] = slot;
    if (p.pvp) pvpSlots.insert(slot);
  }
}

void Puppets::triggerEmote(uint8_t slot, uint64_t nowMs) {
  auto it = puppets_.find(slot);
  if (it == puppets_.end() || !it->second.refId) return;
  if (void* ref = game::findRef(it->second.refId)) {
    game::playAnimGroup(ref, game::anim::kTalking, 2);
    it->second.appliedAnim = game::anim::kTalking;
    it->second.lastAnimAt = nowMs;
    it->second.animOk = true;
    it->second.playedSeq = game::animSequenceFor(ref, game::anim::kTalking);
    it->second.playedMoveSeq = game::animSequenceFor(ref, game::anim::kForward);
  }
}

void Puppets::report() const {
  for (const auto& [slot, p] : puppets_) {
    if (!p.refId) continue;
    game::RefState st;
    if (!game::readRef(game::findRef(p.refId), st)) continue;
    const float dx = st.pos[0] - p.shown.pos[0], dy = st.pos[1] - p.shown.pos[1], dz = st.pos[2] - p.shown.pos[2];
    LOG_INFO("puppet %u (%s) ref %08X: cell %08X at (%.0f, %.0f, %.0f) heading %.2f, %.1f off target, anim %u%s (%u restarted) move=%04X weap=%d "
             "health %u%%%s%s%s",
             slot, p.name.c_str(), p.refId, st.cellId, st.pos[0], st.pos[1], st.pos[2], st.rotZ, std::sqrt(dx * dx + dy * dy + dz * dz), p.appliedAnim,
             p.animOk ? "" : " REFUSED", p.animRestarts, p.appliedMoveFlags, p.appliedAlert ? 1 : 0, p.health * 100u / 255u, p.pvp ? ", PvP" : "",
             st.disabled ? ", DISABLED" : "", p.shown.stale ? ", stale" : "");
  }
}
