// fo3coop_fose.dll — the FOSE plugin. Loaded into every Fallout 3 start; does nothing unless the
// launcher started this game for a session (FO3COOP_ROLE in the environment).
//
// Threads: FOSE calls Query/Load and its messages on the game's main thread. The plugin's tick
// runs there too: from the frame hook (once per frame, before the game's frame), with a timer as
// fallback while no frames run. Everything that touches the game happens in the tick or in the
// save hook. Networking lives on NetClient's thread.

#include <windows.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <string>

#include "clock.h"
#include "combat.h"
#include "deaths.h"
#include "dev_multi.h"
#include "devkit.h"
#include "dialogue.h"
#include "doors.h"
#include "leveled.h"
#include "locks.h"
#include "downed.h"
#include "fo3coop/game_files.h"
#include "fo3coop/log.h"
#include "fo3coop/net_client.h"
#include "fo3coop/remote_tracker.h"
#include "fo3coop/session.h"
#include "fo3coop/version.h"
#include "fo3coop/world_presence.h"
#include "fose_abi.h"
#include "game.h"
#include "interact.h"
#include "native_ui.h"
#include "npcs.h"
#include "overlay.h"
#include "patch.h"
#include "props.h"
#include "puppets.h"
#include "quests.h"
#include "visuals.h"

using namespace fo3coop;

namespace {

struct Config {
  Role role = Role::Guest;
  std::string server;
  std::string hostToken;
  std::string playerId;
  std::string playerName;
  std::string eventsFile;
  uint32_t pillColor = 0;  // 0 = auto, else 0x00RRGGBB
};

uint32_t parseHexColor(const std::string& raw) {
  if (raw.empty() || raw == "auto" || raw == "AUTO" || raw == "0") return 0u;
  const char* p = raw.c_str();
  if (*p == '#') ++p;
  if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) p += 2;
  char* end = nullptr;
  const unsigned long val = std::strtoul(p, &end, 16);
  if (end == p || *end != '\0') return 0u;
  return static_cast<uint32_t>(val & 0x00FFFFFFu);
}

std::optional<Config> readConfig() {
  const std::string role = files::env("FO3COOP_ROLE");
  if (role != "host" && role != "guest") return std::nullopt;
  Config c;
  c.role = role == "host" ? Role::Host : Role::Guest;
  c.server = files::env("FO3COOP_SERVER");
  c.hostToken = files::env("FO3COOP_HOST_TOKEN");
  c.playerName = files::env("FO3COOP_PLAYER_NAME");
  c.playerId = files::env("FO3COOP_PLAYER_ID");
  c.eventsFile = files::env("FO3COOP_EVENTS");
  c.pillColor = parseHexColor(files::env("FO3COOP_PLAYER_COLOR"));
  if (c.playerName.empty()) c.playerName = "Player";
  if (c.playerName.size() > kMaxNameLen) c.playerName.resize(kMaxNameLen);
  if (c.playerId.empty()) c.playerId = "local-" + c.playerName;
  if (c.server.empty()) c.server = "127.0.0.1:" + std::to_string(kDefaultPort);
  return c;
}

std::string jsonEscape(const std::string& s) {
  std::string out;
  for (unsigned char ch : s) {
    if (ch == '"' || ch == '\\') {
      out += '\\';
      out += static_cast<char>(ch);
    } else if (ch < 0x20) {
      char buf[8];
      std::snprintf(buf, sizeof buf, "\\u%04x", ch);
      out += buf;
    } else {
      out += static_cast<char>(ch);
    }
  }
  return out;
}

ULONGLONG nowMs() { return GetTickCount64(); }

const char* foseMessageName(uint32_t type) {
  using M = fose::FOSEMessagingInterface;
  switch (type) {
    case M::kMessage_PostLoad: return "PostLoad";
    case M::kMessage_ExitGame: return "ExitGame";
    case M::kMessage_ExitToMainMenu: return "ExitToMainMenu";
    case M::kMessage_LoadGame: return "LoadGame";
    case M::kMessage_SaveGame: return "SaveGame";
    case M::kMessage_Precompile: return "Precompile";
    case M::kMessage_PreLoadGame: return "PreLoadGame";
    case M::kMessage_ExitGame_Console: return "ExitGame_Console";
    case M::kMessage_PostLoadGame: return "PostLoadGame";
    case M::kMessage_PostPostLoad: return "PostPostLoad";
    case M::kMessage_RuntimeScriptError: return "RuntimeScriptError";
    case M::kMessage_DeleteGame: return "DeleteGame";
    case M::kMessage_RenameGame: return "RenameGame";
    case M::kMessage_RenameNewGame: return "RenameNewGame";
    case M::kMessage_NewGame: return "NewGame";
    case M::kMessage_DeleteGameName: return "DeleteGameName";
    case M::kMessage_RenameGameName: return "RenameGameName";
    case M::kMessage_RenameNewGameName: return "RenameNewGameName";
    default: return "Unknown";
  }
}

class Coop final : public SessionHooks {
public:
  explicit Coop(Config c) : cfg_(std::move(c)) {}

  void start(uint32_t foseVersion) {
    // Hashing ~350 MB of plugins takes a moment: off the main thread, so the game starts at once.
    profile_ = std::async(std::launch::async, [foseVersion] {
      ProfileResult r;
      if (auto dir = files::findGameDir())
        r.profile = files::buildCompatProfile(*dir, foseVersion, &r.error);
      else
        r.error = "cannot find the Fallout 3 folder";
      return r;
    });
  }

