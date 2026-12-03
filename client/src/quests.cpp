#include "quests.h"

#include <windows.h>

#include "fo3coop/log.h"
#include "fo3coop/quest_sync.h"
#include "game.h"
#include "patch.h"

using namespace fo3coop;

namespace {

// docs/RE-NOTES.md, "Shared Quests".
constexpr uintptr_t kQuestSetStageFn = 0x0055C9C0;
constexpr uintptr_t kQuestSetStageCall1 = 0x00524FE3;  // Cmd_SetStage_Execute (call)
constexpr uintptr_t kQuestSetStageJmp2 = 0x00546221;   // tail-jmp wrapper (jmp)

constexpr uintptr_t kQuestSetRunningFn = 0x0055C690;
constexpr uintptr_t kQuestStartCall = 0x00525047;      // Cmd_StartQuest_Execute
constexpr uintptr_t kQuestObjStartCall = 0x00547891;   // BGSQuestObjective::SetStatus auto-start

constexpr uintptr_t kQuestSetCompletedFn = 0x0055C6B0;
constexpr uintptr_t kQuestCompleteCall1 = 0x005250E7;  // Cmd_CompleteQuest_Execute
constexpr uintptr_t kQuestCompleteCall2 = 0x0055E76E;  // internal quest completion

constexpr uintptr_t kObjSetStatusFn = 0x00547860;
constexpr uintptr_t kObjCompCall1 = 0x0052DB8D;        // Cmd_SetObjectiveCompleted (set)
constexpr uintptr_t kObjCompCall2 = 0x0052DB9A;        // Cmd_SetObjectiveCompleted (clear)
constexpr uintptr_t kObjDispCall1 = 0x0052DC74;        // Cmd_SetObjectiveDisplayed (set)
constexpr uintptr_t kObjDispCall2 = 0x0052DC81;        // Cmd_SetObjectiveDisplayed (clear)

constexpr uintptr_t kFormRefId = 0x0C;
constexpr uintptr_t kQuestCurrentStage = 0x60;  // uint8_t currentStage (RE: TESQuest::SetStage 0x0055CA09)
constexpr uintptr_t kObjIndex = 0x04;
constexpr uintptr_t kObjQuest = 0x10;

using SetStageFn = bool(__thiscall*)(void* quest, uint16_t stage);
using SetBoolFn = void(__thiscall*)(void* quest, bool value);
using SetStatusFn = void(__thiscall*)(void* obj, uint32_t status);

SetStageFn gSetStageNext1 = nullptr;
SetStageFn gSetStageNext2 = nullptr;
SetBoolFn gSetRunningNext1 = nullptr;
SetBoolFn gSetRunningNext2 = nullptr;
SetBoolFn gSetCompletedNext1 = nullptr;
SetBoolFn gSetCompletedNext2 = nullptr;
SetStatusFn gObjStatusNext[4] = {};

struct HookState {
  bool active = false;
  int applyingRemoteDepth = 0;
  QuestStageTracker stageTracker;
  Quests::ProposeFn propose;
} gQ;

uint32_t readFormIdUnsafe(void* form) {
  return form ? *reinterpret_cast<const uint32_t*>(reinterpret_cast<uintptr_t>(form) + kFormRefId) : 0;
}

uint32_t readFormId(void* form) {
  __try {
    return readFormIdUnsafe(form);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return 0;
  }
}

uint16_t readQuestStageUnsafe(void* quest) {
  return quest ? *reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(quest) + kQuestCurrentStage) : 0u;
}

uint16_t readQuestStage(void* quest) {
  __try {
    return readQuestStageUnsafe(quest);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return 0u;
  }
}

bool readObjInfoUnsafe(void* obj, uint32_t& questId, uint32_t& index) {
  if (!obj) return false;
  const auto p = reinterpret_cast<uintptr_t>(obj);
  index = *reinterpret_cast<const uint32_t*>(p + kObjIndex);
  void* quest = *reinterpret_cast<void* const*>(p + kObjQuest);
  questId = readFormIdUnsafe(quest);
  return questId != 0;
}

