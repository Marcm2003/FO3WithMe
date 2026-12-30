#include "native_ui.h"

#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

#include "fo3coop/game_files.h"
#include "fo3coop/log.h"
#include "fo3coop/version.h"
#include "game.h"
#include "patch.h"

namespace {

// docs/RE-NOTES.md, "Appearance, equipment, animations & teammate" (Native UI).
constexpr uintptr_t kInterfaceManager = 0x01075B24;        // InterfaceManager**
constexpr uintptr_t kHudMainMenu = 0x010762B4;             // HUDMainMenu**
constexpr uintptr_t kMapMenu = 0x01076BB8;                 // MapMenu**
constexpr uintptr_t kStartMenu = 0x010770AC;               // StartMenu**
constexpr uintptr_t kTraitCurrentTab = 0x01076BB0;         // uint32_t _CurrentTab trait id
constexpr uintptr_t kTraitHeading = 0x01076838;            // uint32_t _Heading trait id
constexpr uintptr_t kIsControllerMode = 0x00477B00;        // cdecl bool ()
constexpr uintptr_t kIfaceSetActiveTile = 0x00623D70;      // thiscall void (InterfaceManager*, Tile*, u32 trait, bool playSound)
constexpr uintptr_t kMapBuildTablineCall = 0x006622FC;     // call BuildTabline in MapMenu::Create
constexpr uintptr_t kBuildTablineExpected = 0x0061D340;    // cdecl void (Tile*, u32 firstId, const char*...)
constexpr uintptr_t kMapTabMaxCmpSite = 0x0065FF42;        // cmp eax, 0x20 in MapMenu::HandleSpecialInputCode
constexpr uintptr_t kMapTabWrapMovSite = 0x0065FF54;       // mov eax, 0x20 in MapMenu::HandleSpecialInputCode
constexpr uintptr_t kMapHandleClickSlot = 0x00E06F50;      // MapMenu::vtbl[3]
constexpr uintptr_t kMapHandleClickExpected = 0x00667730;  // thiscall void (MapMenu*, u32 buttonId, Tile*)
constexpr uintptr_t kStartHandleClickSlot = 0x00E081D0;    // StartMenu::vtbl[3]
constexpr uintptr_t kStartHandleClickExpected = 0x00682FD0;// thiscall void (StartMenu*, u32 buttonId, Tile*)
constexpr uintptr_t kLoadingSlideFmtCall = 0x00658A01;     // call BSStringT::Format in LoadingMenu::ApplyLoadScreen
constexpr uintptr_t kBSStringFormatExpected = 0x00403A00;  // cdecl void (BSStringT*, const char* fmt, ...)
constexpr uintptr_t kGetTileMenu = 0x00BEAF00;             // cdecl TileMenu* (uint32_t menuType)
constexpr uintptr_t kTileSetFloat = 0x00BEE190;            // thiscall void (Tile*, u32 trait, float, bool)
constexpr uintptr_t kTileGetFloat = 0x00BECF40;            // thiscall float (Tile*, u32 trait)
constexpr uintptr_t kTileSetString = 0x00BF11A0;           // thiscall void (Tile*, u32 trait, const char*, bool)
constexpr uintptr_t kTileReadXML = 0x00BF37B0;             // thiscall Tile* (Tile* parent, const char* xmlPath)
constexpr uintptr_t kAddTileFromTemplate = 0x00BFD250;     // thiscall Tile* (Menu*, Tile* parent, const char* tmpl, u32)
constexpr uintptr_t kFindTileChild = 0x00BEB8C0;           // cdecl Tile* (Tile* parent, const char* name)
constexpr uintptr_t kTraitNameToID = 0x00BECD70;           // cdecl uint32_t (const char* name, int unk)
// [Archive] bInvalidateOlderFiles as the file finder reads it (bool, set from the INI by 0x006E4E40).
// A menu image looks its file up with FindFile flags 6 (0x00BFD5EF), and while bUseArchives is on and
// this is off, those flags search the BSAs only (0x00BC7A8C): a loose texture such as the co-op logo
// or loading slide is "not found" and the game draws its sMissingImage picture instead.
constexpr uintptr_t kInvalidateOlderFiles = 0x01069081;

constexpr uintptr_t kMenuTileMenu = 0x04;
constexpr uintptr_t kIfaceActiveTile = 0xBC;
constexpr uintptr_t kMapTileTabline = 0x6C;
constexpr uintptr_t kMapCurrentTabBtn = 0x70;
constexpr uintptr_t kHudCompassNpcGroup = 0x3C;  // compass_npc_icon_group (Y=10, depth=2; RE 0x0064F66F)
constexpr uintptr_t kHudTileHitPoints = 0x118;
constexpr uintptr_t kHudCompHalfW = 0x1E4;
constexpr uintptr_t kHudCompHalfDeg = 0x1E8;

constexpr uint32_t kTileX = 0x0FA1;
constexpr uint32_t kTileY = 0x0FA2;
constexpr uint32_t kTileVisible = 0x0FA3;
constexpr uint32_t kTileDepth = 0x0FAD;
constexpr uint32_t kTileHeight = 0x0FB0;
constexpr uint32_t kTileWidth = 0x0FB1;
constexpr uint32_t kTileRed = 0x0FB2;
constexpr uint32_t kTileGreen = 0x0FB3;
constexpr uint32_t kTileBlue = 0x0FB4;
constexpr uint32_t kTileMouseOver = 0x0FC3;
constexpr uint32_t kTileString = 0x0FC4;
constexpr uint32_t kTileSystemColor = 0x0FF4;

constexpr uint32_t kVanillaFirstTabBtnId = 28;
constexpr uint32_t kVanillaLastTabBtnId = 32;
constexpr uint32_t kOnlineTabButtonId = 33;  // 28..32 are Local/World/Quests/Notes/Radio; 33 = Online (tab 5)
constexpr uint32_t kOnlineRowBaseId = 500;   // 500..506 = selectable players
constexpr uint32_t kBtnTravelId = 510;
constexpr uint32_t kBtnInviteId = 511;
constexpr uint32_t kBtnPartyId = 512;
constexpr uint32_t kBtnQuestSyncId = 513;
constexpr uint32_t kBtnNametagsId = 514;
constexpr uint32_t kBtnDialogueId = 515;
constexpr uint32_t kBtnPvpId = 516;
constexpr uint32_t kBtnAcceptId = 520;
constexpr uint32_t kBtnDeclineId = 521;
constexpr uint32_t kBtnDiscordId = 550;

constexpr size_t kMaxRows = 7;
constexpr size_t kMaxCompass = 8;
constexpr float kUnitsPerMeter = 64.0f;
constexpr float kRadToDeg = 57.2957795f;

// Default teammate compass pill RGB when a player leaves color on Auto (0):
// cyan-blue for party members, warm amber-gold for other players.
constexpr uint32_t kDefaultPartyRgb = 0x0041DCFFu;
constexpr uint32_t kDefaultOtherRgb = 0x00FFC34Bu;

using BuildTablineFn = void(__cdecl*)(void* tabline, uint32_t firstId, ...);
using MapHandleClickFn = void(__thiscall*)(void* mapMenu, uint32_t buttonId, void* clickedTile);
using BSStringFormatFn = void(__cdecl*)(void* dst, const char* fmt, ...);
using GetTileMenuFn = void*(__cdecl*)(uint32_t menuType);
using IsControllerModeFn = bool(__cdecl*)();
using IfaceSetActiveTileFn = void(__thiscall*)(void* ifaceMgr, void* tile, uint32_t traitId, bool playSound);
using TileSetFloatFn = void(__thiscall*)(void* tile, uint32_t traitId, float val, bool propagate);
using TileGetFloatFn = float(__thiscall*)(void* tile, uint32_t traitId);
using TileSetStringFn = void(__thiscall*)(void* tile, uint32_t traitId, const char* str, bool propagate);
using TileReadXMLFn = void*(__thiscall*)(void* parent, const char* xmlPath);
using AddTileFromTemplateFn = void*(__thiscall*)(void* menu, void* parent, const char* tmpl, uint32_t unk);
using FindTileChildFn = void*(__cdecl*)(void* parent, const char* name);
using TraitNameToIDFn = uint32_t(__cdecl*)(const char* name, int unk);

BuildTablineFn gBuildTablineNext = nullptr;
MapHandleClickFn gMapHandleClickNext = nullptr;
MapHandleClickFn gStartHandleClickNext = nullptr;
BSStringFormatFn gLoadFormatNext = nullptr;
void* gLastStartMenu = nullptr;
bool gBadgeFailLogged = false;
bool gHasDiscordUrl = false;  // set once in install(): no std::string under __try
uint32_t gTraitSelected = 0;
uint32_t gTraitEnabled = 0;

// Official community Discord invite (players can override via discord.txt).
constexpr const char* kDefaultDiscordUrl = "https://discord.gg/5G4QwWjXgS";
// The menus are assets/menus/FO3Coop, copied into Data by `fo3coop doctor --fix`; the plugin
// only reads them (the launcher refuses to start a session while they are missing).
constexpr const char* kStartBadgeXmlRelPath = "Data\\Menus\\FO3Coop\\start_menu_badge.xml";
constexpr const char* kHudDialogueXmlRelPath = "Data\\Menus\\FO3Coop\\hud_dialogue.xml";

// Custom FO3 Co-op loading screen slide state.
constexpr uint32_t kMenuLoading = 0x03EF;
constexpr const char* kCoopSlideRelDds = "Interface\\Loading\\fo3coop_slide.dds";
constexpr const char* kCoopLoadingTips[] = {
    "Open your Pip-Boy and select DATA -> Online to form a Party, Fast Travel to teammates, or toggle Co-op options.",
    "Colored compass ticks are your friends, each in the color they picked in the launcher (Auto: cyan for your Party, amber for the rest).",
    "Form separate Parties in Pip-Boy DATA -> Online to run different questlines independently.",
    "While a teammate speaks with an NPC, that NPC is busy and you can follow the live conversation on your HUD.",
    "NPC positions in the host's cell stay synced across teammates and automatically release when anyone speaks or saves.",
};
constexpr size_t kNumCoopTips = sizeof(kCoopLoadingTips) / sizeof(kCoopLoadingTips[0]);
bool gHasCoopSlide = false;
bool gCoopSlideShowing = false;
uint32_t gLoadSlideCounter = 0;
size_t gCoopTipIndex = 0;
size_t gAppliedTipIndex = static_cast<size_t>(-1);

// Cached native tile pointers (reset whenever HUDMainMenu or MapMenu recreates).
void* gLastHud = nullptr;
void* gCompassTiles[kMaxCompass] = {};
uint32_t gCompassRgb[kMaxCompass] = {};
void* gTileDlgPanel = nullptr;
void* gTileDlgHeader = nullptr;
void* gTileDlgBody = nullptr;
bool gDlgXmlTriedForHud = false;
bool gDlgShownLogged = false;

void* gLastMap = nullptr;
void* gTilePartyStatus = nullptr;
void* gTileEmpty = nullptr;
void* gTileInviteBar = nullptr;
void* gTileInviteText = nullptr;
void* gTileBtnAccept = nullptr;
void* gTileBtnDecline = nullptr;
void* gTileRows[kMaxRows] = {};
void* gTileBtnTravel = nullptr;
void* gTileBtnInvite = nullptr;
void* gTileBtnParty = nullptr;
void* gTileBtnQuestSync = nullptr;
void* gTileBtnNametags = nullptr;
void* gTileBtnDialogue = nullptr;
void* gTileBtnPvp = nullptr;

uint8_t gRowSlots[kMaxRows] = {};
uint8_t gSelectedSlot = 0;
uint8_t gMySlot = 0;
uint8_t gMyPartyId = 0;
uint8_t gPendingInviteFrom = 0;
uint8_t gSlotParty[16] = {};

// String caches so super_text_box.xml never re-layouts while hovered unless text actually changed.
char gCacheRowText[kMaxRows][160] = {};
char gCacheStatus[96] = {};
char gCacheInviteText[96] = {};
char gCacheBtnTravel[64] = {};
char gCacheBtnInvite[64] = {};
char gCacheBtnParty[64] = {};
char gCacheBtnQuest[64] = {};
char gCacheBtnTags[64] = {};
char gCacheBtnDlg[64] = {};
char gCacheBtnPvp[64] = {};
char gCacheDlgHeader[128] = {};
char gCacheDlgBody[1024] = {};

NativeUI::Actions gPendingActions;

constexpr const char* kOnlineXmlRelPath = "Data\\Menus\\FO3Coop\\pipboy_online.xml";

void clearStringCaches() {
  for (auto& r : gCacheRowText) r[0] = '\0';
  gCacheStatus[0] = '\0';
  gCacheInviteText[0] = '\0';
  gCacheBtnTravel[0] = '\0';
  gCacheBtnInvite[0] = '\0';
  gCacheBtnParty[0] = '\0';
  gCacheBtnQuest[0] = '\0';
  gCacheBtnTags[0] = '\0';
  gCacheBtnDlg[0] = '\0';
  gCacheBtnPvp[0] = '\0';
  gCacheDlgHeader[0] = '\0';
  gCacheDlgBody[0] = '\0';
}

void setTileTextCached(void* tile, char* cache, size_t cacheCap, const char* text) {
  if (!tile || !text) return;
  if (std::strcmp(cache, text) == 0) return;
  std::strncpy(cache, text, cacheCap - 1);
  cache[cacheCap - 1] = '\0';
  reinterpret_cast<TileSetStringFn>(kTileSetString)(tile, kTileString, text, true);
}

// Reports what `fo3coop doctor --fix` should have installed; never writes into Data itself.
void checkNativeAssets() {
  const auto gameDir = fo3coop::files::findGameDir();
  if (!gameDir) return;
  const auto data = *gameDir / "Data";
  std::error_code ec;
  for (const char* rel : {"Menus\\FO3Coop\\pipboy_online.xml", "Menus\\FO3Coop\\start_menu_badge.xml",
                          "Menus\\FO3Coop\\hud_dialogue.xml", "Textures\\Interface\\Main\\fo3coop_logo.dds"}) {
    if (!std::filesystem::exists(data / rel, ec)) LOG_WARN("native-ui: Data\\%s is missing (run fo3coop doctor --fix)", rel);
  }
  gHasCoopSlide = std::filesystem::exists(data / "Textures" / "Interface" / "Loading" / "fo3coop_slide.dds", ec);
  LOG_INFO("native-ui: custom loading slide %s", gHasCoopSlide ? "ready" : "not found");
}

std::string resolveDiscordUrl() {
  const auto customFile = fo3coop::files::coopDir() / "discord.txt";
  if (std::ifstream in(customFile); in) {
    std::string line;
    if (std::getline(in, line)) {
      while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ')) line.pop_back();
      if (line.rfind("https://", 0) == 0 || line.rfind("http://", 0) == 0) return line;
    }
  }
  return kDefaultDiscordUrl;
}

void __fastcall onStartHandleClick(void* startMenu, void* /*edx*/, uint32_t buttonId, void* clickedTile) {
  if (buttonId == kBtnDiscordId) {
    const std::string url = resolveDiscordUrl();
    if (url.empty()) return;
    LOG_INFO("native-ui: opening Discord URL %s", url.c_str());
    ShellExecuteA(nullptr, "open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    return;
  }
  gStartHandleClickNext(startMenu, buttonId, clickedTile);
}

// Lets menu images find loose files, as archive invalidation in a mod manager (or
// bInvalidateOlderFiles=1 in Fallout.ini) does. True when it was off and is on now.
bool allowLooseInterfaceTexturesGuarded() {
  __try {
    auto* flag = reinterpret_cast<volatile uint8_t*>(kInvalidateOlderFiles);
    if (*flag) return false;
    *flag = 1;
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
}

void updateStartMenuBadgeGuarded(const char* versionLabel) {
  __try {
    void* startMenu = *reinterpret_cast<void* const*>(kStartMenu);
    if (!startMenu) {
      gLastStartMenu = nullptr;
      return;
    }
    if (startMenu == gLastStartMenu) return;
    void* tileMenu = *reinterpret_cast<void* const*>(reinterpret_cast<uintptr_t>(startMenu) + kMenuTileMenu);
    if (!tileMenu) return;
    const auto findChild = reinterpret_cast<FindTileChildFn>(kFindTileChild);
    void* noglow = findChild(tileMenu, "NOGLOW_BRANCH");
    if (!noglow) return;
    void* badge = findChild(noglow, "FO3Coop_StartBadge");
    if (!badge) {
      badge = reinterpret_cast<TileReadXMLFn>(kTileReadXML)(noglow, kStartBadgeXmlRelPath);
      if (!badge && !gBadgeFailLogged) {
        gBadgeFailLogged = true;
        LOG_WARN("native-ui: could not load %s into the start menu", kStartBadgeXmlRelPath);
      }
    }
    if (badge) {
      if (void* ver = findChild(badge, "FO3Coop_StartVersion")) {
        reinterpret_cast<TileSetStringFn>(kTileSetString)(ver, kTileString, versionLabel, true);
      }
      if (!gHasDiscordUrl) {
        if (void* btn = findChild(badge, "FO3Coop_BtnDiscord")) {
          reinterpret_cast<TileSetFloatFn>(kTileSetFloat)(btn, kTileVisible, 0.0f, true);
        }
      }
      LOG_INFO("native-ui: start menu badge attached (%s)", versionLabel);
      gLastStartMenu = startMenu;
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
  }
}

void __cdecl onLoadingSlideFormat(void* dst, const char* fmt, const char* prefix, const char* relPath) {
  if (gHasCoopSlide && (gLoadSlideCounter++ % 3u) == 0u) {
    gCoopSlideShowing = true;
    gCoopTipIndex = (gCoopTipIndex + 1u) % kNumCoopTips;
    gAppliedTipIndex = static_cast<size_t>(-1);
    gLoadFormatNext(dst, fmt, prefix, kCoopSlideRelDds);
    return;
  }
  gCoopSlideShowing = false;
  gLoadFormatNext(dst, fmt, prefix, relPath);
}

void updateLoadingTipGuarded() {
  __try {
    if (!gCoopSlideShowing) return;
    void* loadTile = reinterpret_cast<GetTileMenuFn>(kGetTileMenu)(kMenuLoading);
    if (!loadTile) {
      gCoopSlideShowing = false;
      return;
    }
    if (gAppliedTipIndex == gCoopTipIndex) return;
    const auto findChild = reinterpret_cast<FindTileChildFn>(kFindTileChild);
    const auto setS = reinterpret_cast<TileSetStringFn>(kTileSetString);
    const auto setF = reinterpret_cast<TileSetFloatFn>(kTileSetFloat);
    if (void* plate = findChild(loadTile, "loading_plateno_text2")) {
      setS(plate, kTileString, "FO3-COOP", true);
      setF(plate, kTileVisible, 1.0f, true);
    }
    if (void* info = findChild(loadTile, "loading_info_text")) {
      setS(info, kTileString, kCoopLoadingTips[gCoopTipIndex], true);
      setF(info, kTileVisible, 1.0f, true);
    }
    gAppliedTipIndex = gCoopTipIndex;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
  }
}

void injectOnlinePanelGuarded() {
  __try {
    void* mapMenu = *reinterpret_cast<void* const*>(kMapMenu);
    if (!mapMenu) return;
    void* tileMenu = *reinterpret_cast<void* const*>(reinterpret_cast<uintptr_t>(mapMenu) + kMenuTileMenu);
    if (!tileMenu) return;
    const auto findChild = reinterpret_cast<FindTileChildFn>(kFindTileChild);
    void* mainRect = findChild(tileMenu, "MM_MainRect");
    if (!mainRect) return;
    void* onlineRect = findChild(mainRect, "MM_OnlineRect");
    if (!onlineRect) {
      onlineRect = reinterpret_cast<TileReadXMLFn>(kTileReadXML)(mainRect, kOnlineXmlRelPath);
    }
    if (!gTraitSelected) gTraitSelected = reinterpret_cast<TraitNameToIDFn>(kTraitNameToID)("_selected", 0);
    if (!gTraitEnabled) gTraitEnabled = reinterpret_cast<TraitNameToIDFn>(kTraitNameToID)("_enabled", 0);

    gLastMap = mapMenu;
    gTilePartyStatus = onlineRect ? findChild(onlineRect, "FO3Coop_PartyStatus") : nullptr;
    gTileEmpty = onlineRect ? findChild(onlineRect, "FO3Coop_OnlineEmpty") : nullptr;
    gTileInviteBar = onlineRect ? findChild(onlineRect, "FO3Coop_InviteBar") : nullptr;
    gTileInviteText = gTileInviteBar ? findChild(gTileInviteBar, "FO3Coop_InviteText") : nullptr;
    gTileBtnAccept = gTileInviteBar ? findChild(gTileInviteBar, "FO3Coop_BtnAccept") : nullptr;
    gTileBtnDecline = gTileInviteBar ? findChild(gTileInviteBar, "FO3Coop_BtnDecline") : nullptr;
    for (size_t i = 0; i < kMaxRows; ++i) {
      char nm[32];
      std::snprintf(nm, sizeof nm, "FO3Coop_OnlineRow_%zu", i);
      gTileRows[i] = onlineRect ? findChild(onlineRect, nm) : nullptr;
    }
    gTileBtnTravel = onlineRect ? findChild(onlineRect, "FO3Coop_BtnTravel") : nullptr;
    gTileBtnInvite = onlineRect ? findChild(onlineRect, "FO3Coop_BtnInvite") : nullptr;
    gTileBtnParty = onlineRect ? findChild(onlineRect, "FO3Coop_BtnParty") : nullptr;
    gTileBtnQuestSync = onlineRect ? findChild(onlineRect, "FO3Coop_BtnQuestSync") : nullptr;
    gTileBtnNametags = onlineRect ? findChild(onlineRect, "FO3Coop_BtnNametags") : nullptr;
    gTileBtnDialogue = onlineRect ? findChild(onlineRect, "FO3Coop_BtnDialogue") : nullptr;
    gTileBtnPvp = onlineRect ? findChild(onlineRect, "FO3Coop_BtnPvp") : nullptr;
    clearStringCaches();
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    gLastMap = nullptr;
    for (auto& t : gTileRows) t = nullptr;
  }
}

void __cdecl onMapBuildTabline(void* tabline, uint32_t firstId, const char* s0, const char* s1, const char* s2, const char* s3,
                               const char* s4, const char* /*nullTerm*/) {
  gBuildTablineNext(tabline, firstId, s0, s1, s2, s3, s4, "Online", nullptr);
  injectOnlinePanelGuarded();
  LOG_INFO("native-ui: added Pip-Boy DATA -> Online tab (panel=%s)", gTileRows[0] ? "ok" : "missing");
}

void* pickDefaultOnlineTile(bool hasInvite, size_t rowCount) {
  if (hasInvite && gTileBtnAccept) return gTileBtnAccept;
  if (rowCount > 0 && gTileRows[0]) return gTileRows[0];
  return gTileBtnParty;
}

void setControllerFocus(void* tile, bool playSound) {
  if (!reinterpret_cast<IsControllerModeFn>(kIsControllerMode)()) return;
  void* ifaceMgr = *reinterpret_cast<void* const*>(kInterfaceManager);
  if (!ifaceMgr) return;
  reinterpret_cast<IfaceSetActiveTileFn>(kIfaceSetActiveTile)(ifaceMgr, tile, kTileMouseOver, playSound);
}

void activateOnlineTabGuarded(void* mapMenu) {
  __try {
    const auto setF = reinterpret_cast<TileSetFloatFn>(kTileSetFloat);
    const auto findChild = reinterpret_cast<FindTileChildFn>(kFindTileChild);
    const auto m = reinterpret_cast<uintptr_t>(mapMenu);
    void* tabline = *reinterpret_cast<void* const*>(m + kMapTileTabline);
    const uint32_t traitCurTab = *reinterpret_cast<const uint32_t*>(kTraitCurrentTab);
    if (tabline && traitCurTab) {
      setF(tabline, traitCurTab, 5.0f, true);
      *reinterpret_cast<uint32_t*>(m + kMapCurrentTabBtn) = kOnlineTabButtonId;
    }
    if (void* tileMenu = *reinterpret_cast<void* const*>(m + kMenuTileMenu)) {
      if (void* dataRect = findChild(tileMenu, "MM_DataRect")) setF(dataRect, kTileVisible, 0.0f, true);
    }
    if (void* def = pickDefaultOnlineTile(gPendingInviteFrom != 0, gRowSlots[0] != 0 ? 1u : 0u)) {
      setControllerFocus(def, false);
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
  }
}

void clearOnlineFocusIfLeavingGuarded(void* mapMenu) {
  __try {
    const auto m = reinterpret_cast<uintptr_t>(mapMenu);
    if (*reinterpret_cast<const uint32_t*>(m + kMapCurrentTabBtn) == kOnlineTabButtonId) {
      setControllerFocus(nullptr, false);
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
  }
}

void __fastcall onMapHandleClick(void* mapMenu, void* /*edx*/, uint32_t buttonId, void* clickedTile) {
  if (buttonId == kOnlineTabButtonId) {
    activateOnlineTabGuarded(mapMenu);
    return;
  }
  if (buttonId >= kVanillaFirstTabBtnId && buttonId <= kVanillaLastTabBtnId) {
    clearOnlineFocusIfLeavingGuarded(mapMenu);
  }
  if (buttonId >= kOnlineRowBaseId && buttonId < kOnlineRowBaseId + kMaxRows) {
    const uint32_t idx = buttonId - kOnlineRowBaseId;
    if (gRowSlots[idx] != 0) gSelectedSlot = gRowSlots[idx];
    return;
  }
  switch (buttonId) {
    case kBtnTravelId:
      if (gSelectedSlot != 0) gPendingActions.teleportSlot = gSelectedSlot;
      return;
    case kBtnInviteId:
      if (gSelectedSlot != 0) {
        const uint8_t targetParty = gSelectedSlot < 16 ? gSlotParty[gSelectedSlot] : 0;
        const bool isMyMember = (gMyPartyId != 0 && gMyPartyId == gMySlot && targetParty == gMyPartyId);
        if (isMyMember)
          gPendingActions.partyKickSlot = gSelectedSlot;
        else
          gPendingActions.partyInviteSlot = gSelectedSlot;
      }
      return;
    case kBtnPartyId:
      if (gMyPartyId != 0)
        gPendingActions.partyLeave = true;
      else
        gPendingActions.partyCreate = true;
      return;
    case kBtnQuestSyncId:
      gPendingActions.toggleQuestSync = true;
      return;
    case kBtnNametagsId:
      gPendingActions.toggleNametags = true;
      return;
    case kBtnDialogueId:
      gPendingActions.toggleDialogueBox = true;
      return;
    case kBtnPvpId:
      gPendingActions.togglePvp = true;
      return;
    case kBtnAcceptId:
      if (gPendingInviteFrom != 0) gPendingActions.partyAcceptFrom = gPendingInviteFrom;
      return;
    case kBtnDeclineId:
      if (gPendingInviteFrom != 0) gPendingActions.partyDeclineFrom = gPendingInviteFrom;
      return;
    default:
      break;
  }
  gMapHandleClickNext(mapMenu, buttonId, clickedTile);
}

struct CompassItem {
  float relativeBearing = 0;
  bool valid = false;
  uint32_t rgb = kDefaultPartyRgb;  // 0x00RRGGBB
};

struct HudDialogueSnapshot {
  bool visible = false;
  char header[128] = {};
  char body[1024] = {};
};

void updateCompassAndDialogueGuarded(bool active, const CompassItem* items, size_t count, const HudDialogueSnapshot& dlg) {
  __try {
    void* hud = *reinterpret_cast<void* const*>(kHudMainMenu);
    if (!hud) {
      gLastHud = nullptr;
      for (auto& t : gCompassTiles) t = nullptr;
      for (auto& c : gCompassRgb) c = 0u;
      gTileDlgPanel = gTileDlgHeader = gTileDlgBody = nullptr;
      gDlgXmlTriedForHud = false;
      gDlgShownLogged = false;
      return;
    }
    if (hud != gLastHud) {
      gLastHud = hud;
      for (auto& t : gCompassTiles) t = nullptr;
      for (auto& c : gCompassRgb) c = 0u;
      gTileDlgPanel = gTileDlgHeader = gTileDlgBody = nullptr;
      gDlgXmlTriedForHud = false;
      gDlgShownLogged = false;
      gCacheDlgHeader[0] = '\0';
      gCacheDlgBody[0] = '\0';
    }

    const auto h = reinterpret_cast<uintptr_t>(hud);
    const auto findChild = reinterpret_cast<FindTileChildFn>(kFindTileChild);
    const auto setF = reinterpret_cast<TileSetFloatFn>(kTileSetFloat);

    // Native HUDMainMenu spectated dialogue panel (immune to D3D9/ReShade/HDR states).
    if (!gTileDlgPanel && !gDlgXmlTriedForHud) {
      gDlgXmlTriedForHud = true;
      if (void* tileMenu = *reinterpret_cast<void* const*>(h + kMenuTileMenu)) {
        gTileDlgPanel = findChild(tileMenu, "FO3Coop_DialoguePanel");
        if (!gTileDlgPanel) {
          gTileDlgPanel = reinterpret_cast<TileReadXMLFn>(kTileReadXML)(tileMenu, kHudDialogueXmlRelPath);
        }
        if (gTileDlgPanel) {
          gTileDlgHeader = findChild(gTileDlgPanel, "FO3Coop_DlgHeader");
          gTileDlgBody = findChild(gTileDlgPanel, "FO3Coop_DlgBody");
          LOG_INFO("native-ui: attached HUDMainMenu dialogue panel (header=%s body=%s)", gTileDlgHeader ? "ok" : "no",
                   gTileDlgBody ? "ok" : "no");
        } else {
          LOG_WARN("native-ui: could not load %s into HUDMainMenu", kHudDialogueXmlRelPath);
        }
      }
    }
    if (gTileDlgPanel) {
      setF(gTileDlgPanel, kTileVisible, dlg.visible ? 1.0f : 0.0f, true);
      if (dlg.visible) {
        setTileTextCached(gTileDlgHeader, gCacheDlgHeader, sizeof gCacheDlgHeader, dlg.header);
        setTileTextCached(gTileDlgBody, gCacheDlgBody, sizeof gCacheDlgBody, dlg.body);
        if (!gDlgShownLogged) {
          gDlgShownLogged = true;
          const auto getF = reinterpret_cast<TileGetFloatFn>(kTileGetFloat);
          LOG_INFO("native-ui: showing HUD dialogue panel (%s) x=%.0f y=%.0f w=%.0f h=%.0f vis=%.0f", dlg.header,
                   getF(gTileDlgPanel, kTileX), getF(gTileDlgPanel, kTileY), getF(gTileDlgPanel, kTileWidth),
                   getF(gTileDlgPanel, kTileHeight), getF(gTileDlgPanel, kTileVisible));
        }
      } else {
        gDlgShownLogged = false;
      }
    }

    void* hitPoints = *reinterpret_cast<void* const*>(h + kHudTileHitPoints);
    if (!hitPoints) return;
    void* compassWin = findChild(hitPoints, "compass_window");
    if (!compassWin) return;
    // Our pills live in compass_window itself, never in compass_npc_icon_group (hud+0x3C): the HUD
    // treats every tile in that group as one of its own NPC ticks, so it took ours over, painted
    // them in the HUD color and showed and hid them (a green, flickering pill). Placed where a tick
    // of that group (Y=10, depth 2) lands: Y 0, and depth -7.5, over the vanilla ticks (-8) and
    // still behind the compass lines.
    void* pillParent = compassWin;

    const auto addTmpl = reinterpret_cast<AddTileFromTemplateFn>(kAddTileFromTemplate);
    const int compHalfW = *reinterpret_cast<const int*>(h + kHudCompHalfW);
    const int compHalfDeg = *reinterpret_cast<const int*>(h + kHudCompHalfDeg);
    const uint32_t traitHeading = *reinterpret_cast<const uint32_t*>(kTraitHeading);
    if (compHalfW <= 0 || compHalfDeg <= 0 || traitHeading == 0) return;

    for (size_t i = 0; i < kMaxCompass; ++i) {
      const bool show = active && i < count && items[i].valid;
      if (!show) {
        if (gCompassTiles[i]) setF(gCompassTiles[i], kTileVisible, 0.0f, true);
        continue;
      }

      if (!gCompassTiles[i]) {
        void* tile = addTmpl(hud, pillParent, "compass_npc_icon", 0);
        if (!tile) continue;
        setF(tile, kTileDepth, -7.5f, true);
        setF(tile, kTileY, 0.0f, true);
        gCompassTiles[i] = tile;
        gCompassRgb[i] = 0xFFFFFFFFu;
      }

      // Every frame, like the heading: a color written once can be painted over.
      if (gCompassRgb[i] != items[i].rgb) {
        gCompassRgb[i] = items[i].rgb;
        LOG_INFO("native-ui: compass pill %zu color %06X", i, items[i].rgb);
      }
      setF(gCompassTiles[i], kTileSystemColor, 0.0f, true);
      setF(gCompassTiles[i], kTileRed, static_cast<float>((items[i].rgb >> 16) & 0xFFu), true);
      setF(gCompassTiles[i], kTileGreen, static_cast<float>((items[i].rgb >> 8) & 0xFFu), true);
      setF(gCompassTiles[i], kTileBlue, static_cast<float>(items[i].rgb & 0xFFu), true);

      float deg = items[i].relativeBearing * kRadToDeg;
      const float maxDeg = static_cast<float>(compHalfDeg);
      if (deg < -maxDeg) deg = -maxDeg;
      if (deg > maxDeg) deg = maxDeg;
      const float frac = (deg + maxDeg) / (2.0f * maxDeg);
      const float headingPx = frac * (2.0f * static_cast<float>(compHalfW)) + 2.0f;
      setF(gCompassTiles[i], traitHeading, headingPx, true);
      setF(gCompassTiles[i], kTileVisible, 1.0f, true);
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
  }
}

struct OnlineUiSnapshot {
  char statusText[96] = {};
  bool hasInvite = false;
  char inviteText[96] = {};
  size_t rowCount = 0;
  uint8_t rowSlots[kMaxRows] = {};
  char rowText[kMaxRows][160] = {};
  uint8_t selectedSlot = 0;
  bool canTravel = false;
  bool canInviteOrKick = false;
  char btnTravel[64] = {};
  char btnInvite[64] = {};
  char btnParty[64] = {};
  char btnQuest[64] = {};
  char btnTags[64] = {};
  char btnDlg[64] = {};
  char btnPvp[64] = {};
};

void updateOnlineUiGuarded(const OnlineUiSnapshot& s) {
  __try {
    void* mapMenu = *reinterpret_cast<void* const*>(kMapMenu);
    if (!mapMenu) {
      gLastMap = nullptr;
      for (auto& t : gTileRows) t = nullptr;
      return;
    }
    if (mapMenu != gLastMap || !gTileRows[0]) injectOnlinePanelGuarded();

    const auto setF = reinterpret_cast<TileSetFloatFn>(kTileSetFloat);

    setTileTextCached(gTilePartyStatus, gCacheStatus, sizeof gCacheStatus, s.statusText);
    if (gTileInviteBar) setF(gTileInviteBar, kTileVisible, s.hasInvite ? 1.0f : 0.0f, true);
    if (s.hasInvite) setTileTextCached(gTileInviteText, gCacheInviteText, sizeof gCacheInviteText, s.inviteText);

    if (gTileEmpty) setF(gTileEmpty, kTileVisible, s.rowCount == 0 ? 1.0f : 0.0f, true);
    for (size_t i = 0; i < kMaxRows; ++i) {
      if (!gTileRows[i]) continue;
      if (i < s.rowCount) {
        gRowSlots[i] = s.rowSlots[i];
        setTileTextCached(gTileRows[i], gCacheRowText[i], sizeof gCacheRowText[i], s.rowText[i]);
        if (gTraitSelected) setF(gTileRows[i], gTraitSelected, s.rowSlots[i] == s.selectedSlot ? 1.0f : 0.0f, true);
        setF(gTileRows[i], kTileVisible, 1.0f, true);
      } else {
        gRowSlots[i] = 0;
        if (gTraitSelected) setF(gTileRows[i], gTraitSelected, 0.0f, true);
        setF(gTileRows[i], kTileVisible, 0.0f, true);
      }
    }

    setTileTextCached(gTileBtnTravel, gCacheBtnTravel, sizeof gCacheBtnTravel, s.btnTravel);
    if (gTileBtnTravel && gTraitEnabled) setF(gTileBtnTravel, gTraitEnabled, s.canTravel ? 1.0f : 0.0f, true);

    setTileTextCached(gTileBtnInvite, gCacheBtnInvite, sizeof gCacheBtnInvite, s.btnInvite);
    if (gTileBtnInvite && gTraitEnabled) setF(gTileBtnInvite, gTraitEnabled, s.canInviteOrKick ? 1.0f : 0.0f, true);

    setTileTextCached(gTileBtnParty, gCacheBtnParty, sizeof gCacheBtnParty, s.btnParty);
    setTileTextCached(gTileBtnQuestSync, gCacheBtnQuest, sizeof gCacheBtnQuest, s.btnQuest);
    setTileTextCached(gTileBtnNametags, gCacheBtnTags, sizeof gCacheBtnTags, s.btnTags);
    setTileTextCached(gTileBtnDialogue, gCacheBtnDlg, sizeof gCacheBtnDlg, s.btnDlg);
    setTileTextCached(gTileBtnPvp, gCacheBtnPvp, sizeof gCacheBtnPvp, s.btnPvp);

    // Keep controller focus on a visible, enabled tile while the Online tab is open.
    const uint32_t curTab = *reinterpret_cast<const uint32_t*>(reinterpret_cast<uintptr_t>(mapMenu) + kMapCurrentTabBtn);
    if (curTab == kOnlineTabButtonId && reinterpret_cast<IsControllerModeFn>(kIsControllerMode)()) {
      void* ifaceMgr = *reinterpret_cast<void* const*>(kInterfaceManager);
      void* activeTile = ifaceMgr ? *reinterpret_cast<void* const*>(reinterpret_cast<uintptr_t>(ifaceMgr) + kIfaceActiveTile) : nullptr;
      bool needRefocus = (activeTile == nullptr);
      if (!needRefocus && !s.hasInvite && (activeTile == gTileBtnAccept || activeTile == gTileBtnDecline)) needRefocus = true;
      if (!needRefocus && !s.canTravel && activeTile == gTileBtnTravel) needRefocus = true;
      if (!needRefocus && !s.canInviteOrKick && activeTile == gTileBtnInvite) needRefocus = true;
      if (!needRefocus) {
        for (size_t i = s.rowCount; i < kMaxRows; ++i) {
          if (activeTile == gTileRows[i]) {
            needRefocus = true;
            break;
          }
        }
      }
      if (needRefocus) {
        if (void* def = pickDefaultOnlineTile(s.hasInvite, s.rowCount)) setControllerFocus(def, false);
      }
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
  }
}

}  // namespace

bool NativeUI::install() {
  checkNativeAssets();
  gHasDiscordUrl = !resolveDiscordUrl().empty();
  bool ok = true;
  if (!gBuildTablineNext) {
    gBuildTablineNext = reinterpret_cast<BuildTablineFn>(
        patch::hookCall(kMapBuildTablineCall, reinterpret_cast<void*>(&onMapBuildTabline), kBuildTablineExpected, "map-tabline"));
    ok = ok && (gBuildTablineNext != nullptr);
  }
  if (!gMapHandleClickNext) {
    gMapHandleClickNext = reinterpret_cast<MapHandleClickFn>(
        patch::hookVtable(kMapHandleClickSlot, reinterpret_cast<void*>(&onMapHandleClick), kMapHandleClickExpected, "map-click"));
    ok = ok && (gMapHandleClickNext != nullptr);
  }
  {
    // Allow gamepad / keyboard tab cycling in MapMenu::HandleSpecialInputCode to reach tab 5 (id 33 = Online).
    static constexpr uint8_t kCmpOld[3] = {0x83, 0xF8, 0x20};
    static constexpr uint8_t kCmpNew[3] = {0x83, 0xF8, 0x21};
    static constexpr uint8_t kMovOld[5] = {0xB8, 0x20, 0x00, 0x00, 0x00};
    static constexpr uint8_t kMovNew[5] = {0xB8, 0x21, 0x00, 0x00, 0x00};
    patch::patchBytes(kMapTabMaxCmpSite, kCmpOld, kCmpNew, sizeof kCmpOld, "map-tab-max");
    patch::patchBytes(kMapTabWrapMovSite, kMovOld, kMovNew, sizeof kMovOld, "map-tab-wrap");
  }
  if (!gStartHandleClickNext) {
    gStartHandleClickNext = reinterpret_cast<MapHandleClickFn>(
        patch::hookVtable(kStartHandleClickSlot, reinterpret_cast<void*>(&onStartHandleClick), kStartHandleClickExpected, "start-click"));
  }
  if (!gLoadFormatNext) {
    gLoadFormatNext = reinterpret_cast<BSStringFormatFn>(
        patch::hookCall(kLoadingSlideFmtCall, reinterpret_cast<void*>(&onLoadingSlideFormat), kBSStringFormatExpected, "loading-slide"));
  }
  return ok;
}

void NativeUI::reset() {
  gLastHud = nullptr;
  gLastStartMenu = nullptr;
  for (auto& t : gCompassTiles) t = nullptr;
  for (auto& c : gCompassRgb) c = 0u;
  gTileDlgPanel = gTileDlgHeader = gTileDlgBody = nullptr;
  gDlgXmlTriedForHud = false;
  gDlgShownLogged = false;
  gLastMap = nullptr;
  gTilePartyStatus = nullptr;
  gTileEmpty = nullptr;
  gTileInviteBar = nullptr;
  gTileInviteText = nullptr;
  gTileBtnAccept = nullptr;
  gTileBtnDecline = nullptr;
  for (auto& t : gTileRows) t = nullptr;
  gTileBtnTravel = gTileBtnInvite = gTileBtnParty = nullptr;
  gTileBtnQuestSync = gTileBtnNametags = gTileBtnDialogue = gTileBtnPvp = nullptr;
  for (auto& s : gRowSlots) s = 0;
  gSelectedSlot = 0;
  gPendingActions = {};
  clearStringCaches();
}

bool NativeUI::hasNativeDialogue() { return gTileDlgPanel != nullptr; }

void NativeUI::frame(bool active, const std::vector<Puppets::TagInfo>& tags, const PartyView& party, const Options& opts,
                     const Overlay::DialogueBanner& dialogue) {
  gMySlot = party.mySlot;
  gMyPartyId = party.myPartyId;
  gPendingInviteFrom = party.pendingInviteFrom;
  std::memset(gSlotParty, 0, sizeof gSlotParty);
  for (const auto& [slot, pid] : party.slotParty) {
    if (slot < 16) gSlotParty[slot] = pid;
  }

  // Keep selected slot valid; auto-select first connected player if nothing is selected.
  bool selValid = false;
  for (const auto& t : tags)
    if (t.slot == gSelectedSlot) selValid = true;
  if (!selValid) gSelectedSlot = tags.empty() ? 0 : tags[0].slot;

  CompassItem compItems[kMaxCompass] = {};
  OnlineUiSnapshot ui;

  // Party header status text.
  if (party.myPartyId == 0) {
    std::snprintf(ui.statusText, sizeof ui.statusText, "STATUS: SOLO  (%zu ONLINE)", tags.size() + (active ? 1u : 0u));
  } else {
    size_t partyCount = 0;
    for (const auto& [s, pid] : party.slotParty)
      if (pid == party.myPartyId) ++partyCount;
    const bool isLeader = (party.myPartyId == party.mySlot);
    std::snprintf(ui.statusText, sizeof ui.statusText, "PARTY #%u (%zu) - %s", party.myPartyId, partyCount, isLeader ? "LEADER" : "MEMBER");
  }

  ui.hasInvite = active && party.pendingInviteFrom != 0;
  if (ui.hasInvite) {
    std::snprintf(ui.inviteText, sizeof ui.inviteText, "PARTY INVITE FROM %s",
                  party.pendingInviteName.empty() ? "PLAYER" : party.pendingInviteName.c_str());
  }

  const size_t nComp = (std::min)(tags.size(), kMaxCompass);
  const size_t nRows = active ? (std::min)(tags.size(), kMaxRows) : 0;
  ui.rowCount = nRows;
  ui.selectedSlot = gSelectedSlot;

  for (size_t i = 0; i < nComp; ++i) {
    const auto& tag = tags[i];
    const auto it = party.slotParty.find(tag.slot);
    const uint8_t theirParty = it == party.slotParty.end() ? 0 : it->second;
    const bool sameParty = (party.myPartyId == theirParty);

    compItems[i].relativeBearing = tag.relativeBearing;
    compItems[i].valid = tag.samePlace;
    compItems[i].rgb = tag.pillColor != 0 ? (tag.pillColor & 0x00FFFFFFu) : (sameParty ? kDefaultPartyRgb : kDefaultOtherRgb);

    if (i < nRows) {
      ui.rowSlots[i] = tag.slot;
      char badge[40] = {};
      if (theirParty != 0 && theirParty == party.myPartyId)
        std::strcat(badge, " [PARTY]");
      else if (theirParty != 0)
        std::strcat(badge, " [OTHER PARTY]");
      if (tag.pvp) std::strcat(badge, " [PvP]");

      if (!tag.talkingTo.empty()) {
        std::snprintf(ui.rowText[i], sizeof ui.rowText[i], "%s%s - Talking to %s", tag.name.c_str(), badge, tag.talkingTo.c_str());
      } else if (tag.samePlace) {
        const int meters = static_cast<int>(tag.distance / kUnitsPerMeter + 0.5f);
        std::snprintf(ui.rowText[i], sizeof ui.rowText[i], "%s%s - %dm", tag.name.c_str(), badge, meters);
      } else {
        std::snprintf(ui.rowText[i], sizeof ui.rowText[i], "%s%s - Other Cell", tag.name.c_str(), badge);
      }
    }
  }

  // Right-hand action button labels & enabled states.
  ui.canTravel = active && gSelectedSlot != 0;
  std::snprintf(ui.btnTravel, sizeof ui.btnTravel, "Fast Travel to Player");

  const uint8_t selParty = gSelectedSlot < 16 ? gSlotParty[gSelectedSlot] : 0;
  const bool iAmLeader = (party.myPartyId != 0 && party.myPartyId == party.mySlot);
  const bool selInMyParty = (party.myPartyId != 0 && selParty == party.myPartyId);
  if (selInMyParty && iAmLeader) {
    ui.canInviteOrKick = active && gSelectedSlot != 0;
    std::snprintf(ui.btnInvite, sizeof ui.btnInvite, "Kick from Party");
  } else {
    ui.canInviteOrKick = active && gSelectedSlot != 0 && !selInMyParty && (party.myPartyId == 0 || iAmLeader);
    std::snprintf(ui.btnInvite, sizeof ui.btnInvite, "Invite to Party");
  }

  std::snprintf(ui.btnParty, sizeof ui.btnParty, party.myPartyId != 0 ? "Leave Party" : "Create Party");
  std::snprintf(ui.btnQuest, sizeof ui.btnQuest, "Quest Sync: %s", opts.questSyncEnabled ? (party.myPartyId ? "Party" : "On") : "Off");
  std::snprintf(ui.btnTags, sizeof ui.btnTags, "Nametags: %s", opts.showNametags ? "On" : "Off");
  std::snprintf(ui.btnDlg, sizeof ui.btnDlg, "Dialogue Box: %s", opts.showDialogueBox ? "On" : "Off");
  std::snprintf(ui.btnPvp, sizeof ui.btnPvp, "PvP: %s", opts.pvpEnabled ? "On" : "Off");

  HudDialogueSnapshot dlgSnap;
  dlgSnap.visible = active && opts.showDialogueBox && dialogue.active && !game::isPipBoyOpen() && game::activeDialogNpc() == 0;
  if (dlgSnap.visible) {
    const std::string npc = dialogue.npcName.empty() ? "NPC" : dialogue.npcName;
    std::snprintf(dlgSnap.header, sizeof dlgSnap.header, "%s  -  %s", dialogue.playerName.c_str(), npc.c_str());
    if (dialogue.lines.empty()) {
      std::snprintf(dlgSnap.body, sizeof dlgSnap.body, "In conversation...");
    } else {
      auto fmtLine = [](const Overlay::DialogueLine& ln) {
        return ln.isPlayer ? ("> " + ln.speaker + ": " + ln.text) : (ln.speaker + ": " + ln.text);
      };
      // Show the last 2 lines (e.g. teammate's choice + NPC's reply), falling back to the latest
      // line alone when two long paragraphs would make the HUD panel too tall.
      const size_t n = dialogue.lines.size();
      std::string combined = fmtLine(dialogue.lines[n - 1]);
      if (n >= 2) {
        const std::string prev = fmtLine(dialogue.lines[n - 2]);
        if (prev.size() + combined.size() <= 240) combined = prev + "\n" + combined;
      }
      std::strncpy(dlgSnap.body, combined.c_str(), sizeof(dlgSnap.body) - 1);
      dlgSnap.body[sizeof(dlgSnap.body) - 1] = '\0';
    }
  }

  char verStr[32];
  std::snprintf(verStr, sizeof verStr, "v%s", fo3coop::kModVersion);
  if (allowLooseInterfaceTexturesGuarded())
    LOG_INFO("native-ui: menus may use loose textures now (bInvalidateOlderFiles was off): the co-op logo and loading slide are loose files");
  updateStartMenuBadgeGuarded(verStr);
  updateLoadingTipGuarded();
  updateCompassAndDialogueGuarded(active, compItems, nComp, dlgSnap);
  updateOnlineUiGuarded(ui);
}

NativeUI::Actions NativeUI::consumeActions() {
  const Actions a = gPendingActions;
  gPendingActions = {};
  return a;
}