  void installFeatureHooks() {
    Visuals::init();
    game::installAnimHooks();
    if (!game::installWeaponActionHooks()) LOG_ERROR("anim: no weapon action hook; firing and reloading will not be shared");
    if (!combat::install()) LOG_ERROR("combat: no hit hook; hits between worlds will not be shared");
    if (!game::installLeveledHook()) LOG_ERROR("leveled: no hook on the game's leveling; guests' leveled actors keep their own picks");
    if (!game::installDownedHook()) LOG_ERROR("downed: no hook on the player's health loss; a killing blow kills, teammate or not");
    if (!game::installReviveHooks()) LOG_ERROR("downed: no Revive hooks; a Stimpak cannot get a teammate who is down up (crouching still can)");
    if (!game::installVatsHook()) LOG_ERROR("vats: no hook on entering V.A.T.S.; it stays on in co-op and stops time in that world only");
    NativeUI::install();
    Overlay::install();
    quests_.install([this](EventKind kind, std::vector<uint8_t> payload) { session_.proposeEvent(kind, std::move(payload)); });
    dialogue_.install(
        [this](const Talk& t) { session_.sendTalk(t); },
        [this](uint8_t slot) { return playerNameOf(slot); },
        [this](uint8_t slot, uint32_t npcRefId, const std::string& npcName) { puppets_.setTalkingNpc(slot, npcRefId, npcName); },
        [this](uint32_t refId) { return puppets_.isPuppetRef(refId); },
        [this](uint32_t refId) {
          const uint8_t slot = puppets_.slotForPuppetRef(refId);
          if (slot != kNoSlot) interact_.onActivatePlayer(slot, nowMs());
        },
        [this](uint8_t slot) { return hasLastPlayer_ && puppets_.isSlotNearby(slot, lastPlayer_); });
    Interact::Callbacks icb;
    icb.sendInteract = [this](const InteractMsg& m) { session_.sendInteract(m); };
    icb.sendParty = [this](const PartyMsg& m) { session_.sendParty(m); };
    icb.nameOf = [this](uint8_t slot) { return playerNameOf(slot); };
    icb.puppetRefOf = [this](uint8_t slot) { return puppets_.refIdForSlot(slot); };
    icb.onRemoteEmote = [this](uint8_t slot) { puppets_.triggerEmote(slot, nowMs()); };
    icb.mySlot = [this]() { return session_.slot(); };
    icb.partyOf = [this](uint8_t slot) { return partyOf(slot); };
    icb.pendingPartyInviteFrom = [this]() { return pendingInviteFrom_; };
    icb.clearPendingPartyInvite = [this]() { pendingInviteFrom_ = 0; };
    icb.onRevived = [this](uint8_t slot) {
      return downed_.revive(slot, [this](uint8_t s) { return playerNameOf(s); }, [this](const std::string& text) { notify(text, 6.0f); });
    };
    interact_.init(std::move(icb));
  }

