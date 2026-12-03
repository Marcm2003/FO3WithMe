#include "dialogue.h"

#include <windows.h>

#include <cstring>

#include "fo3coop/log.h"
#include "game.h"
#include "patch.h"

using namespace fo3coop;

namespace {

// docs/RE-NOTES.md, "Shared / Spectated Dialogue".
constexpr uintptr_t kOpenDialogCall = 0x0061CB17;
constexpr uintptr_t kOpenDialogFn = 0x00619B60;
constexpr uintptr_t kSelectTopicCall = 0x0063F002;
constexpr uintptr_t kSelectTopicFn = 0x0063D290;
constexpr uintptr_t kSubtitleSetCall = 0x0063E88C;
constexpr uintptr_t kTileSetStringFn = 0x00BF11A0;

constexpr uint32_t kTileTraitString = 0x0FC4;
constexpr uintptr_t kFormRefId = 0x0C;
constexpr size_t kMaxStoredLines = 12;

using OpenDialogFn = void*(__cdecl*)(void* speaker, void* a2, void* a3);
using SelectTopicFn = void(__thiscall*)(void* dialog, void* menuTopic);
using TileSetStringFn = void(__thiscall*)(void* tile, uint32_t traitId, const char* text, uint32_t propagate);

OpenDialogFn gOpenDialogNext = nullptr;
SelectTopicFn gSelectTopicNext = nullptr;
TileSetStringFn gSubtitleSetNext = nullptr;
Dialogue* gDlg = nullptr;

constexpr ULONGLONG kBusyNoticeEveryMs = 5000;
uint32_t gBusyNoticeNpc = 0;
ULONGLONG gBusyNoticeAt = 0;

uint32_t refIdUnsafe(void* ref) {
  return ref ? *reinterpret_cast<const uint32_t*>(reinterpret_cast<uintptr_t>(ref) + kFormRefId) : 0;
}

uint32_t refIdGuarded(void* ref) {
  __try {
    return refIdUnsafe(ref);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return 0;
  }
}

size_t readTopicPromptUnsafe(void* menuTopic, char* buf, size_t cap) {
  if (!menuTopic || cap == 0) return 0;
  buf[0] = '\0';
  const char* s = *reinterpret_cast<const char* const*>(menuTopic);
  if (!s || !s[0]) return 0;
  size_t n = std::strlen(s);
  if (n >= cap) n = cap - 1;
  std::memcpy(buf, s, n);
  buf[n] = '\0';
  return n;
}

size_t readTopicPromptGuarded(void* menuTopic, char* buf, size_t cap) {
  __try {
    return readTopicPromptUnsafe(menuTopic, buf, cap);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return 0;
  }
}

std::string readTopicPrompt(void* menuTopic) {
  char buf[512] = {};
  const size_t n = readTopicPromptGuarded(menuTopic, buf, sizeof buf);
  return std::string(buf, n);
}

size_t copyStrUnsafe(const char* src, char* buf, size_t cap) {
  if (!src || !src[0] || cap == 0) return 0;
  size_t n = std::strlen(src);
  if (n >= cap) n = cap - 1;
  std::memcpy(buf, src, n);
  buf[n] = '\0';
  return n;
}

size_t copyStrGuardedRaw(const char* src, char* buf, size_t cap) {
  __try {
    return copyStrUnsafe(src, buf, cap);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return 0;
  }
}

std::string copyStrGuarded(const char* src) {
  char buf[kMaxTalkText] = {};
  const size_t n = copyStrGuardedRaw(src, buf, sizeof buf);
  return std::string(buf, n);
}

std::string clampLen(std::string s, size_t maxLen) {
  if (s.size() > maxLen) s.resize(maxLen);
  return s;
}

}  // namespace

void* __cdecl onOpenDialogHook(void* speaker, void* a2, void* a3) {
  if (gDlg && gDlg->active_ && speaker) {
    const uint32_t npcId = refIdGuarded(speaker);
    if (npcId) {
      if (gDlg->isPuppetRef_ && gDlg->isPuppetRef_(npcId)) {
        if (gDlg->onPuppetActivate_) gDlg->onPuppetActivate_(npcId);
        return nullptr;  // never open empty NPC dialogue on a teammate's puppet
      }
      std::string holder, npcName;
      if (gDlg->isNpcBusy(npcId, holder, npcName)) {
        // The game asks again every frame while the conversation stays refused (100+ times a
        // second): say it once per NPC every few seconds instead of flooding the HUD queue.
        const ULONGLONG now = GetTickCount64();
        if (npcId != gBusyNoticeNpc || now - gBusyNoticeAt >= kBusyNoticeEveryMs) {
          gBusyNoticeNpc = npcId;
          gBusyNoticeAt = now;
          if (npcName.empty()) npcName = game::refName(speaker);
          if (npcName.empty()) npcName = "NPC";
          const std::string msg = npcName + " is busy talking to " + holder + ".";
          LOG_INFO("dialogue: blocked open on %08X (%s)", npcId, msg.c_str());
          game::notify(msg.c_str(), 4.5f);
        }
        return nullptr;
      }
      void* menu = gOpenDialogNext(speaker, a2, a3);
      if (menu) {
        std::string name = game::refName(speaker);
        if (name.empty()) name = "NPC";
        gDlg->onLocalOpen(npcId, name);
      }
      return menu;
    }
  }
  return gOpenDialogNext(speaker, a2, a3);
}

