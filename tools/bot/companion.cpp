#include "companion.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <thread>

#include "fo3coop/log.h"
#include "fo3coop/net_client.h"
#include "fo3coop/session.h"

namespace fo3coop::bot {
namespace {

// Distances in game units (about 70 to the metre), speeds per second.
constexpr float kRun = 330, kWalk = 110;
constexpr float kFollowFirst = 160, kFollowStep = 110;  // behind the leader, along the trail
constexpr float kLost = 4000;                           // farther than this: next to the leader at once
constexpr float kSight = 2200, kSightHeight = 500;
constexpr float kLeaveFight = 1100;                     // the leader goes this far: follow instead
constexpr uint64_t kDrawMs = 1100, kShotMs = 950, kReloadMs = 2600, kCalmMs = 5000, kDownMs = 30000, kStaleMs = 2000;
constexpr float kDamage = 11;                           // a 10mm pistol in fair hands
constexpr uint8_t kShoot = 32, kReload = 142;           // animation groups, as real players sent with this pistol
constexpr uint32_t kPistol = 0x0000434F, kCombatArmor = 0x00020420;

float distance(const float* a, const float* b) { return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]); }
// The game's heading: 0 looks along +Y and it grows clockwise.
float heading(float dx, float dy) { return std::atan2(dx, dy); }

}  // namespace

void CompanionBrain::onLeader(const PlayerState& s) {
  const bool moved = leader_ && (leader_->worldspace != s.worldspace || (s.worldspace == 0 && leader_->cell != s.cell) || distance(leader_->pos, s.pos) > 1500);
  leader_ = s;
  if (moved || !placed_) return teleportToLeader();  // a door, or fast travel
  const Point p{s.pos[0], s.pos[1], s.pos[2]};
  if (trail_.empty() || std::hypot(trail_.back().x - p.x, trail_.back().y - p.y) > 30 || std::fabs(trail_.back().z - p.z) > 30) trail_.push_back(p);
  if (trail_.size() > 2000) trail_.pop_front();
}

void CompanionBrain::teleportToLeader() {
  trail_.clear();
  // Each one on its own side, close enough to be on the same floor.
  const float angle = leader_->rotZ + 2.6f + 0.55f * static_cast<float>(index_);
  me_.pos[0] = leader_->pos[0] + std::sin(angle) * 70;
  me_.pos[1] = leader_->pos[1] + std::cos(angle) * 70;
  me_.pos[2] = leader_->pos[2];
  me_.rotZ = leader_->rotZ;
  placed_ = true;
  target_ = 0;
}

void CompanionBrain::onNpcs(const NpcBatch& b, uint64_t nowMs) {
  for (const auto& n : b.npcs)
    if (n.refId == target_ && (n.flags & npcflag::kDead)) ++kills_, target_ = 0;
  npcs_ = b.npcs;
  npcWorld_ = b.worldspace;
  npcCell_ = b.cell;
  npcsAt_ = nowMs;
}

void CompanionBrain::onHit(const CombatMsg& m, uint64_t nowMs) {
  if (downed()) return;
  health_ -= m.health * 0.5f;  // no armor of its own here: take the edge off
  lastHurt_ = nowMs;
  if (health_ > 0) return;
  health_ = 0;
  downedUntil_ = nowMs + kDownMs;
  target_ = 0;
}

void CompanionBrain::onHelp(const InteractMsg& m) {
  if (m.op == InteractOp::Revive && downed()) downedUntil_ = 0, health_ = 50;
  if (m.op == InteractOp::HealStimpak && !downed()) health_ = std::min(100.f, health_ + static_cast<float>(std::max(0, m.caps)));
}

const NpcPose* CompanionBrain::pickTarget() const {
  const NpcPose* best = nullptr;
  float bestDistance = kSight;
  for (const auto& n : npcs_) {
    if (!(n.flags & npcflag::kHostile) || (n.flags & npcflag::kDead) || std::fabs(n.pos[2] - me_.pos[2]) > kSightHeight) continue;
    float d = distance(n.pos, me_.pos);
    if (n.refId == target_) d *= 0.6f;  // finish what it started
    if (d < bestDistance) bestDistance = d, best = &n;
  }
  return best;
}