  // `frame`: called from the frame hook, at the start of a frame — the game may be touched.
  // Otherwise (the fallback timer while no frames run: minimised, device lost) only the network
  // is serviced.
  void tick(bool frame) {
    if (failed_ || stopped_) return;
    if (!netStarted_ && !startNet()) return;

    for (auto& e : net_.poll()) {
      switch (e.type) {
        case NetEvent::Type::Connected:
          LOG_INFO("connected to %s", cfg_.server.c_str());
          session_.onConnected(hello());
          break;
        case NetEvent::Type::Message:
          session_.onMessage(e.data);
          break;
        case NetEvent::Type::Disconnected:
          LOG_WARN("disconnected from %s", cfg_.server.c_str());
          session_.onDisconnected();
          break;
      }
    }
    session_.update();
    if (!frame) return;

    const ULONGLONG now = nowMs();
    game::PlayerSnapshot p;
    const bool hasCell = game::readPlayer(p) && p.cellId != 0;
    if (hasCell) {
      lastPlayer_ = p;
      hasLastPlayer_ = true;
    } else {
      hasLastPlayer_ = false;
    }
    if (world_.pollEnteredWorld(now, hasCell, game::isAtMainMenu(), game::isLoadingMenuOpen())) {
      resetWorldState();
      LOG_INFO("in the world (new game): cell %08X ws %08X", p.cellId, p.worldspaceId);
    }

    const bool inWorld = world_.worldLoaded() && hasCell;
    if (session_.isHost() && session_.connected()) {
      // M0/M1: no world sync — everyone plays their own save and sees the others (ROADMAP).
      session_.setHostStatus({inWorld, inWorld, false, "ghosts"});
    }

    const bool live = session_.phase() == Phase::Live;
    const bool active = inWorld && live;
    quests_.setActive(active);
    dialogue_.setActive(active);

    if (active && now - lastState_ >= 50) {
      lastState_ = now;
      PlayerState s;
      s.timeMs = static_cast<uint32_t>(now);
      s.worldspace = p.worldspaceId;
      s.cell = p.cellId;
      for (int i = 0; i < 3; ++i) s.pos[i] = p.pos[i];
      s.rotX = p.rot[0];
      s.rotZ = p.rot[2];
      s.moveFlags = p.moveFlags;
      s.weaponState = p.weaponState;
      const float hp = game::playerHealthPct();
      s.health = hp < 0.0f ? uint8_t{255} : static_cast<uint8_t>(hp * 255.0f + 0.5f);
      s.flags = static_cast<uint8_t>((pvpEnabled_ ? pstate::kPvp : 0) | (downed_.down() ? pstate::kDowned : 0));
      const auto action = game::lastWeaponAction(game::refIdOf(game::playerRef()));
      s.weaponAction = action.group;
      s.weaponActionSeq = action.seq;
      // What the others' copies of us are told to play (capped: an automatic weapon is chatty).
      if (action.seq != sentActionSeq_ && action.group != kNoWeaponAction && actionLogs_ < 60) {
        ++actionLogs_;
        LOG_INFO("you: weapon action %u (seq %u)", action.group, action.seq);
      }
      sentActionSeq_ = action.seq;
      session_.sendPlayerState(s);
    }

    // Mirror local player's appearance & worn gear reliably whenever it changes.
    if (active && (!lookSent_ || now - lastLookPoll_ >= 500)) {
      lastLookPoll_ = now;
      PlayerLook cur;
      if (game::readPlayerLook(cur)) {
        cur.slot = 0;
        cur.pillColor = cfg_.pillColor;
        if (!lookSent_ || !(cur == sentLook_)) {
          sentLook_ = cur;
          lookSent_ = true;
          session_.sendPlayerLook(cur);
          LOG_INFO("sent look: female=%d race=%08X hair=%08X scale=%.2f equipped=%zu", cur.female ? 1 : 0, cur.race, cur.hair, cur.scale,
                   cur.equipped.size());
        }
      }
    }

    const bool inCutscene = inWorld && game::isInCutscene();
    dialogue_.frame();
    interact_.frame(active, inCutscene, now);
    puppets_.frame(now, active && puppetsEnabled_, p);
    // A Stimpak for a teammate who is down: "Revive" on their puppet, and the player using it.
    game::setRevivable(active && puppetsEnabled_ ? puppets_.downRefIds() : std::vector<uint32_t>{});
    if (const uint32_t revived = game::takeReviveRequest(); revived && active)
      interact_.onRevivePlayer(puppets_.slotForPuppetRef(revived), now);
    npcs_.frame(now, active && puppetsEnabled_, session_.isHost(), inCutscene, p, game::activeDialogNpc(), session_.slot(),
                [this](uint8_t slot) { return puppets_.refIdForSlot(slot); }, [this](const NpcBatch& batch) { session_.sendNpcBatch(batch); });
    deaths_.frame(now, active && !inCutscene, session_.slot(), game::activeDialogNpc(),
                  [this](uint8_t slot) { return puppets_.refIdForSlot(slot); },
                  [this](EventKind kind, std::vector<uint8_t> payload) { session_.proposeEvent(kind, std::move(payload)); });
    doors_.frame(now, active && !inCutscene,
                 [this](EventKind kind, std::vector<uint8_t> payload) { session_.proposeEvent(kind, std::move(payload)); });
    locks_.frame(now, active && !inCutscene,
                 [this](EventKind kind, std::vector<uint8_t> payload) { session_.proposeEvent(kind, std::move(payload)); });
    leveled_.frame(
        now, active && !inCutscene, session_.isHost(), game::activeDialogNpc(),
        [this](EventKind kind, std::vector<uint8_t> payload) { session_.proposeEvent(kind, std::move(payload)); },
        [this](uint32_t refId) { npcs_.rebuilt(refId); });
    props_.frame(
        now, active && !inCutscene, [this](EventKind kind, std::vector<uint8_t> payload) { session_.proposeEvent(kind, std::move(payload)); },
        [this](const PropMotion& m) { session_.sendPropMotion(m); });
    downed_.frame(now, active, inCutscene, downedMates(p, inWorld), [this](uint8_t slot) { return teleportToTeammate(slot); },
                  [this](uint8_t slot) { return playerNameOf(slot); }, [this](const std::string& text) { notify(text, 6.0f); });
    // 0.2.7: the host's clock and sky for everyone, and no V.A.T.S. while someone else is here:
    // it would stop time in this world only.
    clock_.frame(now, active, session_.isHost(), p, [this](const WorldClock& c) { session_.sendWorldClock(c); },
                 [this](const std::string& text) { notify(text, 5.0f); });
    game::setVatsBlocked(active && !remote_.empty());
    if (game::takeVatsRefused()) {
      LOG_INFO("vats: refused, someone else is in the game");
      if (now - vatsNoticeAt_ >= 4000) {
        vatsNoticeAt_ = now;
        notify("V.A.T.S. is off in co-op: it would stop time in your world only.");
      }
    }
    combatActive_ = active && puppetsEnabled_;
    {
      combat::View cv;
      cv.active = combatActive_;
      cv.isHost = session_.isHost();
      cv.mySlot = session_.slot();
      cv.myPvp = pvpEnabled_;
      puppets_.combatView(cv.puppetSlots, cv.pvpSlots);
      cv.steered = npcs_.steered();
      cv.authoritative = npcs_.authoritative();
      combat::setView(std::move(cv));
    }
    combat::sensePuppets(now);
    for (const auto& hit : combat::takeOutgoing()) session_.sendCombat(hit);
    const auto tags = active ? puppets_.overlayTags(p) : std::vector<Puppets::TagInfo>{};

    NativeUI::PartyView partyView;
    partyView.mySlot = session_.slot();
    partyView.myPartyId = partyOf(session_.slot());
    partyView.pendingInviteFrom = pendingInviteFrom_;
    partyView.pendingInviteName = pendingInviteFrom_ ? playerNameOf(pendingInviteFrom_) : std::string{};
    partyView.slotParty = parties_;

    NativeUI::Options uiOpts;
    uiOpts.questSyncEnabled = questSyncEnabled_;
    uiOpts.showNametags = showNametags_;
    uiOpts.showDialogueBox = showDialogueBox_;
    uiOpts.pvpEnabled = pvpEnabled_;

    const Overlay::DialogueBanner dlgBanner = active ? dialogue_.overlayBanner() : Overlay::DialogueBanner{};
    NativeUI::frame(active, tags, partyView, uiOpts, dlgBanner);
    Overlay::update(active, showNametags_, showDialogueBox_, tags, dlgBanner);

    // Handle user actions from the native Pip-Boy DATA -> Online tab and Display Settings menu.
    const Overlay::PendingActions overlayActions = Overlay::consumeActions();
    const NativeUI::Actions uiActions = NativeUI::consumeActions();

    if (overlayActions.toggleVisuals) {
      HWND hwnd = overlayActions.gameHwnd ? static_cast<HWND>(overlayActions.gameHwnd) : GetForegroundWindow();
      Visuals::toggle(hwnd);
      const auto vs = Visuals::status();
      notify(std::string("Remaster Graphics: ") + (vs.enabled ? "ON" : "OFF"));
    }
    if (uiActions.toggleQuestSync) {
      questSyncEnabled_ = !questSyncEnabled_;
      notify(std::string("Quest Sync: ") + (questSyncEnabled_ ? (partyOf(session_.slot()) ? "Party" : "On") : "Off"));
    }
    if (uiActions.toggleNametags) {
      showNametags_ = !showNametags_;
      notify(std::string("Player Nametags: ") + (showNametags_ ? "On" : "Off"));
    }
    if (uiActions.toggleDialogueBox) {
      showDialogueBox_ = !showDialogueBox_;
      notify(std::string("Shared Dialogue Box: ") + (showDialogueBox_ ? "On" : "Off"));
    }
    if (uiActions.togglePvp) {
      pvpEnabled_ = !pvpEnabled_;
      LOG_INFO("PvP %s", pvpEnabled_ ? "on" : "off");
      notify(pvpEnabled_ ? "PvP: On. You can hurt and be hurt by players who also have it on." : "PvP: Off. Players cannot hurt you.");
    }
    if (active && uiActions.partyCreate) {
      session_.sendParty(PartyMsg{PartyOp::Create, 0, 0, {}});
    }
    if (active && uiActions.partyLeave) {
      session_.sendParty(PartyMsg{PartyOp::Leave, 0, 0, {}});
    }
    if (active && uiActions.partyInviteSlot != 0) {
      session_.sendParty(PartyMsg{PartyOp::Invite, 0, uiActions.partyInviteSlot, {}});
      notify("Invited " + playerNameOf(uiActions.partyInviteSlot) + " to your party.");
    }
    if (active && uiActions.partyKickSlot != 0) {
      session_.sendParty(PartyMsg{PartyOp::Kick, 0, uiActions.partyKickSlot, {}});
    }
    if (active && uiActions.partyAcceptFrom != 0) {
      pendingInviteFrom_ = 0;
      session_.sendParty(PartyMsg{PartyOp::Accept, 0, uiActions.partyAcceptFrom, {}});
    }
    if (active && uiActions.partyDeclineFrom != 0) {
      pendingInviteFrom_ = 0;
      session_.sendParty(PartyMsg{PartyOp::Decline, 0, uiActions.partyDeclineFrom, {}});
    }
    if (active && uiActions.teleportSlot != 0) {
      if (inCutscene) {
        notify("Cannot fast travel during a cutscene.");
      } else {
        uint32_t ws = 0, cell = 0;
        float pos[3] = {0, 0, 0}, yaw = 0;
        std::string name;
        if (puppets_.teleportTarget(uiActions.teleportSlot, ws, cell, pos, yaw, name)) {
          const auto pre = game::readUiDiag();
          LOG_INFO("teleport requested to slot %u (%s) ws=%08X cell=%08X | ctrl=%02X pbState=%u pbOpen=%u menuMode=%u pbVis=%d",
                   uiActions.teleportSlot, name.c_str(), ws, cell, pre.disabledControls, pre.pipboyState, pre.pipboyIsOpen, pre.menuMode,
                   pre.pipboyMenuVis ? 1 : 0);
          game::cancelFastTravel();
          pendingTeleport_ = PendingTeleport{uiActions.teleportSlot, name, now, false};
        }
      }
    }

    if (pendingTeleport_) {
      auto& t = *pendingTeleport_;
      const ULONGLONG waited = now - t.requestedAt;
      uint32_t ws = 0, cell = 0;
      float pos[3] = {0, 0, 0}, yaw = 0;
      const bool haveTarget = puppets_.teleportTarget(t.slot, ws, cell, pos, yaw, t.name);
      int result = 0;
      if (!active || inCutscene) {
        LOG_INFO("teleport cancelled (active=%d cutscene=%d)", active ? 1 : 0, inCutscene ? 1 : 0);
        game::cancelFastTravel();
        pendingTeleport_.reset();
      } else if (!t.armed) {
        // The Pip-Boy lowers first; Fallout 3 then calls back into game.cpp, which queues the
        // teleport exactly like a map fast travel. Mid-animation the request waits a frame.
        const int r = haveTarget ? game::beginFastTravel(ws, cell, pos, yaw) : -1;
        if (r > 0) {
          t.armed = true;
          result = game::takeFastTravelResult();
        } else if (r < 0 || waited >= 5000) {
          result = -1;
        }
      } else {
        if (haveTarget) game::updateFastTravelTarget(ws, cell, pos, yaw);
        result = game::takeFastTravelResult();
        if (result == 0 && waited >= 8000) {
          game::cancelFastTravel();
          result = -1;
        }
      }
      if (pendingTeleport_ && result != 0) {
        const auto post = game::readUiDiag();
        LOG_INFO("teleport to slot %u (%s) ws=%08X cell=%08X (%.0f, %.0f, %.0f) after %llu ms: %s | ctrl=%02X pbState=%u pbOpen=%u menuMode=%u",
                 t.slot, t.name.c_str(), ws, cell, pos[0], pos[1], pos[2], static_cast<unsigned long long>(waited),
                 result > 0 ? "queued" : (t.armed ? "refused" : "pip-boy busy"), post.disabledControls, post.pipboyState, post.pipboyIsOpen,
                 post.menuMode);
        notify(result > 0 ? ("Fast traveling to " + t.name + ".") : ("Could not fast travel to " + t.name + "."));
        if (result > 0) teleportDiagAt_ = now + 1500;
        pendingTeleport_.reset();
      }
    }

    if (teleportDiagAt_ != 0 && now >= teleportDiagAt_) {
      teleportDiagAt_ = 0;
      const auto settled = game::readUiDiag();
      LOG_INFO("teleport settled: ctrl=%02X pbState=%u pbOpen=%u menuMode=%u pbVis=%d anyMenu=%d", settled.disabledControls,
               settled.pipboyState, settled.pipboyIsOpen, settled.menuMode, settled.pipboyMenuVis ? 1 : 0, settled.anyMenuOpen ? 1 : 0);
    }

    ++frames_;
    if (now - lastReport_ >= 5000) {
      if (inWorld)
        LOG_INFO("me: cell %08X ws %08X at (%.0f, %.0f, %.0f) move=%04X weap=%u life=%u ctrl=%02X | rtt %u ms | %.0f fps", p.cellId,
                 p.worldspaceId, p.pos[0], p.pos[1], p.pos[2], p.moveFlags, p.weaponState, game::lifeState(game::playerRef()),
                 game::playerControlsOff(), net_.rttMs(), lastReport_ ? frames_ * 1000.0 / static_cast<double>(now - lastReport_) : 0.0);
      for (const auto& [slot, s] : remote_) {
        const auto it = session_.players().find(slot);
        LOG_INFO("player %u (%s): cell %08X at (%.0f, %.0f, %.0f)", slot, it == session_.players().end() ? "?" : it->second.name.c_str(),
                 s.cell, s.pos[0], s.pos[1], s.pos[2]);
      }
      puppets_.report();
      {
        uint32_t outside[8];
        const size_t n = game::actorsOutsideCells(outside, 8);
        std::string ids;
        for (size_t i = 0; i < n; ++i) {
          char buf[12];
          std::snprintf(buf, sizeof buf, " %08X", outside[i]);
          ids += buf;
        }
        if (ids != lastOutsideCells_) LOG_INFO("refs: actors near us in no cell list:%s", ids.empty() ? " none" : ids.c_str());
        lastOutsideCells_ = ids;
      }
      lastReport_ = now;
      frames_ = 0;
    }
  }

