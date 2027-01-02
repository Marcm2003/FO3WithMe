#include "ui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "imgui_internal.h"

namespace dk {
namespace {

ImFont *gBody = nullptr, *gBold = nullptr, *gTitle = nullptr, *gMono = nullptr;
float gScale = 1;

// Segoe Fluent Icons (Segoe MDL2 on Windows 10).
#define ICON_PLAY "\xEE\x9D\xA8"      // E768
#define ICON_STOP "\xEE\x9C\x9A"      // E71A
#define ICON_CAMERA "\xEE\x9C\xA2"    // E722
#define ICON_RECORD "\xEE\x9F\x88"    // E7C8
#define ICON_MUTE "\xEE\x9D\x8F"      // E74F
#define ICON_VOLUME "\xEE\x9D\xA7"    // E767
#define ICON_POPOUT "\xEE\xA2\xA7"    // E8A7
#define ICON_ADD "\xEE\x9C\x90"       // E710
#define ICON_DELETE "\xEE\x9D\x8D"    // E74D
#define ICON_FOLDER "\xEE\xA2\xB7"    // E8B7
#define ICON_GRID "\xEE\xA0\x8A"      // E80A
#define ICON_SINGLE "\xEE\x9C\xB7"    // E737
#define ICON_KEYBOARD "\xEE\x9D\xA5"  // E765
#define ICON_PAD "\xEE\x9F\xBC"       // E7FC

constexpr ImU32 kBack = IM_COL32(14, 17, 19, 255), kPanel = IM_COL32(21, 25, 28, 255), kCard = IM_COL32(28, 33, 37, 255),
                kLine = IM_COL32(40, 47, 52, 255), kText = IM_COL32(226, 232, 234, 255), kDim = IM_COL32(134, 147, 153, 255),
                kAccent = IM_COL32(107, 212, 133, 255), kRed = IM_COL32(240, 96, 92, 255), kAmber = IM_COL32(244, 184, 84, 255);

ImU32 colorOf(const InstanceConfig& c) { return ImGui::ColorConvertFloat4ToU32(ImVec4(c.color[0], c.color[1], c.color[2], 1)); }
float px(float v) { return std::floor(v * gScale); }

void dim(const char* text) {
  ImGui::PushStyleColor(ImGuiCol_Text, kDim);
  ImGui::TextUnformatted(text);
  ImGui::PopStyleColor();
}

void tip(const char* text) {
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", text);
}

bool iconButton(const char* icon, const char* id, const char* hint, bool on = false, ImU32 color = kText) {
  ImGui::PushID(id);
  ImGui::PushStyleColor(ImGuiCol_Button, on ? IM_COL32(60, 70, 76, 255) : IM_COL32(0, 0, 0, 0));
  ImGui::PushStyleColor(ImGuiCol_Text, color);
  const bool hit = ImGui::Button(icon, ImVec2(px(32), 0));
  ImGui::PopStyleColor(2);
  ImGui::PopID();
  tip(hint);
  return hit;
}

bool mainButton(const char* label, ImU32 color, ImVec2 size = {}) {
  const ImVec4 c = ImGui::ColorConvertU32ToFloat4(color);
  ImGui::PushStyleColor(ImGuiCol_Button, color);
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(std::min(c.x * 1.1f, 1.f), std::min(c.y * 1.1f, 1.f), std::min(c.z * 1.1f, 1.f), 1));
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(c.x * 0.85f, c.y * 0.85f, c.z * 0.85f, 1));
  ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(12, 18, 14, 255));
  ImGui::PushFont(gBold);
  const bool hit = ImGui::Button(label, size);
  ImGui::PopFont();
  ImGui::PopStyleColor(4);
  return hit;
}

ImU32 stateColor(const Instance& i) {
  const std::string s = i.stateText();
  return s == "Running" ? kAccent : s == "Stopped" ? kDim : kAmber;
}

const char* inputName(InputKind k) {
  static constexpr const char* names[] = {"Keyboard and mouse", "Its own keyboard / mouse", "Gamepad 1", "Gamepad 2", "Gamepad 3", "Gamepad 4", "Nothing"};
  return names[static_cast<int>(k)];
}

struct Size {
  const char* name;
  int w, h;
};
constexpr Size kSizes[] = {{"720p   1280 x 720", 1280, 720}, {"900p   1600 x 900", 1600, 900}, {"1080p   1920 x 1080", 1920, 1080}, {"1440p   2560 x 1440", 2560, 1440},
                           {"4K   3840 x 2160", 3840, 2160}, {"Ultrawide   2560 x 1080", 2560, 1080}, {"Vertical   1080 x 1920", 1080, 1920}};

}  // namespace