void __fastcall onSelectTopicHook(void* dialog, void* /*edx*/, void* menuTopic) {
  if (gDlg && gDlg->active_ && gDlg->localNpcId_ != 0) {
    const std::string prompt = readTopicPrompt(menuTopic);
    if (!prompt.empty()) gDlg->onLocalPlayerChoice(prompt);
  }
  gSelectTopicNext(dialog, menuTopic);
}

void __fastcall onSubtitleSetHook(void* tile, void* /*edx*/, uint32_t traitId, const char* text, uint32_t prop) {
  if (gDlg && gDlg->active_ && gDlg->localNpcId_ != 0 && traitId == kTileTraitString && text) {
    const std::string line = copyStrGuarded(text);
    if (!line.empty()) gDlg->onLocalNpcLine(line);
  }
  gSubtitleSetNext(tile, traitId, text, prop);
}

void Dialogue::install(SendTalkFn sendTalk, NameLookupFn nameOf, PuppetTalkFn onPuppetTalk, IsPuppetRefFn isPuppetRef,
                       OnPuppetActivateFn onPuppetActivate, IsSlotNearbyFn isSlotNearby) {
  sendTalk_ = std::move(sendTalk);
  nameOf_ = std::move(nameOf);
  onPuppetTalk_ = std::move(onPuppetTalk);
  isPuppetRef_ = std::move(isPuppetRef);
  onPuppetActivate_ = std::move(onPuppetActivate);
  isSlotNearby_ = std::move(isSlotNearby);
  gDlg = this;

  gOpenDialogNext = reinterpret_cast<OpenDialogFn>(
      patch::hookCall(kOpenDialogCall, reinterpret_cast<void*>(&onOpenDialogHook), kOpenDialogFn, "dialog-open"));
  gSelectTopicNext = reinterpret_cast<SelectTopicFn>(
      patch::hookCall(kSelectTopicCall, reinterpret_cast<void*>(&onSelectTopicHook), kSelectTopicFn, "dialog-topic"));
  gSubtitleSetNext = reinterpret_cast<TileSetStringFn>(
      patch::hookCall(kSubtitleSetCall, reinterpret_cast<void*>(&onSubtitleSetHook), kTileSetStringFn, "dialog-subtitle"));
}

void Dialogue::setActive(bool active) {
  if (active_ && !active) reset();
  active_ = active;
}

bool Dialogue::isNpcBusy(uint32_t npcRefId, std::string& holderName, std::string& npcName) const {
  auto it = remote_.find(npcRefId);
  if (it == remote_.end()) return false;
  holderName = it->second.playerName;
  npcName = it->second.npcName;
  return true;
}

void Dialogue::onLocalOpen(uint32_t npcRefId, const std::string& npcName) {
  if (localNpcId_ && localNpcId_ != npcRefId && sendTalk_) {
    sendTalk_({0, TalkKind::End, localNpcId_, 0, "", ""});
  }
  localNpcId_ = npcRefId;
  localNpcName_ = clampLen(npcName, kMaxNameLen * 2);
  lastNpcLine_.clear();
  LOG_INFO("dialogue: started talking to %s (%08X)", localNpcName_.c_str(), localNpcId_);
  if (sendTalk_) sendTalk_({0, TalkKind::Begin, localNpcId_, 0, localNpcName_, ""});
}

void Dialogue::onLocalPlayerChoice(const std::string& text) {
  if (!localNpcId_ || !sendTalk_) return;
  const std::string clean = clampLen(text, kMaxTalkText);
  LOG_INFO("dialogue: player chose \"%s\"", clean.c_str());
  sendTalk_({0, TalkKind::Line, localNpcId_, 1, "", clean});
}

void Dialogue::onLocalNpcLine(const std::string& text) {
  if (!localNpcId_ || !sendTalk_) return;
  const std::string clean = clampLen(text, kMaxTalkText);
  if (clean == lastNpcLine_) return;
  lastNpcLine_ = clean;
  LOG_INFO("dialogue: NPC said \"%s\"", clean.c_str());
  sendTalk_({0, TalkKind::Line, localNpcId_, 0, "", clean});
}

void Dialogue::frame() {
  if (!active_) return;
  if (localNpcId_ != 0 && game::activeDialogNpc() == 0) {
    LOG_INFO("dialogue: finished talking to %s (%08X)", localNpcName_.c_str(), localNpcId_);
    if (sendTalk_) sendTalk_({0, TalkKind::End, localNpcId_, 0, "", ""});
    localNpcId_ = 0;
    localNpcName_.clear();
    lastNpcLine_.clear();
  }
}