  // Puppets only with the save hook in place: without it they could be written into saves.
  void enablePuppets(bool on) { puppetsEnabled_ = on; }

  // Right before the game writes a save (save hook): puppets must never end up in it, nor the
  // controls a player who is down has lost.
  void beforeSave() {
    LOG_INFO("saving: removing puppets and releasing synced NPCs first");
    interact_.reset();
    npcs_.releaseAll();
    puppets_.despawnAll("saving");
    downed_.beforeSave();
    clock_.beforeSave();
  }
  // For the DevKit's `status` (devkit.h): key=value pairs.
  std::string devkitStatus() const {
    game::PlayerSnapshot p{};
    const bool have = game::readPlayer(p);
    char buf[256];
    std::snprintf(buf, sizeof buf, "role=%s phase=%s players=%zu cell=%08X ws=%08X x=%.0f y=%.0f z=%.0f",
                  cfg_.role == Role::Host ? "host" : "guest", nameOf(session_.phase()), remote_.size() + 1,
                  have ? p.cellId : 0u, have ? p.worldspaceId : 0u, p.pos[0], p.pos[1], p.pos[2]);
    return buf;
  }

  // Right after the save is written.
  void afterSave() { downed_.afterSave(); }

  // The other players as a downed player sees them (0.2.3).
  std::vector<DownedMate> downedMates(const game::PlayerSnapshot& me, bool inWorld) const {
    std::vector<DownedMate> mates;
    for (const auto& [slot, s] : remote_) {
      DownedMate m;
      m.slot = slot;
      m.down = (s.flags & pstate::kDowned) != 0;
      m.crouching = (s.moveFlags & move::kSneaking) != 0;
      MotionFrame f;
      f.valid = true;
      f.worldspace = s.worldspace;
      f.cell = s.cell;
      for (int i = 0; i < 3; ++i) f.pos[i] = s.pos[i];
      m.sameSpace = inWorld && isSameSpace(f, me.worldspaceId, me.cellId, me.pos);
      const float dx = s.pos[0] - me.pos[0], dy = s.pos[1] - me.pos[1], dz = s.pos[2] - me.pos[2];
      m.distance = std::sqrt(dx * dx + dy * dy + dz * dz);
      mates.push_back(m);
    }
    return mates;
  }