void CompanionBrain::walk(float dt) {
  me_.moveFlags = 0;
  // How far the leader is along the trail, which is the way to walk.
  float left = 0;
  const float* from = me_.pos;
  Point previous{from[0], from[1], from[2]};
  for (const Point& p : trail_) left += std::hypot(p.x - previous.x, p.y - previous.y), previous = p;
  const float behind = kFollowFirst + kFollowStep * static_cast<float>(index_);
  if (trail_.empty() || left <= behind) return;
  const bool run = left > behind + 120;
  float step = std::min((run ? kRun * (left > 900 ? 1.35f : 1.0f) : kWalk) * dt, left - behind);
  while (step > 0 && !trail_.empty()) {
    const Point& p = trail_.front();
    const float dx = p.x - me_.pos[0], dy = p.y - me_.pos[1], d = std::hypot(dx, dy);
    if (d > 1) me_.rotZ = heading(dx, dy);
    if (d <= step) {
      me_.pos[0] = p.x, me_.pos[1] = p.y, me_.pos[2] = p.z;
      step -= d;
      trail_.pop_front();
    } else {
      const float t = step / d;
      me_.pos[0] += dx * t, me_.pos[1] += dy * t, me_.pos[2] += (p.z - me_.pos[2]) * t;
      step = 0;
    }
  }
  me_.moveFlags = static_cast<uint16_t>(move::kForward | (run ? move::kRunning : move::kWalking));
}

bool CompanionBrain::update(uint64_t nowMs, PlayerState& out, std::vector<CombatMsg>& hits) {
  if (!leader_ || !placed_) return false;
  const float dt = last_ ? std::min(0.25f, static_cast<float>(nowMs - last_) / 1000.f) : 0.f;
  last_ = nowMs;
  if (downed() && nowMs >= downedUntil_) downedUntil_ = 0, health_ = 50;
  if (!downed() && nowMs - lastHurt_ > 8000) health_ = std::min(100.f, health_ + 4 * dt);

  const float toLeader = distance(me_.pos, leader_->pos);
  if (follow && !downed() && toLeader > kLost) teleportToLeader();

  const bool sameSpace = npcWorld_ == leader_->worldspace && (npcWorld_ != 0 || npcCell_ == leader_->cell);
  const NpcPose* enemy = nullptr;
  if (fire && !downed() && sameSpace && nowMs - npcsAt_ < kStaleMs && !(follow && toLeader > kLeaveFight)) enemy = pickTarget();
  if (enemy) {
    if (target_ != enemy->refId) {
      target_ = enemy->refId;
      targetSince_ = nowMs;
      nextShot_ = nowMs + (me_.weaponState ? 400 : kDrawMs) + 130 * static_cast<uint64_t>(index_);  // not all at once
    }
    lastTargetAt_ = nowMs;
    me_.weaponState = 1;
    me_.moveFlags = 0;
    const float dx = enemy->pos[0] - me_.pos[0], dy = enemy->pos[1] - me_.pos[1], dz = enemy->pos[2] - me_.pos[2];
    const float flat = std::hypot(dx, dy);
    me_.rotZ = heading(dx, dy);
    me_.rotX = -std::atan2(dz, std::max(flat, 1.f));
    if (nowMs >= nextShot_) {
      ++me_.weaponActionSeq;
      if (rounds_ == 0) {
        rounds_ = 12;
        me_.weaponAction = kReload;
        nextShot_ = nowMs + kReloadMs;
      } else {
        --rounds_;
        me_.weaponAction = kShoot;
        nextShot_ = nowMs + kShotMs;
        const float chance = std::clamp(0.9f - flat / kSight * 0.6f, 0.3f, 0.9f);
        if (std::uniform_real_distribution<float>(0, 1)(random_) < chance) {
          CombatMsg m;
          m.op = CombatOp::NpcHit;
          m.ref = enemy->refId;
          m.health = kDamage * std::uniform_real_distribution<float>(0.8f, 1.2f)(random_);
          hits.push_back(m);
        }
      }
    }
  } else {
    target_ = 0;
    me_.rotX = 0;
    if (nowMs - lastTargetAt_ > kCalmMs) me_.weaponState = 0;
    if (follow && !downed()) walk(dt);
    else me_.moveFlags = 0;
  }

  me_.timeMs = static_cast<uint32_t>(nowMs);
  me_.worldspace = leader_->worldspace;
  me_.cell = leader_->cell;
  me_.health = static_cast<uint8_t>(std::clamp(health_, 0.f, 100.f) * 2.55f);
  me_.flags = downed() ? pstate::kDowned : 0;
  if (downed()) me_.weaponState = 0, me_.moveFlags = 0;
  out = me_;
  return true;
}