void Ui::loadStyle(float scale) {
  gScale = scale;
  ImGuiStyle& s = ImGui::GetStyle();
  s = ImGuiStyle();
  s.WindowPadding = {16, 14};
  s.FramePadding = {11, 7};
  s.ItemSpacing = {9, 9};
  s.ItemInnerSpacing = {8, 6};
  s.FrameRounding = 6;
  s.ChildRounding = 9;
  s.PopupRounding = 8;
  s.GrabRounding = 6;
  s.ScrollbarRounding = 8;
  s.ScrollbarSize = 11;
  s.TabRounding = 6;
  s.WindowBorderSize = s.ChildBorderSize = s.FrameBorderSize = 0;
  s.TabBarBorderSize = 0;
  s.TabBarOverlineSize = 0;
  s.HoverDelayNormal = 0.35f;
  auto set = [&](ImGuiCol c, ImU32 v) { s.Colors[c] = ImGui::ColorConvertU32ToFloat4(v); };
  set(ImGuiCol_Text, kText);
  set(ImGuiCol_TextDisabled, kDim);
  set(ImGuiCol_WindowBg, kBack);
  set(ImGuiCol_ChildBg, IM_COL32(0, 0, 0, 0));
  set(ImGuiCol_PopupBg, IM_COL32(33, 39, 43, 255));
  set(ImGuiCol_Border, kLine);
  set(ImGuiCol_FrameBg, IM_COL32(38, 45, 50, 255));
  set(ImGuiCol_FrameBgHovered, IM_COL32(47, 56, 62, 255));
  set(ImGuiCol_FrameBgActive, IM_COL32(54, 64, 71, 255));
  set(ImGuiCol_Button, IM_COL32(44, 52, 58, 255));
  set(ImGuiCol_ButtonHovered, IM_COL32(56, 66, 73, 255));
  set(ImGuiCol_ButtonActive, IM_COL32(66, 78, 86, 255));
  set(ImGuiCol_Header, IM_COL32(48, 58, 64, 255));
  set(ImGuiCol_HeaderHovered, IM_COL32(54, 65, 72, 255));
  set(ImGuiCol_HeaderActive, IM_COL32(62, 74, 82, 255));
  set(ImGuiCol_CheckMark, kAccent);
  set(ImGuiCol_SliderGrab, kAccent);
  set(ImGuiCol_SliderGrabActive, kAccent);
  set(ImGuiCol_Tab, IM_COL32(0, 0, 0, 0));
  set(ImGuiCol_TabHovered, IM_COL32(48, 58, 64, 255));
  set(ImGuiCol_TabSelected, IM_COL32(40, 48, 53, 255));
  set(ImGuiCol_ScrollbarBg, IM_COL32(0, 0, 0, 0));
  set(ImGuiCol_ScrollbarGrab, IM_COL32(56, 66, 73, 255));
  set(ImGuiCol_TextSelectedBg, IM_COL32(107, 212, 133, 90));
  set(ImGuiCol_ModalWindowDimBg, IM_COL32(0, 0, 0, 150));
  s.ScaleAllSizes(scale);

  ImFontAtlas* atlas = ImGui::GetIO().Fonts;
  atlas->Clear();
  static constexpr ImWchar text[] = {0x20, 0x17F, 0x2010, 0x2026, 0x20AC, 0x20AC, 0};
  static constexpr ImWchar icons[] = {0xE700, 0xE8FF, 0};
  auto exists = [](const char* f) { return GetFileAttributesA(f) != INVALID_FILE_ATTRIBUTES; };
  const char* iconFile = exists("C:\\Windows\\Fonts\\SegoeIcons.ttf") ? "C:\\Windows\\Fonts\\SegoeIcons.ttf" : "C:\\Windows\\Fonts\\segmdl2.ttf";
  auto font = [&](const char* file, float size, bool withIcons) {
    ImFont* f = exists(file) ? atlas->AddFontFromFileTTF(file, std::floor(size * scale), nullptr, text) : atlas->AddFontDefault();
    if (withIcons && exists(iconFile)) {
      ImFontConfig c;
      c.MergeMode = true;
      c.GlyphOffset.y = std::floor(3 * scale);
      atlas->AddFontFromFileTTF(iconFile, std::floor((size - 1) * scale), &c, icons);
    }
    return f;
  };
  gBody = font("C:\\Windows\\Fonts\\segoeui.ttf", 18, true);
  gBold = font("C:\\Windows\\Fonts\\seguisb.ttf", 18, true);
  gTitle = font("C:\\Windows\\Fonts\\seguisb.ttf", 23, false);
  gMono = font(exists("C:\\Windows\\Fonts\\CascadiaMono.ttf") ? "C:\\Windows\\Fonts\\CascadiaMono.ttf" : "C:\\Windows\\Fonts\\consola.ttf", 15, false);
}

Ui::~Ui() {
  for (auto& [i, v] : views_)
    if (v.thumbnail) DwmUnregisterThumbnail(v.thumbnail);
}

// ── Live view ───────────────────────────────────────────────────────────────────────────────────

void Ui::liveView(Instance& i, ImVec2 min, ImVec2 max) {
  View& v = views_[&i];
  if (v.window != i.window) {
    if (v.thumbnail) DwmUnregisterThumbnail(v.thumbnail);
    v.thumbnail = nullptr;
    v.window = i.window;
    if (v.window && FAILED(DwmRegisterThumbnail(app_.hwnd, v.window, &v.thumbnail))) v.thumbnail = nullptr;
  }
  if (!v.thumbnail) return;
  // The view is drawn over the DevKit's own pixels: step aside for a menu on top of it.
  for (const ImGuiWindow* w : GImGui->Windows)
    if (w->WasActive && (w->Flags & (ImGuiWindowFlags_Popup | ImGuiWindowFlags_Tooltip | ImGuiWindowFlags_Modal)) && ImRect(min, max).Overlaps(w->Rect())) return;
  DWM_THUMBNAIL_PROPERTIES p{};
  p.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE | DWM_TNP_SOURCECLIENTAREAONLY | DWM_TNP_OPACITY;
  p.rcDestination = {static_cast<LONG>(min.x), static_cast<LONG>(min.y), static_cast<LONG>(max.x), static_cast<LONG>(max.y)};
  p.fVisible = TRUE;
  p.fSourceClientAreaOnly = TRUE;
  p.opacity = 255;
  v.drawn = SUCCEEDED(DwmUpdateThumbnailProperties(v.thumbnail, &p));
}