  bool teleportToTeammate(uint8_t slot) {
    uint32_t worldspace = 0, cell = 0;
    float pos[3] = {0, 0, 0};
    float yaw = 0;
    std::string name;
    if (!puppets_.teleportTarget(slot, worldspace, cell, pos, yaw, name)) return false;
    return game::teleportPlayerTo(worldspace, cell, pos, yaw);
  }

  void resetWorldState() {
    lookSent_ = false;
    game::cancelFastTravel();
    pendingTeleport_.reset();
    teleportDiagAt_ = 0;
    NativeUI::reset();
    interact_.reset();
    npcs_.reset();
    deaths_.worldChanged();
    doors_.worldChanged();
    locks_.worldChanged();
    leveled_.worldChanged();
    props_.worldChanged();
    clock_.worldChanged();
    downed_.worldChanged();
    puppets_.worldChanged();
    quests_.reset();
    dialogue_.reset();
  }

  void onGameMessage(uint32_t type, void* data) {
    // FOSE 1.3b2 never sends PreLoadGame/PostLoadGame (their handlers have no callers). Loading
    // any save sends LoadGame (data: the .fos path) after the game has read it, then NewGame too
    // when the save has no .fose cosave; starting a new game from the pause menu can deliver
    // ExitToMainMenu after or without NewGame, so tick() also polls WorldPresence::pollEnteredWorld.
    using M = fose::FOSEMessagingInterface;
    LOG_INFO("fose message: %u (%s) [worldLoaded=%d]", type, foseMessageName(type), world_.worldLoaded() ? 1 : 0);
    switch (type) {
      case M::kMessage_LoadGame:
        world_.onLoadGame();
        resetWorldState();
        LOG_INFO("save loaded: %s", data ? static_cast<const char*>(data) : "?");
        break;
      case M::kMessage_NewGame:
        if (!world_.worldLoaded()) LOG_INFO("new game");
        world_.onNewGame();
        resetWorldState();
        break;
      case M::kMessage_ExitToMainMenu:
        world_.onExitToMainMenu(nowMs());
        hasLastPlayer_ = false;
        resetWorldState();
        Overlay::update(false, showNametags_, showDialogueBox_, {}, {});
        LOG_INFO("back to the main menu");
        break;
      case M::kMessage_ExitGame:
      case M::kMessage_ExitGame_Console:
        shutdown();
        break;
      default:
        break;
    }
  }

  void shutdown() {
    if (stopped_) return;
    stopped_ = true;
    LOG_INFO("game exiting: closing the session");
    quests_.setActive(false);
    dialogue_.setActive(false);
    npcs_.releaseAll();
    Overlay::shutdown();
    net_.stop();
  }

  // ——— SessionHooks ———

  void onWelcome(uint8_t slot, const std::vector<PlayerInfo>& players) override {
    LOG_INFO("welcome: slot %u, %zu player(s)", slot, players.size());
    event("connected", slot, cfg_.playerName);
    std::string others;
    for (const auto& pl : players) {
      if (pl.slot == slot) continue;
      others += (others.empty() ? "" : ", ") + pl.name;
      puppets_.setName(pl.slot, pl.name);
    }
    notify(others.empty() ? "FO3 Co-op: connected. Waiting for friends." : "FO3 Co-op: connected with " + others + ".");
  }

  void onRejected(RejectReason reason, const std::string& detail) override {
    LOG_WARN("rejected (%s): %s", nameOf(reason), detail.c_str());
    event("rejected", 0, detail);
    notify("FO3 Co-op: can't join. " + detail.substr(0, detail.find('\n')), 10.0f);
  }

  void onPlayerJoined(const PlayerInfo& p) override {
    LOG_INFO("%s joined (slot %u)", p.name.c_str(), p.slot);
    puppets_.setName(p.slot, p.name);
    event("joining", p.slot, p.name);
    notify(p.name + " joined the game.");
  }

  void onPlayerLeft(const PlayerInfo& p) override {
    LOG_INFO("%s left (slot %u)", p.name.c_str(), p.slot);
    remote_.erase(p.slot);
    parties_.erase(p.slot);
    if (pendingInviteFrom_ == p.slot) pendingInviteFrom_ = 0;
    interact_.onPlayerLeft(p.slot);
    dialogue_.onPlayerLeft(p.slot);
    puppets_.onPlayerLeft(p.slot);
    event("left", p.slot, p.name);
    notify(p.name + " left the game.");
  }