bool readObjInfo(void* obj, uint32_t& questId, uint32_t& index) {
  __try {
    return readObjInfoUnsafe(obj, questId, index);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
}

void publishStage(void* quest, uint16_t prevStage, uint16_t stage) {
  if (!gQ.active || gQ.applyingRemoteDepth > 0 || !gQ.propose) return;
  const uint32_t qid = readFormId(quest);
  if (!qid) return;
  if (!gQ.stageTracker.shouldPublishLocal(qid, prevStage, stage)) return;
  LOG_INFO("quest: local SetStage %08X -> %u (was %u)", qid, stage, prevStage);
  gQ.propose(EventKind::QuestStage, QuestStageEvent{qid, stage}.encode());
}

void publishStart(void* quest) {
  if (!gQ.active || gQ.applyingRemoteDepth > 0 || !gQ.propose) return;
  const uint32_t qid = readFormId(quest);
  if (!qid) return;
  LOG_INFO("quest: local StartQuest %08X", qid);
  gQ.propose(EventKind::QuestStart, QuestIdEvent{qid}.encode());
}

void publishComplete(void* quest) {
  if (!gQ.active || gQ.applyingRemoteDepth > 0 || !gQ.propose) return;
  const uint32_t qid = readFormId(quest);
  if (!qid) return;
  LOG_INFO("quest: local CompleteQuest %08X", qid);
  gQ.propose(EventKind::QuestComplete, QuestIdEvent{qid}.encode());
}

void publishObjective(void* obj, QuestObjectiveOp op, bool value) {
  if (!gQ.active || gQ.applyingRemoteDepth > 0 || !gQ.propose) return;
  uint32_t qid = 0, idx = 0;
  if (!readObjInfo(obj, qid, idx)) return;
  LOG_INFO("quest: local objective %08X #%u %s=%d", qid, idx, op == QuestObjectiveOp::Displayed ? "displayed" : "completed", value ? 1 : 0);
  gQ.propose(EventKind::QuestObjective, QuestObjectiveEvent{qid, idx, op, value}.encode());
}

bool __fastcall onSetStage1(void* quest, void* /*edx*/, uint16_t stage) {
  const uint16_t prevStage = readQuestStage(quest);
  const bool ok = gSetStageNext1(quest, stage);
  if (ok) publishStage(quest, prevStage, stage);
  return ok;
}

bool __fastcall onSetStage2(void* quest, void* /*edx*/, uint16_t stage) {
  const uint16_t prevStage = readQuestStage(quest);
  const bool ok = gSetStageNext2(quest, stage);
  if (ok) publishStage(quest, prevStage, stage);
  return ok;
}

void __fastcall onSetRunning1(void* quest, void* /*edx*/, bool running) {
  gSetRunningNext1(quest, running);
  if (running) publishStart(quest);
}

void __fastcall onSetRunning2(void* quest, void* /*edx*/, bool running) {
  gSetRunningNext2(quest, running);
  if (running) publishStart(quest);
}

void __fastcall onSetCompleted1(void* quest, void* /*edx*/, bool completed) {
  gSetCompletedNext1(quest, completed);
  if (completed) publishComplete(quest);
}

void __fastcall onSetCompleted2(void* quest, void* /*edx*/, bool completed) {
  gSetCompletedNext2(quest, completed);
  if (completed) publishComplete(quest);
}

void __fastcall onObjCompSet(void* obj, void* /*edx*/, uint32_t status) {
  gObjStatusNext[0](obj, status);
  publishObjective(obj, QuestObjectiveOp::Completed, (status & 2u) != 0);
}

void __fastcall onObjCompClear(void* obj, void* /*edx*/, uint32_t status) {
  gObjStatusNext[1](obj, status);
  publishObjective(obj, QuestObjectiveOp::Completed, false);
}

void __fastcall onObjDispSet(void* obj, void* /*edx*/, uint32_t status) {
  gObjStatusNext[2](obj, status);
  publishObjective(obj, QuestObjectiveOp::Displayed, (status & 1u) != 0);
}

void __fastcall onObjDispClear(void* obj, void* /*edx*/, uint32_t status) {
  gObjStatusNext[3](obj, status);
  publishObjective(obj, QuestObjectiveOp::Displayed, false);
}

struct RemoteGuard {
  int& depth;
  explicit RemoteGuard(int& d) : depth(d) { ++depth; }
  ~RemoteGuard() { --depth; }
};

}  // namespace