// ── Layout ──────────────────────────────────────────────────────────────────────────────────────

void Ui::draw() {
  for (auto& [i, v] : views_) v.drawn = false;
  const ImGuiViewport* screen = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(screen->Pos);
  ImGui::SetNextWindowSize(screen->Size);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
  ImGui::Begin("main", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);

  Settings& s = app_.settings;
  const float top = px(60), grip = px(8);
  const ImVec2 all = screen->Size;
  s.sidebar = std::clamp(s.sidebar, 270.f, 460.f);
  s.bottom = std::clamp(s.bottom, 150.f, std::max(150.f, (all.y - top) / gScale - 220.f));
  const float side = px(s.sidebar), bottom = px(s.bottom);

  auto region = [&](const char* id, ImVec2 size, ImVec2 padding, ImU32 color, auto body, ImGuiWindowFlags flags = 0) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, padding);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, color);
    ImGui::BeginChild(id, size, ImGuiChildFlags_AlwaysUseWindowPadding, flags);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(px(9), px(9)));
    body();
    ImGui::PopStyleVar();
    ImGui::EndChild();
  };
  auto splitter = [&](const char* id, ImVec2 size, ImGuiMouseCursor cursor) {
    ImGui::InvisibleButton(id, size);
    if (ImGui::IsItemHovered() || ImGui::IsItemActive()) {
      ImGui::SetMouseCursor(cursor);
      ImGui::GetWindowDrawList()->AddRectFilled(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), IM_COL32(107, 212, 133, 50));
    }
    return ImGui::IsItemActive();
  };

  region("top", {all.x, top}, {px(18), px(12)}, kPanel, [&] { topBar(); }, ImGuiWindowFlags_NoScrollbar);
  region("side", {side, all.y - top}, {px(14), px(14)}, kPanel, [&] { sidebar(); });
  ImGui::SameLine();
  if (splitter("split-side", {grip, all.y - top}, ImGuiMouseCursor_ResizeEW)) s.sidebar += ImGui::GetIO().MouseDelta.x / gScale;
  ImGui::SameLine();
  ImGui::BeginGroup();
  const float width = all.x - side - grip;
  const ImVec2 stageSize{width, all.y - top - bottom - grip};
  region("stage", stageSize, {px(6), px(14)}, kBack, [&] { stage({stageSize.x - px(20), stageSize.y - px(20)}); }, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  if (splitter("split-bottom", {width, grip}, ImGuiMouseCursor_ResizeNS)) s.bottom -= ImGui::GetIO().MouseDelta.y / gScale;
  region("bottom", {width, bottom}, {px(14), px(8)}, kPanel, [&] {
    if (ImGui::BeginTabBar("tabs")) {
      auto tab = [&](const char* name, auto body) {
        if (!ImGui::BeginTabItem(name)) return;
        ImGui::Dummy({0, px(2)});
        body();
        ImGui::EndTabItem();
      };
      tab("  Logs  ", [&] { logsTab(); });
      tab("  Console  ", [&] { consoleTab(); });
      tab("  Scenarios  ", [&] { scenariosTab(); });
      tab("  Capture  ", [&] { captureTab(); });
      ImGui::EndTabBar();
    }
  }, ImGuiWindowFlags_NoScrollbar);
  ImGui::EndGroup();
  ImGui::End();
  ImGui::PopStyleVar(3);

  closeDialog();
  toasts();

  for (auto it = views_.begin(); it != views_.end();) {
    const bool exists = std::any_of(app_.instances.begin(), app_.instances.end(), [&](auto& i) { return i.get() == it->first; });
    if (!exists) {
      if (it->second.thumbnail) DwmUnregisterThumbnail(it->second.thumbnail);
      it = views_.erase(it);
      continue;
    }
    if (!it->second.drawn && it->second.thumbnail) {
      DWM_THUMBNAIL_PROPERTIES p{};
      p.dwFlags = DWM_TNP_VISIBLE;
      DwmUpdateThumbnailProperties(it->second.thumbnail, &p);
    }
    ++it;
  }
  if (toPlay_) {
    Instance* i = toPlay_;
    toPlay_ = nullptr;
    const InputKind k = i->config.input;
    if (!i->live()) app_.toast(i->config.name + " is not ready yet", true);
    else if (k == InputKind::KeyboardMouse || k == InputKind::Devices) app_.input.play(app_.instances, k == InputKind::KeyboardMouse ? i : nullptr);
    else app_.toast(i->config.name + " is played with: " + inputName(k));
  }
  if (toRemove_) app_.remove(toRemove_), toRemove_ = nullptr;
}