  void onPhase(Phase phase, const std::string& detail) override {
    LOG_INFO("phase %s: %s", nameOf(phase), detail.c_str());
    if (phase == Phase::Live) {
      lookSent_ = false;  // send our appearance immediately upon going Live
      if (!session_.isHost()) event("synced", session_.slot(), cfg_.playerName);
    } else {
      interact_.reset();
      npcs_.reset();
      puppets_.despawnAll("session not live");
      dialogue_.reset();
    }
    // A new session starts from nothing; catch-up then replays the deaths, doors, locks, leveled picks and props already announced.
    if (phase == Phase::Handshake || phase == Phase::Ended) {
      deaths_.reset();
      doors_.reset();
      locks_.reset();
      leveled_.reset();
      props_.reset();
      clock_.reset();
    }
    if (phase == Phase::Ended) {
      remote_.clear();
      parties_.clear();
      pendingInviteFrom_ = 0;
      event(detail.find("left") != std::string::npos ? "host-left" : "host-lost", 0, detail);
      if (!detail.empty()) notify("FO3 Co-op: " + detail, 8.0f);
    }
  }

  void onPlayerState(const PlayerState& s) override {
    const auto prev = remote_.find(s.slot);
    if (prev == remote_.end()) {
      LOG_INFO("first state from slot %u", s.slot);
    } else {
      if ((prev->second.flags ^ s.flags) & pstate::kPvp)
        notify(playerNameOf(s.slot) + ((s.flags & pstate::kPvp) ? " turned PvP on." : " turned PvP off."));
      if ((prev->second.flags ^ s.flags) & pstate::kDowned)
        notify(playerNameOf(s.slot) + ((s.flags & pstate::kDowned) ? " is down! Revive them with a Stimpak." : " is back up."), 6.0f);
    }
    remote_[s.slot] = s;
    puppets_.onState(s, nowMs());
  }

  void onPlayerLook(const PlayerLook& look) override { puppets_.onLook(look); }

  void onTalk(const Talk& t) override { dialogue_.onTalk(t); }

  void onNpcBatch(const NpcBatch& batch) override { npcs_.onBatch(batch, nowMs()); }

  void onPropMotion(const PropMotion& m) override { props_.onMotion(m, nowMs()); }

  void onWorldClock(const WorldClock& c) override { clock_.onClock(c, nowMs()); }

  void onParty(const PartyMsg& m) override {
    switch (m.op) {
      case PartyOp::Sync: {
        const uint8_t prevMyParty = partyOf(session_.slot());
        parties_.clear();
        for (const auto& e : m.members) parties_[e.slot] = e.partyId;
        const uint8_t nextMyParty = partyOf(session_.slot());
        if (prevMyParty != nextMyParty) {
          if (nextMyParty == 0)
            notify("You left the party (Solo mode).");
          else if (nextMyParty == session_.slot())
            notify("Party created. Invite teammates in Pip-Boy DATA -> Online.");
          else
            notify("Joined " + playerNameOf(nextMyParty) + "'s party.");
        }
        break;
      }
      case PartyOp::Invite:
        pendingInviteFrom_ = m.fromSlot;
        notify(playerNameOf(m.fromSlot) + " invited you to a party (Pip-Boy DATA -> Online).", 6.0f);
        break;
      case PartyOp::Decline:
        notify(playerNameOf(m.fromSlot) + " declined your party invite.");
        break;
      case PartyOp::Kick:
        notify("You were removed from the party.");
        break;
      default:
        break;
    }
  }

  void onInteract(const InteractMsg& m) override { interact_.onMessage(m, nowMs()); }

  void onCombat(const CombatMsg& m) override {
    if (!combatActive_) return;  // loading, a cutscene, or no world: the hit is lost, as in their world it would miss
    switch (m.op) {
      case CombatOp::NpcHit: {
        // A guest hit one of the NPCs we stream: deal it here, where the NPC lives.
        if (!session_.isHost() || !npcs_.authoritative().count(m.ref)) return;
        void* npc = game::findRef(m.ref);
        if (!npc || game::isActorDead(npc)) return;
        // The guest's puppet is the attacker the NPC turns on; a companion's hit credits nobody.
        void* attacker = game::findRef(puppets_.refIdForSlot(m.fromSlot));
        combat::noteAttacker(m.ref, (m.flags & hitflag::kCompanion) ? kNoSlot : m.fromSlot);
        if (m.limb != kNoLimb) game::damageLimb(npc, m.limb, m.limbDamage, attacker);
        if (m.health > 0.0f || m.fatigue > 0.0f) game::applyHit(npc, m.health, m.fatigue, attacker);
        break;
      }
      case CombatOp::PlayerHit: {
        void* me = game::playerRef();
        if (!me) return;
        void* attacker = nullptr;
        if (m.ref != 0) {
          // One of the host's NPCs hit us there. Only the host speaks for its NPCs.
          const auto it = session_.players().find(m.fromSlot);
          if (it == session_.players().end() || !it->second.isHost) return;
          attacker = game::findRef(m.ref);
        } else {
          // PvP: both must still have it on.
          const auto it = remote_.find(m.fromSlot);
          if (!pvpEnabled_ || it == remote_.end() || !(it->second.flags & pstate::kPvp)) return;
          attacker = game::findRef(puppets_.refIdForSlot(m.fromSlot));
        }
        if (m.limb != kNoLimb) game::damageLimb(me, m.limb, m.limbDamage, attacker);
        if (m.health > 0.0f || m.fatigue > 0.0f) game::applyHit(me, m.health, m.fatigue, attacker);
        break;
      }
    }
  }

  void onEvent(const EventCommit& e) override {
    // Deaths, doors, locks, leveled picks and props are everyone's, whatever the party or the quest setting.
    if (e.kind == static_cast<uint16_t>(EventKind::ActorDead)) {
      deaths_.onEvent(e, session_.slot());
      return;
    }
    if (e.kind == static_cast<uint16_t>(EventKind::DoorOpen)) {
      doors_.onEvent(e, session_.slot());
      return;
    }
    if (e.kind == static_cast<uint16_t>(EventKind::Lock)) {
      locks_.onEvent(e, session_.slot());
      return;
    }
    if (e.kind == static_cast<uint16_t>(EventKind::LeveledPick)) {
      leveled_.onEvent(e, session_.isHost());
      return;
    }
    if (e.kind == static_cast<uint16_t>(EventKind::PropRest)) {
      props_.onEvent(e, session_.slot());
      return;
    }
    if (!questSyncEnabled_) return;
    // Party-scoped quest sharing: players in a party only share quests with their own party;
    // solo players only share with other solo players (unless Quest Sync is turned Off).
    if (e.origin != session_.slot() && partyOf(e.origin) != partyOf(session_.slot())) return;
    quests_.onEvent(e, session_.slot());
  }

