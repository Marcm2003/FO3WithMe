#pragma once
#include <cstdint>
#include <unordered_map>

namespace fo3coop {

// Monotonic per-quest stage gate used by Quests to prevent SetStage echo/ping-pong loops.
// In Fallout 3, TESQuest::SetStage re-executes a stage's result script every time it is called
// (even when `stage <= currentStage`), so repeated script ticks or lower stages must neither be
// published over the network nor re-applied from remote peers.
class QuestStageTracker {
public:
  // True only when a local SetStage genuinely advanced past both the quest's previous engine
  // stage and the highest stage already synced for this quest in the current loaded world.
  bool shouldPublishLocal(uint32_t questId, uint16_t prevStage, uint16_t newStage) {
    if (questId == 0 || newStage <= prevStage) return false;
    auto& high = maxStage_[questId];
    if (newStage <= high) return false;
    high = newStage;
    return true;
  }

  // True only when a remote SetStage advances past both the local quest's current engine stage
  // and the highest stage already synced/applied for this quest.
  bool shouldApplyRemote(uint32_t questId, uint16_t currentStage, uint16_t remoteStage) {
    if (questId == 0 || remoteStage <= currentStage) return false;
    auto& high = maxStage_[questId];
    if (remoteStage <= high) return false;
    high = remoteStage;
    return true;
  }

  void reset() { maxStage_.clear(); }

private:
  std::unordered_map<uint32_t, uint16_t> maxStage_;
};

}  // namespace fo3coop