void Ui::topBar() {
  ImGui::PushFont(gTitle);
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted("FO3WithMe");
  ImGui::SameLine(0, px(7));
  ImGui::PushStyleColor(ImGuiCol_Text, kAccent);
  ImGui::TextUnformatted("DevKit");
  ImGui::PopStyleColor();
  ImGui::PopFont();

  ImGui::SameLine(0, px(28));
  const bool running = app_.anyRunning();
  const bool stopped = std::any_of(app_.instances.begin(), app_.instances.end(), [](auto& i) { return !i->running(); });
  ImGui::BeginDisabled(app_.launching() || !stopped);
  if (mainButton(app_.launching() ? "Launching..." : ICON_PLAY "  Launch all", kAccent, {px(138), 0})) app_.launch();
  ImGui::EndDisabled();
  ImGui::SameLine();
  ImGui::BeginDisabled(!running && !app_.launching());
  if (ImGui::Button(ICON_STOP "  Stop all")) app_.stopAll();
  ImGui::EndDisabled();
  ImGui::SameLine(0, px(20));
  if (iconButton(ICON_GRID, "grid", "Every window side by side", app_.settings.grid)) app_.settings.grid = true;
  ImGui::SameLine(0, px(2));
  if (iconButton(ICON_SINGLE, "single", "Only the selected window, large", !app_.settings.grid)) app_.settings.grid = false;
  ImGui::SameLine(0, px(20));
  ImGui::AlignTextToFramePadding();
  if (app_.input.playing()) {
    ImGui::PushStyleColor(ImGuiCol_Text, kAmber);
    ImGui::Text("Playing%s%s: press Right Ctrl to get the mouse back", app_.input.focus() ? " " : "", app_.input.focus() ? app_.input.focus()->config.name.c_str() : "");
    ImGui::PopStyleColor();
  } else if (running) {
    dim("Click a window to play it. Right Ctrl gives the mouse back; Ctrl+1, Ctrl+2... jump to a window.");
  } else if (app_.mock) {
    dim("Mock mode: test windows instead of Fallout 3");
  }
}

// ── Sidebar ─────────────────────────────────────────────────────────────────────────────────────

void Ui::sidebar() {
  int n = 0;
  for (auto& i : app_.instances) card(*i, n++);
  if (app_.instances.size() < 8 && ImGui::Button(ICON_ADD "  Add a player", {-1, 0})) app_.selected = app_.add();

  ImGui::Dummy({0, px(6)});
  dim("Build folder (fo3coop.exe)");
  static char build[512];
  if (!ImGui::IsAnyItemActive()) snprintf(build, sizeof build, "%s", app_.settings.buildDir.c_str());
  ImGui::SetNextItemWidth(-1);
  if (ImGui::InputText("##build", build, sizeof build)) app_.settings.buildDir = build;
  tip(app_.settings.buildDir.c_str());
  dim("Port");
  ImGui::SameLine(px(110));
  ImGui::SetNextItemWidth(-1);
  if (ImGui::InputInt("##port", &app_.settings.port, 0)) app_.settings.port = std::clamp(app_.settings.port, 1024, 65535);
}