  void onSnapshotRequested(uint32_t transferId) override {
    session_.abortSnapshot(transferId, "world sync is not available yet");
  }

private:
  struct ProfileResult {
    std::optional<CompatProfile> profile;
    std::string error;
  };

  bool startNet() {
    if (!profile_.valid() || profile_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
    ProfileResult r = profile_.get();
    if (!r.profile) return fail("can't read the game files: " + r.error);
    compat_ = std::move(*r.profile);
    LOG_INFO("compat: Fallout3.exe crc %08X, FOSE %08X, %zu plugin(s)", compat_.exeCrc, compat_.foseVersion, compat_.plugins.size());
    for (const auto& pl : compat_.plugins) LOG_INFO("  %s  %u bytes  crc %08X", pl.name.c_str(), pl.size, pl.crc);

    std::string host, error;
    uint16_t port = 0;
    if (!parseAddress(cfg_.server, host, port, kDefaultPort)) return fail("bad server address " + cfg_.server);
    if (!net_.start(host, port, &error)) return fail(error);
    netStarted_ = true;
    LOG_INFO("connecting to %s as %s (%s)", cfg_.server.c_str(), cfg_.playerName.c_str(), cfg_.role == Role::Host ? "host" : "guest");
    event(cfg_.role == Role::Host ? "hosting" : "connecting", 0, cfg_.playerName);
    return true;
  }

  bool fail(const std::string& why) {
    failed_ = true;
    LOG_ERROR("%s", why.c_str());
    event("error", 0, why);
    notify("FO3 Co-op: " + why, 10.0f);
    return false;
  }

  Hello hello() const {
    Hello h;
    h.modVersion = kModVersion;
    h.role = cfg_.role;
    h.hostToken = cfg_.hostToken;
    h.playerId = cfg_.playerId;
    h.playerName = cfg_.playerName;
    h.compat = compat_;
    return h;
  }

  void notify(const std::string& text, float seconds = 4.0f) { game::notify(text.c_str(), seconds); }

  uint8_t partyOf(uint8_t slot) const {
    const auto it = parties_.find(slot);
    return it == parties_.end() ? 0 : it->second;
  }

  std::string playerNameOf(uint8_t slot) const {
    const auto it = session_.players().find(slot);
    return it == session_.players().end() ? ("Player " + std::to_string(slot)) : it->second.name;
  }

  // One JSON line per session event for external launchers or overlays (optional FO3COOP_EVENTS).
  void event(const char* name, uint8_t player, const std::string& detail) {
    if (cfg_.eventsFile.empty()) return;
    if (FILE* f = _wfopen(files::widen(cfg_.eventsFile).c_str(), L"ab")) {
      std::fprintf(f, "{\"event\":\"%s\",\"player\":%u,\"detail\":\"%s\"}\n", name, player, jsonEscape(detail).c_str());
      std::fclose(f);
    }
  }

  Config cfg_;
  NetClient net_;
  ClientSession session_{net_, *this};
  std::future<ProfileResult> profile_;
  CompatProfile compat_;
  bool netStarted_ = false;
  bool failed_ = false;
  bool stopped_ = false;
  struct PendingTeleport {
    uint8_t slot = 0;
    std::string name;
    ULONGLONG requestedAt = 0;
    bool armed = false;  // ClosePipboy holds our callback
  };

  WorldPresence world_;
  game::PlayerSnapshot lastPlayer_;
  bool hasLastPlayer_ = false;
  std::string lastOutsideCells_;
  std::optional<PendingTeleport> pendingTeleport_;
  ULONGLONG teleportDiagAt_ = 0;
  uint64_t frames_ = 0;
  Puppets puppets_;
  NpcSync npcs_;
  SharedDeaths deaths_;
  SharedDoors doors_;
  SharedLocks locks_;
  SharedLeveled leveled_;
  SharedProps props_;
  SharedClock clock_;
  ULONGLONG vatsNoticeAt_ = 0;
  Downed downed_;
  Quests quests_;
  Dialogue dialogue_;
  Interact interact_;
  bool puppetsEnabled_ = false;
  bool lookSent_ = false;
  PlayerLook sentLook_;
  ULONGLONG lastState_ = 0;
  uint8_t sentActionSeq_ = 0;
  uint8_t actionLogs_ = 0;
  ULONGLONG lastLookPoll_ = 0;
  ULONGLONG lastReport_ = 0;
  std::map<uint8_t, PlayerState> remote_;
  std::map<uint8_t, uint8_t> parties_;
  uint8_t pendingInviteFrom_ = 0;
  bool questSyncEnabled_ = true;
  bool showNametags_ = true;
  bool showDialogueBox_ = true;
  bool pvpEnabled_ = false;  // opt-in: hits between players land only when both have it on
  bool combatActive_ = false;
};

fose::PluginHandle gHandle = fose::kPluginHandle_Invalid;
std::unique_ptr<Coop> gCoop;
DWORD gMainThread = 0;  // the thread FOSE loaded us on: the game's main thread

// docs/RE-NOTES.md, "Frame and save hooks". Both functions have exactly one caller.
constexpr uintptr_t kFrameCallSite = 0x006EEC86;  // WinMain loop: call Main::Frame (thiscall, ecx = [0x0107A0D4])
constexpr uintptr_t kFrameFunction = 0x006EDBE0;
constexpr uintptr_t kSaveCallSite = 0x006D60C3;  // call BGSSaveLoadGame::SaveGame (thiscall, 1 arg; ret 4)
constexpr uintptr_t kSaveFunction = 0x006CE8A0;

using FrameFn = void(__thiscall*)(void* main);
using SaveFn = uint32_t(__thiscall*)(void* saveLoad, void* name);
FrameFn gFrameNext = nullptr;
SaveFn gSaveNext = nullptr;
ULONGLONG gLastFrame = 0;

void runTick(bool frame) {
  if (!gCoop || GetCurrentThreadId() != gMainThread) return;
  devkit::frame(frame);
  try {
    gCoop->tick(frame);
  } catch (const std::exception& e) {
    LOG_ERROR("tick: %s", e.what());
  } catch (...) {
    LOG_ERROR("tick: unknown exception");
  }
}

// Replaces the game's per-frame call: our tick first (apply remote state before the frame
// simulates and renders), then the game's frame.
void __fastcall onFrame(void* main, void* /*edx*/) {
  gLastFrame = GetTickCount64();
  runTick(true);
  gFrameNext(main);
}

uint32_t __fastcall onSave(void* saveLoad, void* /*edx*/, void* name) {
  if (gCoop && GetCurrentThreadId() == gMainThread) {
    try {
      gCoop->beforeSave();
    } catch (...) {
      LOG_ERROR("before save: exception");
    }
  }
  const uint32_t result = gSaveNext(saveLoad, name);
  if (gCoop && GetCurrentThreadId() == gMainThread) {
    try {
      gCoop->afterSave();
    } catch (...) {
      LOG_ERROR("after save: exception");
    }
  }
  return result;
}

// Fallback while no frames run (minimised without bAlwaysActive, device lost, modal dialogs):
// keeps the connection serviced. With the frame hook in place it does nothing while frames flow;
// without it (hook not installed) it is the whole tick, as in M0.
void CALLBACK onTimer(HWND, UINT, UINT_PTR, DWORD) {
  if (gFrameNext && GetTickCount64() - gLastFrame < 250) return;
  runTick(!gFrameNext);
}

void installHooks() {
  gFrameNext = reinterpret_cast<FrameFn>(patch::hookCall(kFrameCallSite, reinterpret_cast<void*>(&onFrame), kFrameFunction, "frame"));
  gSaveNext = reinterpret_cast<SaveFn>(patch::hookCall(kSaveCallSite, reinterpret_cast<void*>(&onSave), kSaveFunction, "save"));
  if (!gSaveNext) LOG_ERROR("no save hook: puppets could end up in saves; they will not be spawned");
  gCoop->enablePuppets(gSaveNext != nullptr);
  gCoop->installFeatureHooks();
  const UINT_PTR id = SetTimer(nullptr, 0, 50, onTimer);
  LOG_INFO("fallback timer %s on thread %lu", id ? "installed" : "FAILED", GetCurrentThreadId());
}

void onFoseMessage(fose::FOSEMessagingInterface::Message* msg) {
  if (!msg || !gCoop || msg->type == fose::FOSEMessagingInterface::kMessage_PostLoad) return;
  gCoop->onGameMessage(msg->type, msg->data);
}

}  // namespace

