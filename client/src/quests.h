#pragma once
#include <cstdint>
#include <functional>
#include <vector>

#include "fo3coop/protocol.h"

// Shared quests & objectives (M5).
//
// Hooks the engine's TESQuest / BGSQuestObjective mutation call sites so whenever a player starts
// a quest, advances a stage, displays/completes an objective, or completes a quest, an idempotent
// world event is proposed to the server. Every other player applies the committed event natively,
// so quests and objectives are assigned and updated for the whole group.
class Quests {
public:
  using ProposeFn = std::function<void(fo3coop::EventKind, std::vector<uint8_t>)>;

  void install(ProposeFn propose);
  void setActive(bool active);
  void onEvent(const fo3coop::EventCommit& e, uint8_t mySlot);

private:
  bool active_ = false;
  bool applyingRemote_ = false;
  ProposeFn propose_;
};