void Quests::install(ProposeFn propose) {
  propose_ = std::move(propose);
  gQ.propose = propose_;

  gSetStageNext1 = reinterpret_cast<SetStageFn>(patch::hookCall(kQuestSetStageCall1, reinterpret_cast<void*>(&onSetStage1), kQuestSetStageFn, "quest-stage-1"));
  gSetStageNext2 = reinterpret_cast<SetStageFn>(patch::hookJmp(kQuestSetStageJmp2, reinterpret_cast<void*>(&onSetStage2), kQuestSetStageFn, "quest-stage-2"));
  gSetRunningNext1 = reinterpret_cast<SetBoolFn>(patch::hookCall(kQuestStartCall, reinterpret_cast<void*>(&onSetRunning1), kQuestSetRunningFn, "quest-start-1"));
  gSetRunningNext2 = reinterpret_cast<SetBoolFn>(patch::hookCall(kQuestObjStartCall, reinterpret_cast<void*>(&onSetRunning2), kQuestSetRunningFn, "quest-start-2"));
  gSetCompletedNext1 = reinterpret_cast<SetBoolFn>(patch::hookCall(kQuestCompleteCall1, reinterpret_cast<void*>(&onSetCompleted1), kQuestSetCompletedFn, "quest-complete-1"));
  gSetCompletedNext2 = reinterpret_cast<SetBoolFn>(patch::hookCall(kQuestCompleteCall2, reinterpret_cast<void*>(&onSetCompleted2), kQuestSetCompletedFn, "quest-complete-2"));
  gObjStatusNext[0] = reinterpret_cast<SetStatusFn>(patch::hookCall(kObjCompCall1, reinterpret_cast<void*>(&onObjCompSet), kObjSetStatusFn, "quest-obj-comp-1"));
  gObjStatusNext[1] = reinterpret_cast<SetStatusFn>(patch::hookCall(kObjCompCall2, reinterpret_cast<void*>(&onObjCompClear), kObjSetStatusFn, "quest-obj-comp-2"));
  gObjStatusNext[2] = reinterpret_cast<SetStatusFn>(patch::hookCall(kObjDispCall1, reinterpret_cast<void*>(&onObjDispSet), kObjSetStatusFn, "quest-obj-disp-1"));
  gObjStatusNext[3] = reinterpret_cast<SetStatusFn>(patch::hookCall(kObjDispCall2, reinterpret_cast<void*>(&onObjDispClear), kObjSetStatusFn, "quest-obj-disp-2"));
}

void Quests::setActive(bool active) {
  active_ = active;
  gQ.active = active;
}

void Quests::reset() { gQ.stageTracker.reset(); }

void Quests::onEvent(const EventCommit& e, uint8_t mySlot) {
  if (e.origin == mySlot) return;  // already ran locally
  const auto kind = static_cast<EventKind>(e.kind);
  RemoteGuard guard(gQ.applyingRemoteDepth);

  switch (kind) {
    case EventKind::QuestStart: {
      QuestIdEvent q;
      if (QuestIdEvent::decode(e.payload, q)) {
        const bool ok = game::setQuestRunning(q.questId, true);
        LOG_INFO("quest: remote StartQuest %08X from slot %u (%s)", q.questId, e.origin, ok ? "ok" : "failed");
      }
      break;
    }
    case EventKind::QuestStage: {
      QuestStageEvent q;
      if (QuestStageEvent::decode(e.payload, q)) {
        const uint16_t curStage = game::getQuestStage(q.questId);
        if (!gQ.stageTracker.shouldApplyRemote(q.questId, curStage, q.stage)) {
          LOG_INFO("quest: skipped remote SetStage %08X -> %u from slot %u (current=%u)", q.questId, q.stage, e.origin, curStage);
          break;
        }
        const bool ok = game::setQuestStage(q.questId, q.stage);
        LOG_INFO("quest: remote SetStage %08X -> %u from slot %u (was %u, %s)", q.questId, q.stage, e.origin, curStage, ok ? "ok" : "failed");
      }
      break;
    }
    case EventKind::QuestComplete: {
      QuestIdEvent q;
      if (QuestIdEvent::decode(e.payload, q)) {
        const bool ok = game::setQuestCompleted(q.questId, true);
        LOG_INFO("quest: remote CompleteQuest %08X from slot %u (%s)", q.questId, e.origin, ok ? "ok" : "failed");
      }
      break;
    }
    case EventKind::QuestObjective: {
      QuestObjectiveEvent q;
      if (QuestObjectiveEvent::decode(e.payload, q)) {
        const bool ok = game::setQuestObjective(q.questId, q.index, q.op, q.value);
        LOG_INFO("quest: remote objective %08X #%u %s=%d from slot %u (%s)", q.questId, q.index,
                 q.op == QuestObjectiveOp::Displayed ? "displayed" : "completed", q.value ? 1 : 0, e.origin, ok ? "ok" : "failed");
      }
      break;
    }
    default:
      break;
  }
}