void Ui::card(Instance& i, int index) {
  InstanceConfig& c = i.config;
  const bool running = i.running();
  ImGui::PushID(&i);
  ImGui::PushStyleColor(ImGuiCol_ChildBg, kCard);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(px(14), px(12)));
  ImGui::BeginChild("card", {0, 0}, ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
  ImGui::PopStyleVar();
  ImGui::PopStyleColor();
  ImDrawList* d = ImGui::GetWindowDrawList();
  const ImVec2 p = ImGui::GetWindowPos();
  d->AddRectFilled(p, {p.x + px(4), p.y + ImGui::GetWindowHeight()}, colorOf(c), px(9), ImDrawFlags_RoundCornersLeft);

  const float right = ImGui::GetContentRegionMax().x;
  ImGui::PushFont(gBold);
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(c.name.c_str());
  ImGui::PopFont();
  ImGui::SameLine();
  dim(c.host ? "host" : "guest");
  const char* state = i.stateText();
  ImGui::SameLine(right - px(36) - ImGui::CalcTextSize(state).x - px(6));
  ImGui::PushStyleColor(ImGuiCol_Text, stateColor(i));
  ImGui::TextUnformatted(state);
  ImGui::PopStyleColor();
  ImGui::SameLine(right - px(32));
  if (!running) {
    ImGui::BeginDisabled(app_.launching());
    if (iconButton(ICON_PLAY, "go", "Launch this one", false, kAccent)) app_.launch(&i);
    ImGui::EndDisabled();
  } else if (iconButton(ICON_STOP, "stop", i.stopAskedAt ? "Close it now" : "Close this game", false, kRed)) {
    if (i.stopAskedAt) i.kill();
    else i.askStop();
  }

  // What plays it.
  ImGui::SetNextItemWidth(-1);
  const bool isPad = c.input >= InputKind::Pad1 && c.input <= InputKind::Pad4;
  const std::string current = std::string(isPad ? ICON_PAD "  " : ICON_KEYBOARD "  ") + inputName(c.input);
  if (ImGui::BeginCombo("##input", current.c_str())) {
    for (int k = 0; k <= static_cast<int>(InputKind::None); ++k) {
      const auto kind = static_cast<InputKind>(k);
      std::string label = inputName(kind);
      if (kind >= InputKind::Pad1 && kind <= InputKind::Pad4 && !app_.input.pad(k - static_cast<int>(InputKind::Pad1))) label += "  (not connected)";
      if (ImGui::Selectable(label.c_str(), c.input == kind)) {
        c.input = kind;
        app_.setPad(&i);
      }
    }
    ImGui::EndCombo();
  }
  if (c.input == InputKind::Devices) {
    auto pick = [&](const char* id, const char* empty, bool keyboard, std::string& path) {
      std::string label = empty;
      for (const auto& dev : app_.input.devices())
        if (dev.path == path) label = dev.label;
      ImGui::SetNextItemWidth(-1);
      if (!ImGui::BeginCombo(id, label.c_str())) return;
      if (ImGui::Selectable(empty, path.empty())) path.clear();
      for (const auto& dev : app_.input.devices())
        if (dev.keyboard == keyboard && ImGui::Selectable(dev.label.c_str(), dev.path == path)) path = dev.path;
      ImGui::EndCombo();
    };
    pick("##keyboard", "No keyboard", true, c.keyboard);
    pick("##mouse", "No mouse", false, c.mouse);
  }

  // Render size, fixed while it runs.
  std::string size = std::to_string(c.width) + " x " + std::to_string(c.height);
  for (const auto& z : kSizes)
    if (z.w == c.width && z.h == c.height) size = z.name;
  ImGui::BeginDisabled(running);
  ImGui::SetNextItemWidth(-1);
  if (ImGui::BeginCombo("##size", size.c_str())) {
    for (const auto& z : kSizes)
      if (ImGui::Selectable(z.name, z.w == c.width && z.h == c.height)) c.width = z.w, c.height = z.h;
    ImGui::EndCombo();
  }
  tip(running ? "The render size changes at the next launch" : "What the game renders, and so the sharpest capture. The live view fits any size.");
  ImGui::EndDisabled();

  if (!running) {
    ImGui::ColorEdit3("##color", c.color, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel);
    ImGui::SameLine();
    static std::map<Instance*, std::string> editing;
    char name[24];
    snprintf(name, sizeof name, "%s", c.name.c_str());
    ImGui::SetNextItemWidth(app_.instances.size() > 1 ? -px(41) : -1);
    if (ImGui::InputText("##name", name, sizeof name, ImGuiInputTextFlags_EnterReturnsTrue) || ImGui::IsItemDeactivatedAfterEdit()) {
      const std::string wanted = safeName(name);
      const bool taken = std::any_of(app_.instances.begin(), app_.instances.end(), [&](auto& o) { return o.get() != &i && _stricmp(o->config.name.c_str(), wanted.c_str()) == 0; });
      if (taken) app_.toast("There is already a " + wanted, true);
      else if (!wanted.empty() && wanted != c.name) {
        c.name = wanted;
        i.pipe.open(c.name);
      }
    }
    tip("Name: letters and digits. It names the log and the character record.");
    if (app_.instances.size() > 1) {
      ImGui::SameLine();
      if (iconButton(ICON_DELETE, "remove", "Remove this player")) toRemove_ = &i;
    }
    if (!c.host && ImGui::SmallButton("Make it the host")) {
      if (app_.anyRunning()) app_.toast("Stop the session first", true);
      else {
        for (auto& o : app_.instances) o->config.host = false;
        c.host = true;
      }
    }
  } else if (i.live() && !i.status.empty()) {
    const std::string line = i.stat("phase") + "   players " + i.stat("players") + "   cell " + i.stat("cell");
    dim(line.c_str());
    dim(("at " + i.stat("x") + ", " + i.stat("y") + ", " + i.stat("z")).c_str());
  }
  ImGui::EndChild();
  if (ImGui::IsItemClicked()) app_.selected = &i;
  if (app_.selected == &i) ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), IM_COL32(80, 94, 102, 255), px(9));
  (void)index;
  ImGui::PopID();
}

// ── Stage ───────────────────────────────────────────────────────────────────────────────────────

void Ui::stage(ImVec2 size) {
  std::vector<Instance*> shown;
  for (auto& i : app_.instances)
    if (app_.settings.grid || i.get() == app_.selected) shown.push_back(i.get());
  const int count = static_cast<int>(shown.size());
  const float gap = px(12), bar = px(44);
  // The number of columns that gives the largest 16:9 views.
  int columns = 1;
  float best = 0;
  for (int c = 1; c <= count; ++c) {
    const int rows = (count + c - 1) / c;
    const float w = (size.x - gap * (c - 1)) / c, h = (size.y - gap * (rows - 1)) / rows - bar;
    const float fit = std::min(w, h * 16 / 9);
    if (fit > best) best = fit, columns = c;
  }
  const int rows = (count + columns - 1) / columns;
  const ImVec2 cell{std::floor((size.x - gap * (columns - 1)) / columns), std::floor((size.y - gap * (rows - 1)) / rows)};
  const ImVec2 origin = ImGui::GetCursorPos();
  for (int n = 0; n < count; ++n) {
    ImGui::SetCursorPos({origin.x + (n % columns) * (cell.x + gap), origin.y + (n / columns) * (cell.y + gap)});
    panel(*shown[n], cell);
  }
}

