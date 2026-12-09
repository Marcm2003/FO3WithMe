#pragma once
#include <cstdint>
#include <vector>

#include "fo3coop/protocol.h"

namespace fo3coop {

// A teammate as a downed player sees them, from their latest PlayerState.
struct DownedMate {
  uint8_t slot = kNoSlot;
  bool down = false;       // down themselves
  bool sameSpace = false;  // in our space (same interior cell, or near us in the same worldspace)
  float distance = 0;      // game units; only meaningful with sameSpace
  bool crouching = false;
};

// Downed instead of dead (0.2.3): when a player who would have died is down, who helps them up
// (a Stimpak, or crouching next to them), and when and where they get up on their own. No game calls: the client tells this whether a
// killing blow has the player down and carries out what this decides.
class DownedRules {
public:
  static constexpr uint64_t kDownMs = 30000;       // down this long without help: up anyway
  static constexpr uint64_t kHelpMs = 2000;        // a teammate crouching next to you this long helps you up
  static constexpr float kHelpUnits = 150.0f;      // "next to you": about 2 m
  static constexpr float kAroundUnits = 1500.0f;   // a teammate this close: up where you are; else next to one

  // A player may go down instead of dying only while a teammate is still up to help.
  static bool mayGoDown(const std::vector<DownedMate>& mates);

  enum class Action {
    None,
    WentDown,     // a killing blow just took the player down
    Helping,      // `slot` started helping (crouching next to us)
    HelpedUp,     // `slot` helped us up: get up now
    GotUp,        // down long enough: get up where we are
    GotUpNextTo,  // down long enough and nobody around: get up next to `slot`
    UpByGame,     // the player is no longer held down without us getting them up
    Revived,      // `slot` used a Stimpak on us: get up now
  };
  struct Step {
    Action action = Action::None;
    uint8_t slot = kNoSlot;
  };

  // Once per frame. `heldDown`: a killing blow has the player down (held at 1 health).
  // HelpedUp, GotUp and GotUpNextTo leave the rules up already: the caller gets the player up.
  Step update(uint64_t nowMs, bool heldDown, const std::vector<DownedMate>& mates);
  // `slot` used a Stimpak on us. Revived, and the rules up already, when we are down; else None.
  Step revive(uint8_t slot);

  bool down() const { return down_; }
  uint64_t downSince() const { return downAt_; }
  void reset();

private:
  bool down_ = false;
  uint64_t downAt_ = 0;
  uint8_t helper_ = kNoSlot;
  uint64_t helpSince_ = 0;
};

inline bool DownedRules::mayGoDown(const std::vector<DownedMate>& mates) {
  for (const auto& m : mates)
    if (!m.down) return true;
  return false;
}

inline DownedRules::Step DownedRules::update(uint64_t nowMs, bool heldDown, const std::vector<DownedMate>& mates) {
  if (!down_) {
    if (!heldDown) return {};
    down_ = true;
    downAt_ = nowMs;
    helper_ = kNoSlot;
    return {Action::WentDown, kNoSlot};
  }
  if (!heldDown) {
    reset();
    return {Action::UpByGame, kNoSlot};
  }

  // Whoever is helping keeps helping while they stay; otherwise the first teammate next to us.
  const DownedMate* helper = nullptr;
  for (const auto& m : mates) {
    if (m.down || !m.sameSpace || !m.crouching || m.distance > kHelpUnits) continue;
    if (!helper || m.slot == helper_) helper = &m;
  }
  if (helper) {
    if (helper->slot != helper_) {
      helper_ = helper->slot;
      helpSince_ = nowMs;
      return {Action::Helping, helper_};
    }
    if (nowMs - helpSince_ >= kHelpMs) {
      const uint8_t slot = helper_;
      reset();
      return {Action::HelpedUp, slot};
    }
    return {};
  }
  helper_ = kNoSlot;

  if (nowMs - downAt_ < kDownMs) return {};
  reset();
  for (const auto& m : mates)
    if (!m.down && m.sameSpace && m.distance <= kAroundUnits) return {Action::GotUp, kNoSlot};
  for (const auto& m : mates)
    if (!m.down) return {Action::GotUpNextTo, m.slot};
  return {Action::GotUp, kNoSlot};
}

inline DownedRules::Step DownedRules::revive(uint8_t slot) {
  if (!down_) return {};
  reset();
  return {Action::Revived, slot};
}

inline void DownedRules::reset() {
  down_ = false;
  downAt_ = 0;
  helper_ = kNoSlot;
  helpSince_ = 0;
}

}  // namespace fo3coop
