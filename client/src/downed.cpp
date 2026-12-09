#include "downed.h"

#include "fo3coop/log.h"
#include "game.h"

using namespace fo3coop;

namespace {

// The game gets an essential actor up after fEssentialDeathTime (10 s) once its knocked-down
// state lets that timer run. The rules decide instead, so the timer is kept from running out.
constexpr float kHoldDownSeconds = 60.0f;
// Health on getting up, as a fraction of the maximum.
constexpr float kUpHealth = 0.3f;
constexpr uint64_t kLogEveryMs = 2000;

}  // namespace

void Downed::frame(uint64_t nowMs, bool active, bool inCutscene, const std::vector<DownedMate>& mates, const TeleportFn& teleport,
                   const NameFn& nameOf, const NotifyFn& notify) {
  void* me = game::playerRef();
  if (!me) return;
  const uint32_t life = game::lifeState(me);
  const bool engineDown = life == game::kLifeEssentialDown;

  // Down already: the flag stays until we are up. Otherwise only with a teammate up to help, and
  // not in a cutscene (the game will not take a player down while it holds their controls anyway).
  setEssential(active && (rules_.down() || (!inCutscene && DownedRules::mayGoDown(mates))));

  if (!active) {
    if (rules_.down()) {
      rules_.reset();
      getUp("the session is over");
    }
    return;
  }

  const DownedRules::Step step = rules_.update(nowMs, engineDown, mates);
  auto name = [&](uint8_t slot) { return nameOf ? nameOf(slot) : std::string("A teammate"); };
  auto say = [&](const std::string& text) {
    if (notify) notify(text);
  };
  switch (step.action) {
    case DownedRules::Action::None:
      break;
    case DownedRules::Action::WentDown:
      game::setDownTime(me, kHoldDownSeconds);
      LOG_INFO("downed: down instead of dead (%zu teammate(s) in the session)", mates.size());
      say("You are down. A teammate can crouch next to you to help you up.");
      break;
    case DownedRules::Action::Helping:
      LOG_INFO("downed: slot %u is helping", step.slot);
      say(name(step.slot) + " is helping you up...");
      break;
    case DownedRules::Action::HelpedUp:
      getUp("helped up");
      say(name(step.slot) + " helped you up.");
      break;
    case DownedRules::Action::GotUp:
      getUp("down long enough");
      say("You got back up.");
      break;
    case DownedRules::Action::GotUpNextTo:
      getUp("down long enough, nobody around");
      if (teleport && teleport(step.slot)) {
        LOG_INFO("downed: to slot %u", step.slot);
        say("You got back up next to " + name(step.slot) + ".");
      } else {
        say("You got back up.");
      }
      break;
    case DownedRules::Action::UpByGame:
      LOG_INFO("downed: the game got the player up by itself (life state %u)", life);
      if (game::playerHealthPct() < kUpHealth) game::setActorHealthPct(me, kUpHealth);
      break;
  }

  // Alive with the death camera on (slow time, no controls) is a player stuck for good: the game
  // only ever ends it by loading a save. It starts for a player who is down, as for a dead one.
  if (life == game::kLifeAlive && game::deathCamOn() && game::endDeathCam())
    LOG_INFO("downed: the death camera was still on with the player up: ended it");

  if (rules_.down()) {
    game::setDownTime(me, kHoldDownSeconds);
    if (nowMs - lastLogAt_ >= kLogEveryMs) {
      lastLogAt_ = nowMs;
      float cur = 0, max = 0;
      game::actorHealthPoints(me, cur, max);
      LOG_INFO("downed: down %llu ms, life state %u, health %.0f/%.0f, death camera %s",
               static_cast<unsigned long long>(nowMs - rules_.downSince()), life, cur, max, game::deathCamOn() ? "on" : "off");
    }
  }
}

void Downed::getUp(const char* why) {
  void* me = game::playerRef();
  if (!me) return;
  const bool woke = game::wakeEssential(me);
  if (game::playerHealthPct() < kUpHealth) game::setActorHealthPct(me, kUpHealth);
  const bool cam = game::endDeathCam();
  LOG_INFO("downed: up (%s)%s, life state %u%s", why, woke ? "" : ", the game had the player up already", game::lifeState(me),
           cam ? ", death camera ended" : "");
}

void Downed::setEssential(bool want) {
  const int cur = game::playerEssential();
  if (cur < 0) return;
  if (want && cur == 0) {
    if (game::setPlayerEssential(true)) {
      flagOurs_ = true;
      LOG_INFO("downed: a killing blow takes the player down now (essential)");
    }
  } else if (!want && cur == 1 && flagOurs_) {
    if (game::setPlayerEssential(false)) {
      flagOurs_ = false;
      LOG_INFO("downed: a killing blow kills the player again");
    }
  }
  // Essential already and not by us (a mod, a quest): not ours to touch.
}

void Downed::beforeSave() {
  if (!flagOurs_ || game::playerEssential() != 1) return;
  if (game::setPlayerEssential(false)) clearedForSave_ = true;
}

void Downed::afterSave() {
  if (!clearedForSave_) return;
  clearedForSave_ = false;
  game::setPlayerEssential(true);
}

void Downed::worldChanged() {
  // The flag may or may not have come back with the loaded base form; frame() sets it again when
  // it should be on. flagOurs_ stays: a base form a load left untouched still carries our bit.
  rules_.reset();
  clearedForSave_ = false;
}