void Ui::panel(Instance& i, ImVec2 size) {
  ImGui::PushID(&i);
  ImGui::PushStyleColor(ImGuiCol_ChildBg, kPanel);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(px(10), px(6)));
  ImGui::BeginChild("panel", size, ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::PopStyleVar();
  ImGui::PopStyleColor();
  ImDrawList* d = ImGui::GetWindowDrawList();
  const ImVec2 p = ImGui::GetWindowPos();
  const float bar = px(44);

  ImGui::AlignTextToFramePadding();
  const ImVec2 at = ImGui::GetCursorScreenPos();
  d->AddCircleFilled({at.x + px(6), at.y + ImGui::GetFrameHeight() / 2}, px(5), colorOf(i.config));
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() + px(20));
  ImGui::PushFont(gBold);
  ImGui::TextUnformatted(i.config.name.c_str());
  ImGui::PopFont();
  ImGui::SameLine(0, px(12));
  if (const Recorder* r = app_.recorder(&i)) {
    ImGui::PushStyleColor(ImGuiCol_Text, kRed);
    const int s = static_cast<int>(r->seconds());
    ImGui::Text("REC %d:%02d", s / 60, s % 60);
    ImGui::PopStyleColor();
  } else {
    dim((std::to_string(i.config.width) + " x " + std::to_string(i.config.height)).c_str());
  }
  ImGui::SameLine(size.x - px(10) - px(32) * 4 - px(2) * 3);
  ImGui::BeginDisabled(!i.live());
  if (iconButton(ICON_CAMERA, "shot", "Screenshot (size in the Capture tab)")) app_.shot(&i);
  ImGui::SameLine(0, px(2));
  const bool rec = app_.recording(&i);
  if (iconButton(rec ? ICON_STOP : ICON_RECORD, "rec", rec ? "Stop recording" : "Record a clip", rec, kRed)) app_.toggleRecord(&i);
  ImGui::SameLine(0, px(2));
  if (iconButton(i.muted ? ICON_MUTE : ICON_VOLUME, "mute", i.muted ? "Turn its sound on" : "Mute this game", i.muted)) app_.setMuted(&i, !i.muted);
  ImGui::EndDisabled();
  ImGui::SameLine(0, px(2));
  ImGui::BeginDisabled(!i.window);
  if (iconButton(ICON_POPOUT, "pop", i.poppedOut ? "Back inside the DevKit" : "Show it as a normal window", i.poppedOut)) {
    if (i.poppedOut) i.park();
    else i.popOut();
  }
  ImGui::EndDisabled();

  // The picture, as large as fits with the game's own shape.
  const ImVec2 area{size.x - px(8), size.y - bar - px(4)};
  const float aspect = static_cast<float>(i.config.width) / static_cast<float>(i.config.height);
  ImVec2 fit{area.x, area.x / aspect};
  if (fit.y > area.y) fit = {area.y * aspect, area.y};
  const ImVec2 min{std::floor(p.x + px(4) + (area.x - fit.x) / 2), std::floor(p.y + bar + (area.y - fit.y) / 2)};
  const ImVec2 max{std::floor(min.x + fit.x), std::floor(min.y + fit.y)};
  if (fit.x > 1 && fit.y > 1) {
    d->AddRectFilled(min, max, IM_COL32(9, 11, 12, 255), px(4));
    ImGui::SetCursorScreenPos(min);
    if (ImGui::InvisibleButton("view", {max.x - min.x, max.y - min.y})) {
      app_.selected = &i;
      if (i.running()) toPlay_ = &i;
    }
    if (i.window && !i.poppedOut) liveView(i, min, max);
    if (!views_[&i].drawn) {
      const char* text = i.poppedOut ? "In its own window" : i.running() || app_.launching() ? "Starting..." : "Not running";
      const ImVec2 t = ImGui::CalcTextSize(text);
      d->AddText({(min.x + max.x - t.x) / 2, (min.y + max.y - t.y) / 2}, kDim, text);
    }
    if (app_.input.playing() && (app_.input.focus() == &i || i.driven))
      d->AddRect({min.x - px(2), min.y - px(2)}, {max.x + px(2), max.y + px(2)}, colorOf(i.config), px(4), 0, px(2));
  }
  ImGui::EndChild();
  ImGui::PopID();
}

// ── Tabs ────────────────────────────────────────────────────────────────────────────────────────

static bool containsText(const std::string& text, const char* what) {
  const size_t n = strlen(what);
  if (!n) return true;
  return std::search(text.begin(), text.end(), what, what + n, [](char a, char b) { return tolower(static_cast<unsigned char>(a)) == tolower(static_cast<unsigned char>(b)); }) != text.end();
}

static void logLines(const std::vector<const LogLine*>& lines, bool follow, const App& app) {
  ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(12, 15, 17, 255));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(px(12), px(8)));
  ImGui::BeginChild("lines", {0, 0}, ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_HorizontalScrollbar);
  ImGui::PopStyleVar();
  ImGui::PushFont(gMono);
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(px(8), px(3)));
  ImGuiListClipper clip;
  clip.Begin(static_cast<int>(lines.size()));
  while (clip.Step())
    for (int n = clip.DisplayStart; n < clip.DisplayEnd; ++n) {
      const LogLine& l = *lines[n];
      ImU32 tag = kDim;
      for (auto& i : app.instances)
        if (l.source == i->config.name) tag = colorOf(i->config);
      ImGui::PushStyleColor(ImGuiCol_Text, tag);
      ImGui::Text("%-12.24s", l.source.c_str());
      ImGui::PopStyleColor();
      ImGui::SameLine();
      ImGui::PushStyleColor(ImGuiCol_Text, l.level == 'E' ? kRed : l.level == 'W' ? kAmber : l.level == 'D' ? kDim : IM_COL32(200, 208, 211, 255));
      ImGui::TextUnformatted(l.text.c_str(), l.text.c_str() + l.text.size());
      ImGui::PopStyleColor();
    }
  clip.End();
  if (follow) ImGui::SetScrollY(ImGui::GetScrollMaxY() + 1000);
  ImGui::PopStyleVar();
  ImGui::PopFont();
  ImGui::EndChild();
  ImGui::PopStyleColor();
}