void Dialogue::onTalk(const Talk& t) {
  const std::string playerName = nameOf_ ? nameOf_(t.slot) : ("Player " + std::to_string(t.slot));
  switch (t.kind) {
    case TalkKind::Begin: {
      RemoteConversation& conv = remote_[t.npc];
      conv.slot = t.slot;
      conv.playerName = playerName;
      conv.npcName = t.npcName.empty() ? "NPC" : t.npcName;
      conv.lines.clear();
      focusedRemoteNpc_ = t.npc;
      LOG_INFO("dialogue: %s started talking to %s (%08X)", conv.playerName.c_str(), conv.npcName.c_str(), t.npc);
      if (!isSlotNearby_ || isSlotNearby_(t.slot)) {
        game::notify((conv.playerName + " is talking to " + conv.npcName + ".").c_str(), 4.0f);
      }
      if (onPuppetTalk_) onPuppetTalk_(t.slot, t.npc, conv.npcName);
      break;
    }
    case TalkKind::Line: {
      auto it = remote_.find(t.npc);
      if (it == remote_.end()) break;
      auto& conv = it->second;
      const bool isPlayer = t.speaker == 1;
      conv.lines.push_back({isPlayer, isPlayer ? conv.playerName : conv.npcName, t.text});
      if (conv.lines.size() > kMaxStoredLines) conv.lines.erase(conv.lines.begin());
      focusedRemoteNpc_ = t.npc;
      LOG_INFO("dialogue: [%s -> %s] %s: %s", conv.playerName.c_str(), conv.npcName.c_str(),
               isPlayer ? conv.playerName.c_str() : conv.npcName.c_str(), t.text.c_str());
      break;
    }
    case TalkKind::End: {
      auto it = remote_.find(t.npc);
      if (it != remote_.end()) {
        const uint8_t slot = it->second.slot;
        LOG_INFO("dialogue: %s finished talking to %s (%08X)", it->second.playerName.c_str(), it->second.npcName.c_str(), t.npc);
        remote_.erase(it);
        if (onPuppetTalk_) onPuppetTalk_(slot, 0, "");
      }
      if (focusedRemoteNpc_ == t.npc) focusedRemoteNpc_ = remote_.empty() ? 0 : remote_.begin()->first;
      break;
    }
    case TalkKind::Busy: {
      const std::string npcName = t.npcName.empty() ? localNpcName_ : t.npcName;
      const std::string msg = (npcName.empty() ? "NPC" : npcName) + " is busy talking to " + playerName + ".";
      LOG_INFO("dialogue: server reported busy on %08X (%s)", t.npc, msg.c_str());
      if (localNpcId_ == t.npc) {
        game::closeDialogMenu();
        localNpcId_ = 0;
        localNpcName_.clear();
        lastNpcLine_.clear();
      }
      game::notify(msg.c_str(), 4.5f);
      break;
    }
  }
}

void Dialogue::onPlayerLeft(uint8_t slot) {
  for (auto it = remote_.begin(); it != remote_.end();) {
    if (it->second.slot == slot) {
      const uint32_t npc = it->first;
      it = remote_.erase(it);
      if (focusedRemoteNpc_ == npc) focusedRemoteNpc_ = 0;
      if (onPuppetTalk_) onPuppetTalk_(slot, 0, "");
    } else {
      ++it;
    }
  }
  if (focusedRemoteNpc_ == 0 && !remote_.empty()) focusedRemoteNpc_ = remote_.begin()->first;
}

void Dialogue::reset() {
  if (localNpcId_ != 0 && sendTalk_) {
    sendTalk_({0, TalkKind::End, localNpcId_, 0, "", ""});
  }
  localNpcId_ = 0;
  localNpcName_.clear();
  lastNpcLine_.clear();
  for (const auto& [npc, conv] : remote_) {
    if (onPuppetTalk_) onPuppetTalk_(conv.slot, 0, "");
  }
  remote_.clear();
  focusedRemoteNpc_ = 0;
}

Overlay::DialogueBanner Dialogue::overlayBanner() const {
  Overlay::DialogueBanner b;
  if (remote_.empty()) return b;
  auto canShow = [this](const RemoteConversation& c) { return !isSlotNearby_ || isSlotNearby_(c.slot); };
  auto it = remote_.find(focusedRemoteNpc_);
  if (it == remote_.end() || !canShow(it->second)) {
    it = remote_.end();
    for (auto cand = remote_.begin(); cand != remote_.end(); ++cand) {
      if (canShow(cand->second)) {
        it = cand;
        break;
      }
    }
    if (it == remote_.end()) return b;
  }
  b.active = true;
  b.playerName = it->second.playerName;
  b.npcName = it->second.npcName;
  b.lines = it->second.lines;
  return b;
}
