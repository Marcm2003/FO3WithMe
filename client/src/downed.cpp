#include "downed.h"

#include "fo3coop/log.h"
#include "game.h"

using namespace fo3coop;

namespace {

// Health on getting up, as a fraction of the maximum.
constexpr float kUpHealth = 0.3f;
constexpr uint64_t kLogEveryMs = 2000;

}  // namespace

void Downed::frame(uint64_t nowMs, bool active, bool inCutscene, const std::vector<DownedMate>& mates, const TeleportFn& teleport,
                   const NameFn& nameOf, const NotifyFn& notify) {
  void* me = game::playerRef();
  if (!me) return;

  // Down already: held until we are up. Otherwise only with a teammate up to help, and not in a
  // cutscene (a scene that holds the player's controls is the game's).
  setGuard(active && (rules_.down() || (!inCutscene && DownedRules::mayGoDown(mates))));

  if (!active) {
    if (rules_.down()) {
      rules_.reset();
      getUp("the session is over");
    } else if (game::playerHeldDown()) {
      game::releasePlayerDown();
    }
    return;
  }

  const DownedRules::Step step = rules_.update(nowMs, game::playerHeldDown(), mates);
  auto name = [&](uint8_t slot) { return nameOf ? nameOf(slot) : std::string("A teammate"); };
  auto say = [&](const std::string& text) {
    if (notify) notify(text);
  };
  switch (step.action) {
    case DownedRules::Action::None:
      break;
    case DownedRules::Action::WentDown:
      game::holdPlayerControls(true);
      LOG_INFO("downed: down instead of dead (%zu teammate(s) in the session), controls off %02X", mates.size(), game::playerControlsOff());
      say("You are down. A teammate can revive you with a Stimpak.");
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
      // Nothing of ours lets a player who is down go; only a load does, and that resets the rules.
      getUp("no longer held");
      break;
    case DownedRules::Action::Revived:  // only from revive()
      break;
  }

  if (rules_.down()) {
    // Again every frame: a script that gives the controls back (EnablePlayerControls) does not get
    // a player who is down walking.
    game::holdPlayerControls(true);
    if (nowMs - lastLogAt_ >= kLogEveryMs) {
      lastLogAt_ = nowMs;
      float cur = 0, max = 0;
      game::actorHealthPoints(me, cur, max);
      LOG_INFO("downed: down %llu ms, health %.0f/%.0f, life state %u, controls off %02X, %u blow(s) held",
               static_cast<unsigned long long>(nowMs - rules_.downSince()), cur, max, game::lifeState(me), game::playerControlsOff(),
               game::blowsHeld());
    }
  }
}

bool Downed::revive(uint8_t slot, const NameFn& nameOf, const NotifyFn& notify) {
  const DownedRules::Step step = rules_.revive(slot);
  if (step.action != DownedRules::Action::Revived) return false;
  LOG_INFO("downed: slot %u used a Stimpak on us", slot);
  getUp("revived with a Stimpak");
  if (notify) notify((nameOf ? nameOf(slot) : std::string("A teammate")) + " revived you with a Stimpak.");
  return true;
}

void Downed::getUp(const char* why) {
  game::holdPlayerControls(false);
  game::releasePlayerDown();
  void* me = game::playerRef();
  if (!me) return;
  if (game::playerHealthPct() < kUpHealth) game::setActorHealthPct(me, kUpHealth);
  float cur = 0, max = 0;
  game::actorHealthPoints(me, cur, max);
  LOG_INFO("downed: up (%s), health %.0f/%.0f, life state %u, controls off %02X", why, cur, max, game::lifeState(me),
           game::playerControlsOff());
}

void Downed::setGuard(bool want) {
  if (want == guard_) return;
  guard_ = want;
  game::setDownGuard(want);
  LOG_INFO("downed: %s", want ? "a killing blow takes the player down now" : "a killing blow kills the player again");
}

void Downed::beforeSave() {
  if (rules_.down()) game::holdPlayerControls(false);
}

void Downed::afterSave() {
  if (rules_.down()) game::holdPlayerControls(true);
}

void Downed::worldChanged() {
  // The loaded player is whoever the save holds: not down, their controls the save's. The guard
  // stays as it is; frame() sets it again.
  rules_.reset();
  game::forgetHeldControls();
  game::releasePlayerDown();
}