void Ui::logsTab() {
  std::vector<std::string> sources = {"Everything"};
  for (const auto& i : app_.instances) sources.push_back(i->config.name);
  for (const char* s : {"server", "launcher", "console", "devkit"}) sources.push_back(s);
  if (source_ >= static_cast<int>(sources.size())) source_ = 0;
  ImGui::SetNextItemWidth(px(170));
  if (ImGui::BeginCombo("##source", sources[source_].c_str())) {
    for (int n = 0; n < static_cast<int>(sources.size()); ++n)
      if (ImGui::Selectable(sources[n].c_str(), n == source_)) source_ = n;
    ImGui::EndCombo();
  }
  ImGui::SameLine();
  ImGui::SetNextItemWidth(px(260));
  ImGui::InputTextWithHint("##filter", "Filter", filter_, sizeof filter_);
  ImGui::SameLine();
  ImGui::Checkbox("Warnings and errors", &problemsOnly_);
  ImGui::SameLine();
  ImGui::Checkbox("Follow", &follow_);
  ImGui::SameLine(0, px(20));
  if (ImGui::Button("Save logs")) app_.saveLogs();
  tip("Copies this session's logs to a dated folder. It also happens when the last game closes.");
  ImGui::SameLine();
  if (ImGui::Button(ICON_FOLDER "  Saved logs")) openInExplorer(app_.sessionsDir());
  ImGui::SameLine();
  if (ImGui::Button("Clear")) app_.logs.clear();

  std::vector<const LogLine*> lines;
  lines.reserve(app_.logs.lines.size());
  for (const auto& l : app_.logs.lines) {
    if (source_ && l.source != sources[source_] && l.source != sources[source_] + " launcher") continue;
    if (problemsOnly_ && l.level != 'W' && l.level != 'E') continue;
    if (containsText(l.text, filter_)) lines.push_back(&l);
  }
  logLines(lines, follow_, app_);
}

int historyCallback(ImGuiInputTextCallbackData* data) {
  auto* ui = static_cast<Ui*>(data->UserData);
  const int n = static_cast<int>(ui->history_.size());
  if (!n) return 0;
  if (data->EventKey == ImGuiKey_UpArrow) ui->historyAt_ = ui->historyAt_ < 0 ? n - 1 : std::max(0, ui->historyAt_ - 1);
  else if (data->EventKey == ImGuiKey_DownArrow && ui->historyAt_ >= 0) ui->historyAt_ = std::min(n - 1, ui->historyAt_ + 1);
  if (ui->historyAt_ >= 0) {
    data->DeleteChars(0, data->BufTextLen);
    data->InsertChars(0, ui->history_[ui->historyAt_].c_str());
  }
  return 0;
}

void Ui::consoleTab() {
  std::vector<std::string> targets = {"All windows"};
  for (const auto& i : app_.instances) targets.push_back(i->config.name);
  if (target_ >= static_cast<int>(targets.size())) target_ = 0;
  ImGui::SetNextItemWidth(px(170));
  if (ImGui::BeginCombo("##target", targets[target_].c_str())) {
    for (int n = 0; n < static_cast<int>(targets.size()); ++n)
      if (ImGui::Selectable(targets[n].c_str(), n == target_)) target_ = n;
    ImGui::EndCombo();
  }
  ImGui::SameLine();
  ImGui::SetNextItemWidth(-px(90));
  bool go = ImGui::InputTextWithHint("##command", "A Fallout 3 console command: tgm, coc MegatonPlaza, player.additem 0000000F 100", command_, sizeof command_,
                                     ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackHistory, historyCallback, this);
  if (go) ImGui::SetKeyboardFocusHere(-1);
  ImGui::SameLine();
  go |= ImGui::Button("Run", {-1, 0});
  if (go && command_[0]) {
    if (!app_.anyRunning()) app_.toast("No game is running", true);
    app_.console(target_ ? app_.instances[target_ - 1].get() : nullptr, command_);
    std::erase(history_, std::string(command_));
    history_.push_back(command_);
    historyAt_ = -1;
    command_[0] = 0;
  }
  std::vector<const LogLine*> lines;
  for (const auto& l : app_.logs.lines)
    if (l.source == "console") lines.push_back(&l);
  logLines(lines, true, app_);
}