extern "C" {

bool FOSEPlugin_Query(const fose::FOSEInterface* fose, fose::PluginInfo* info) {
  info->infoVersion = fose::PluginInfo::kInfoVersion;
  info->name = "FO3 Co-op";
  info->version = 1;
  if (fose->isEditor) return false;
  if (fose->runtimeVersion != kRuntime_1_7_0_3) {
    log::open(files::coopDir() / "logs" / "plugin.log");
    LOG_ERROR("unsupported runtime %08X: FO3 Co-op needs Fallout3.exe 1.7.0.3 (Anniversary Patcher)", fose->runtimeVersion);
    return false;
  }
  if (fose->foseVersion < kFoseMinVersion) {
    log::open(files::coopDir() / "logs" / "plugin.log");
    LOG_ERROR("FOSE %08X is too old: FO3 Co-op needs FOSE 1.3 beta 2", fose->foseVersion);
    return false;
  }
  return true;
}

bool FOSEPlugin_Load(const fose::FOSEInterface* fose) {
  auto config = readConfig();
  if (!config) return true;  // solo play: stay completely out of the way

  std::string logName = config->playerName;
  for (auto& ch : logName)
    if (!isalnum(static_cast<unsigned char>(ch))) ch = '_';
  log::open(files::coopDir() / "logs" / ("plugin-" + logName + ".log"));
  LOG_INFO("FO3 Co-op %s loading (protocol %u) as %s, pid %lu, thread %lu", kModVersion, kProtocolVersion,
           config->role == Role::Host ? "host" : "guest", GetCurrentProcessId(), GetCurrentThreadId());
  if (files::env("FO3COOP_DEV_MULTI") == "1")
    LOG_INFO("dev-multi: second instance on this PC %s", game::allowSecondInstance() ? "allowed" : "NOT allowed (imports not found)");
  if (const std::string ini = files::env("FO3COOP_INI"); !ini.empty())
    LOG_INFO("dev-multi: %d INI setting(s) overridden for this window", game::overrideIni(ini));
  const std::string input = files::env("FO3COOP_INPUT");
  if (input == "keyboard")
    LOG_INFO("input: keyboard and mouse only, the gamepad is %s", game::ignoreGamepad() ? "left to the other window" : "STILL read (XInput imports not found)");
  else if (input == "gamepad")
    LOG_INFO("input: the gamepad, also while this window is in the background");
  else if (input.rfind("gamepad:", 0) == 0)
    game::routeGamepad(std::atoi(input.c_str() + 8) - 1);
  if (const std::string instance = files::env("FO3COOP_DEVKIT"); !instance.empty()) {
    LOG_INFO("devkit: DirectInput %s", devkit::hookDirectInput() ? "hooked" : "NOT hooked (import not found)");
    if (!devkit::hookWindowClass()) LOG_WARN("devkit: RegisterClassA import not found, a window larger than the desktop will be cut");
    devkit::start(instance, &game::runConsoleLine,
                  [] { return gCoop ? gCoop->devkitStatus() : std::string("phase=starting"); },
                  [] {
                    // Leaves the session, then ends the process without the game's own teardown, which
                    // crashes now and then with a world loaded (0x004444B1, listing forms not freed).
                    if (gCoop) gCoop->shutdown();
                    TerminateProcess(GetCurrentProcess(), 0);
                  });
  }

  gHandle = fose->GetPluginHandle();
  auto* messaging = static_cast<fose::FOSEMessagingInterface*>(fose->QueryInterface(fose::kInterface_Messaging));
  if (!messaging || !messaging->RegisterListener(gHandle, "FOSE", onFoseMessage)) {
    LOG_ERROR("FOSE messaging unavailable: cannot follow loads and exits");
    return true;
  }

  gMainThread = GetCurrentThreadId();
  gCoop = std::make_unique<Coop>(*config);
  gCoop->start(fose->foseVersion);
  installHooks();
  return true;
}

}  // extern "C"