namespace {

uint64_t nowMs() {
  return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

class Companion final : public SessionHooks {
public:
  Companion(const CompanionOptions& o, CompanionOrders& orders) : o_(o), orders_(orders), brain_(o.index, 77u + static_cast<uint32_t>(o.index)), session_(net_, *this) {}

  CompanionResult run() {
    std::string error;
    if (!net_.start(o_.server, o_.port, &error)) {
      LOG_ERROR("%s", error.c_str());
      return result_;
    }
    while (!orders_.quit && !result_.rejected && session_.phase() != Phase::Ended && !gone_) {
      for (auto& e : net_.poll()) {
        if (e.type == NetEvent::Type::Connected) {
          Hello h;
          h.modVersion = kModVersion;
          h.role = Role::Guest;
          h.playerId = "companion-" + o_.name;
          h.playerName = o_.name;
          h.compat = o_.compat;
          session_.onConnected(h);
        } else if (e.type == NetEvent::Type::Message) {
          session_.onMessage(e.data);
        } else {
          session_.onDisconnected();
          gone_ = true;
        }
      }
      session_.update();
      const bool isLive = session_.phase() == Phase::Live;
      if (isLive) live();
      if (o_.report && nowMs() - reported_ >= 500) {
        reported_ = nowMs();
        o_.report(isLive && *doing_ ? doing_ : "connecting", static_cast<int>(brain_.health()), brain_.kills());
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    net_.stop();
    return result_;
  }

private:
  void onWelcome(uint8_t, const std::vector<PlayerInfo>& players) override {
    for (const auto& p : players)
      if (p.isHost) leader_ = p.slot;
  }
  void onPlayerJoined(const PlayerInfo& p) override {
    if (p.isHost) leader_ = p.slot;
  }
  void onRejected(RejectReason, const std::string& detail) override {
    result_.rejected = true;
    result_.rejectDetail = detail;
    LOG_ERROR("not let in: %s", detail.c_str());
  }
  void onPhase(Phase phase, const std::string& detail) override {
    LOG_INFO("phase %s: %s", nameOf(phase), detail.c_str());
    if (phase == Phase::Live) result_.reachedLive = true;
  }
  void onSnapshotReady(std::vector<uint8_t>, uint64_t) override { session_.snapshotLoaded(); }  // no game to load it in
  void onPlayerState(const PlayerState& s) override {
    if (s.slot == leader_) brain_.onLeader(s);
  }
  void onPlayerLook(const PlayerLook& look) override {
    if (look.slot != leader_) return;
    // The leader's own body and face: complete and valid on every PC. Its clothes are its own.
    look_ = look;
    look_->equipped = {kCombatArmor, kPistol};
    look_->pillColor = o_.pillColor;
    lookSent_ = 0;
  }
  void onNpcBatch(const NpcBatch& b) override { brain_.onNpcs(b, nowMs()); }
  void onCombat(const CombatMsg& m) override {
    if (m.op == CombatOp::PlayerHit && m.ref != 0) brain_.onHit(m, nowMs());
  }
  void onInteract(const InteractMsg& m) override { brain_.onHelp(m); }

  void live() {
    const uint64_t t = nowMs();
    if (t - sent_ < 50) return;
    sent_ = t;
    brain_.follow = orders_.follow;
    brain_.fire = orders_.fire;
    PlayerState s;
    std::vector<CombatMsg> hits;
    if (look_ && (!lookSent_ || t - lookSent_ > 10000)) {  // again now and then, for those who join later
      lookSent_ = t;
      session_.sendPlayerLook(*look_);
    }
    if (!brain_.update(t, s, hits)) return;
    session_.sendPlayerState(s);
    ++result_.statesSent;
    for (const auto& h : hits) session_.sendCombat(h), ++result_.hitsSent;
    const char* doing = brain_.downed() ? "down" : brain_.target() ? "fighting" : s.moveFlags ? "following" : orders_.follow ? "waiting" : "staying";
    if (doing != doing_) {
      doing_ = doing;
      LOG_INFO("%s (health %.0f, %d kills)", doing, brain_.health(), brain_.kills());
    }
  }

  const CompanionOptions& o_;
  CompanionOrders& orders_;
  CompanionResult result_;
  CompanionBrain brain_;
  NetClient net_;
  ClientSession session_;
  uint8_t leader_ = kNoSlot;
  std::optional<PlayerLook> look_;
  uint64_t lookSent_ = 0;
  bool gone_ = false;
  uint64_t sent_ = 0, reported_ = 0;
  const char* doing_ = "";
};

}  // namespace

CompanionResult runCompanion(const CompanionOptions& options, CompanionOrders& orders) { return Companion(options, orders).run(); }

}  // namespace fo3coop::bot