void Ui::scenariosTab() {
  if (ImGui::Button("Edit scenarios")) app_.editScenarios();
  tip("Opens your copy of the file in Notepad. The format is explained at its top.");
  ImGui::SameLine();
  if (ImGui::Button("Reload")) app_.reloadScenarios();
  ImGui::SameLine();
  ImGui::AlignTextToFramePadding();
  dim(app_.anyRunning() ? "Load a save in each window first." : "Launch the games and load a save in each window first.");
  ImGui::BeginChild("list");
  const float gap = px(10);
  const int columns = std::max(1, static_cast<int>(ImGui::GetContentRegionAvail().x / px(300)));
  const float width = std::floor((ImGui::GetContentRegionAvail().x - gap * (columns - 1)) / columns);
  int n = 0;
  for (const auto& s : app_.scenarios) {
    if (n % columns) ImGui::SameLine(0, gap);
    ImGui::PushID(n++);
    const ImVec2 at = ImGui::GetCursorScreenPos(), size{width, px(66)};
    ImGui::BeginDisabled(!app_.anyRunning() || app_.scenarioRunning());
    if (ImGui::InvisibleButton("run", size)) app_.runScenario(s);
    const bool hover = ImGui::IsItemHovered();
    ImDrawList* d = ImGui::GetWindowDrawList();
    d->AddRectFilled(at, {at.x + size.x, at.y + size.y}, hover ? IM_COL32(44, 53, 58, 255) : kCard, px(8));
    d->PushClipRect(at, {at.x + size.x - px(8), at.y + size.y}, true);
    d->AddText(gBold, gBold->FontSize, {at.x + px(14), at.y + px(9)}, ImGui::GetColorU32(ImGuiCol_Text), s.name.c_str());
    d->AddText({at.x + px(14), at.y + px(34)}, ImGui::GetColorU32(ImGuiCol_TextDisabled), s.about.c_str());
    d->PopClipRect();
    ImGui::EndDisabled();
    ImGui::PopID();
  }
  ImGui::EndChild();
}

void Ui::captureTab() {
  Settings& s = app_.settings;
  auto choice = [&](const char* label, const char* id, int& value, std::initializer_list<std::pair<const char*, int>> options) {
    ImGui::AlignTextToFramePadding();
    dim(label);
    ImGui::SameLine(px(110));
    const char* current = "Custom";
    for (const auto& [name, v] : options)
      if (v == value) current = name;
    ImGui::SetNextItemWidth(px(300));
    if (ImGui::BeginCombo(id, current)) {
      for (const auto& [name, v] : options)
        if (ImGui::Selectable(name, v == value)) value = v;
      ImGui::EndCombo();
    }
  };
  ImGui::BeginGroup();
  choice("Size", "##height", s.captureHeight, {{"As the game renders it", 0}, {"720p", 720}, {"1080p", 1080}, {"1440p", 1440}, {"4K", 2160}});
  choice("Frame rate", "##fps", s.fps, {{"24 fps (film)", 24}, {"30 fps", 30}, {"60 fps", 60}});
  choice("Quality", "##mbps", s.megabits, {{"Small file, 12 Mbit/s", 12}, {"Good, 40 Mbit/s", 40}, {"4K and editing, 90 Mbit/s", 90}});
  ImGui::Checkbox("Record the game's sound", &s.audio);
  ImGui::EndGroup();
  ImGui::SameLine(0, px(40));
  ImGui::BeginGroup();
  const bool live = std::any_of(app_.instances.begin(), app_.instances.end(), [](auto& i) { return i->live(); });
  const bool recording = std::any_of(app_.instances.begin(), app_.instances.end(), [&](auto& i) { return app_.recording(i.get()); });
  ImGui::BeginDisabled(!live);
  if (ImGui::Button(ICON_CAMERA "  Screenshot of every window")) app_.shot(nullptr);
  if (ImGui::Button(recording ? ICON_STOP "  Stop recording" : ICON_RECORD "  Record every window"))
    for (auto& i : app_.instances)
      if (i->live() && app_.recording(i.get()) == recording) app_.toggleRecord(i.get());
  ImGui::EndDisabled();
  if (ImGui::Button(ICON_FOLDER "  Captures folder")) openInExplorer(app_.capturesDir());
  dim("Real detail comes from the render size in each player's card:");
  dim("for a true 4K clip, launch that player in 4K.");
  ImGui::EndGroup();
}

// ── Over everything ─────────────────────────────────────────────────────────────────────────────

void Ui::toasts() {
  float y = ImGui::GetMainViewport()->Size.y - px(18);
  int n = 0;
  for (auto it = app_.toasts.rbegin(); it != app_.toasts.rend() && n < 4; ++it, ++n) {
    ImGui::SetNextWindowPos({ImGui::GetMainViewport()->Size.x - px(18), y}, ImGuiCond_Always, {1, 1});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, px(8));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(40, 48, 53, 255));
    ImGui::PushStyleColor(ImGuiCol_Text, it->error ? kRed : kText);
    ImGui::Begin(("toast" + std::to_string(n)).c_str(), nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings);
    ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
    ImGui::TextUnformatted(it->text.c_str());
    y -= ImGui::GetWindowHeight() + px(8);
    ImGui::End();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar();
  }
}

void Ui::closeDialog() {
  if (wantsClose && !ImGui::IsPopupOpen("Games are still open")) ImGui::OpenPopup("Games are still open");
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, {0.5f, 0.5f});
  if (!ImGui::BeginPopupModal("Games are still open", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) return;
  ImGui::PushFont(gBold);
  ImGui::TextUnformatted("Games are still open");
  ImGui::PopFont();
  dim("They can close with the DevKit, or stay as normal windows.");
  ImGui::Dummy({0, px(4)});
  if (mainButton("Close the games", kRed)) app_.stopAll();
  ImGui::SameLine();
  if (ImGui::Button("Leave them open")) PostQuitMessage(0);
  ImGui::SameLine();
  if (ImGui::Button("Cancel")) {
    wantsClose = false;
    ImGui::CloseCurrentPopup();
  }
  if (wantsClose && !app_.anyRunning()) PostQuitMessage(0);
  ImGui::EndPopup();
}

}  // namespace dk
