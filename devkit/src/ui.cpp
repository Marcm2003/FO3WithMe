#include "ui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "fo3coop/version.h"
#include "imgui_internal.h"

namespace dk {
namespace {

ImFont *gBody = nullptr, *gBold = nullptr, *gSmall = nullptr, *gCaps = nullptr, *gTitle = nullptr, *gMono = nullptr, *gIcon = nullptr;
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
#define ICON_MONITOR "\xEE\x9F\xB4"   // E7F4
#define ICON_PERSON "\xEE\x9D\xBB"    // E77B
#define ICON_LIST "\xEE\xA3\xBD"      // E8FD
#define ICON_CONSOLE "\xEE\x9D\x96"   // E756
#define ICON_SETTINGS "\xEE\x9C\x93"  // E713
#define ICON_EDIT "\xEE\x9C\x8F"      // E70F
#define ICON_REFRESH "\xEE\x9C\xAC"   // E72C
#define ICON_COPY "\xEE\xA3\x88"      // E8C8
#define ICON_SAVE "\xEE\x9D\x8E"      // E74E
#define ICON_DOWN "\xEE\x9D\x8B"      // E74B
#define ICON_CHEVRON "\xEE\x9C\x8D"   // E70D

constexpr ImU32 kBack = IM_COL32(9, 9, 11, 255), kPanel = IM_COL32(15, 15, 17, 255), kPanel2 = IM_COL32(22, 22, 24, 255), kPanel3 = IM_COL32(29, 29, 32, 255),
                kLine = IM_COL32(34, 34, 37, 255), kLineStrong = IM_COL32(51, 51, 55, 255), kStrong = IM_COL32(250, 250, 250, 255), kText = IM_COL32(228, 228, 231, 255),
                kDim = IM_COL32(161, 161, 170, 255), kFaint = IM_COL32(113, 113, 122, 255), kAccent = IM_COL32(237, 237, 242, 255), kOnAccent = IM_COL32(11, 11, 13, 255),
                kRed = IM_COL32(242, 109, 109, 255), kAmber = IM_COL32(240, 162, 75, 255), kGreen = IM_COL32(78, 211, 138, 255), kNone = IM_COL32(0, 0, 0, 0);

constexpr float kTitle = 46, kStatus = 26, kControl = 30;  // heights

ImU32 colorOf(const InstanceConfig& c) { return ImGui::ColorConvertFloat4ToU32(ImVec4(c.color[0], c.color[1], c.color[2], 1)); }
float px(float v) { return std::floor(v * gScale); }
ImU32 faded(ImU32 c) { return ImGui::GetColorU32(c); }  // follows BeginDisabled

ImVec2 measure(ImFont* f, const char* text) { return f->CalcTextSizeA(f->FontSize, FLT_MAX, 0, text); }

void drawText(ImFont* f, ImVec2 at, ImU32 color, const char* text) { ImGui::GetWindowDrawList()->AddText(f, f->FontSize, {std::floor(at.x), std::floor(at.y)}, faded(color), text); }

// Text centred on the line y, starting at x.
void textAt(ImFont* f, float x, float y, ImU32 color, const char* text) { drawText(f, {x, y - f->FontSize / 2}, color, text); }

void label(ImFont* f, ImU32 color, const char* text) {
  ImGui::PushFont(f);
  ImGui::PushStyleColor(ImGuiCol_Text, color);
  ImGui::TextUnformatted(text);
  ImGui::PopStyleColor();
  ImGui::PopFont();
}

void note(const char* text) {
  ImGui::PushTextWrapPos(0);
  label(gSmall, kFaint, text);
  ImGui::PopTextWrapPos();
}

void tip(const char* text) {
  if (text && *text && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", text);
}

enum class Look { Ghost, Normal, Primary, Danger, On };

// Every button: an icon, a label or both. Width 0 fits it, -1 fills the line.
bool press(const char* id, const char* icon, const char* text, Look look, const char* hint = nullptr, float width = 0, ImU32 iconColor = 0) {
  const float h = px(kControl), pad = px(12), iconW = icon ? gIcon->FontSize : 0, gap = icon && text ? px(7) : 0;
  ImFont* font = look == Look::Primary ? gBold : gBody;
  const float textW = text ? measure(font, text).x : 0, content = iconW + gap + textW;
  const float w = width < 0 ? ImGui::GetContentRegionAvail().x : width > 0 ? width : text ? content + pad * 2 : h;
  const ImVec2 at = ImGui::GetCursorScreenPos(), to{at.x + w, at.y + h};
  const bool hit = ImGui::InvisibleButton(id, {w, h});
  const bool hover = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
  ImDrawList* d = ImGui::GetWindowDrawList();
  ImU32 back = kNone, line = kNone, ink = kText;
  switch (look) {
    case Look::Ghost: back = hover ? kPanel3 : kNone; ink = hover ? kStrong : kDim; break;
    case Look::Normal: back = hover ? kPanel3 : kPanel2; line = kLineStrong; break;
    case Look::Primary: back = hover ? IM_COL32(255, 255, 255, 255) : kAccent; ink = kOnAccent; break;
    case Look::Danger: back = hover ? IM_COL32(64, 30, 32, 255) : IM_COL32(40, 22, 24, 255); line = IM_COL32(96, 44, 46, 255); ink = kRed; break;
    case Look::On: back = kPanel3; line = kLineStrong; ink = kStrong; break;
  }
  if (held && look != Look::Primary) back = kLineStrong;
  const float round = px(6);
  if (back) d->AddRectFilled(at, to, faded(back), round);
  if (line) d->AddRect(at, to, faded(line), round);
  float x = std::floor(at.x + (w - content) / 2);
  const float mid = at.y + h / 2;
  if (icon) textAt(gIcon, x, mid, iconColor ? iconColor : ink, icon), x += iconW + gap;
  if (text) textAt(font, x, mid, ink, text);
  tip(hint);
  return hit;
}

// Two or more choices in one control.
void segmented(const char* id, std::initializer_list<const char*> names, int current, const std::function<void(int)>& pick) {
  ImGui::PushID(id);
  const float w = ImGui::GetContentRegionAvail().x, h = px(kControl), each = std::floor(w / static_cast<float>(names.size()));
  const ImVec2 at = ImGui::GetCursorScreenPos();
  ImDrawList* d = ImGui::GetWindowDrawList();
  d->AddRectFilled(at, {at.x + w, at.y + h}, faded(kPanel2), px(6));
  d->AddRect(at, {at.x + w, at.y + h}, faded(kLineStrong), px(6));
  int n = 0;
  for (const char* name : names) {
    const ImVec2 a{at.x + each * static_cast<float>(n), at.y};
    ImGui::SetCursorScreenPos(a);
    ImGui::PushID(n);
    if (ImGui::InvisibleButton("choice", {each, h}) && n != current) pick(n);
    const bool on = n == current;
    if (on) d->AddRectFilled({a.x + px(3), a.y + px(3)}, {a.x + each - px(3), a.y + h - px(3)}, faded(kAccent), px(4));
    textAt(gBody, a.x + (each - measure(gBody, name).x) / 2, a.y + h / 2, on ? kOnAccent : ImGui::IsItemHovered() ? kStrong : kDim, name);
    ImGui::PopID();
    ++n;
  }
  ImGui::PopID();
}

// A tab: a filled block when selected.
bool tab(const char* icon, const char* text, bool on) {
  const float h = px(28), pad = px(11), iconW = gIcon->FontSize, gap = px(8);
  const float w = pad * 2 + iconW + gap + measure(gCaps, text).x;
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const bool hit = ImGui::InvisibleButton(text, {w, h});
  ImDrawList* d = ImGui::GetWindowDrawList();
  if (on) {
    d->AddRectFilled(at, {at.x + w, at.y + h}, kPanel3, px(6));
    d->AddRect(at, {at.x + w, at.y + h}, kLineStrong, px(6));
  }
  const ImU32 ink = on ? kStrong : ImGui::IsItemHovered() ? kText : kFaint;
  textAt(gIcon, at.x + pad, at.y + h / 2, ink, icon);
  textAt(gCaps, at.x + pad + iconW + gap, at.y + h / 2, ink, text);
  return hit;
}

void section(const char* text) {
  ImGui::Dummy({0, px(6)});
  const ImVec2 at = ImGui::GetCursorScreenPos();
  ImGui::GetWindowDrawList()->AddLine(at, {at.x + ImGui::GetContentRegionAvail().x, at.y}, kLine);
  ImGui::Dummy({0, px(6)});
  label(gCaps, kDim, text);
}

// A small label; the control that follows takes the line.
void field(const char* text) {
  label(gSmall, kFaint, text);
  ImGui::SetCursorPosY(ImGui::GetCursorPosY() - px(4));
  ImGui::SetNextItemWidth(-1);
}

bool combo(const char* id, const char* text) {
  // Drawn after the frame, and the open list is another window: take the place first.
  ImDrawList* d = ImGui::GetWindowDrawList();
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const float right = at.x + ImGui::CalcItemWidth(), mid = at.y + ImGui::GetFrameHeight() / 2, size = gIcon->FontSize * 0.7f;
  const bool open = ImGui::BeginCombo(id, text, ImGuiComboFlags_NoArrowButton);
  d->AddText(gIcon, size, {std::floor(right - px(20)), std::floor(mid - size / 2)}, faded(kDim), ICON_CHEVRON);
  return open;
}

bool checkbox(const char* text, bool* on) {
  const float h = px(kControl), box = px(16), w = box + px(8) + measure(gBody, text).x;
  const ImVec2 at = ImGui::GetCursorScreenPos(), a{at.x, at.y + std::floor((h - box) / 2)};
  const bool hit = ImGui::InvisibleButton(text, {w, h});
  if (hit) *on = !*on;
  ImDrawList* d = ImGui::GetWindowDrawList();
  d->AddRectFilled(a, {a.x + box, a.y + box}, *on ? kAccent : ImGui::IsItemHovered() ? kPanel3 : kPanel2, px(4));
  if (*on) ImGui::RenderCheckMark(d, {a.x + px(3), a.y + px(3)}, kOnAccent, box - px(6));
  else d->AddRect(a, {a.x + box, a.y + box}, kLineStrong, px(4));
  textAt(gBody, a.x + box + px(8), at.y + h / 2, kText, text);
  return hit;
}

void value(const char* name, const std::string& text, ImU32 color = kText) {
  const float y = ImGui::GetCursorPosY();
  label(gSmall, kFaint, name);
  ImGui::SetCursorPos({px(104), y});
  label(gMono, color, text.empty() ? "-" : text.c_str());
}

ImU32 stateColor(const Instance& i) {
  const std::string s = i.stateText();
  if (s == "Stopped") return kFaint;
  if (s == "Running" || s == "Following" || s == "Waiting" || s == "Staying" || s == "Fighting") return kGreen;
  return s == "Down" ? kRed : kAmber;
}

const char* inputName(InputKind k) {
  static constexpr const char* names[] = {"Keyboard and mouse", "Its own keyboard / mouse", "Gamepad 1", "Gamepad 2", "Gamepad 3", "Gamepad 4", "Nothing"};
  return names[static_cast<int>(k)];
}
bool isPad(InputKind k) { return k >= InputKind::Pad1 && k <= InputKind::Pad4; }

struct Size {
  const char* name;
  int w, h;
};
constexpr Size kSizes[] = {{"1280 x 720   720p", 1280, 720}, {"1600 x 900   900p", 1600, 900}, {"1920 x 1080   1080p", 1920, 1080}, {"2560 x 1440   1440p", 2560, 1440},
                           {"3840 x 2160   4K", 3840, 2160}, {"2560 x 1080   Ultrawide", 2560, 1080}, {"1080 x 1920   Vertical", 1080, 1920}};

}  // namespace

void Ui::loadStyle(float scale) {
  gScale = scale;
  ImGuiStyle& s = ImGui::GetStyle();
  s = ImGuiStyle();
  s.WindowPadding = {12, 12};
  s.FramePadding = {10, 5.5f};
  s.ItemSpacing = {8, 8};
  s.ItemInnerSpacing = {7, 6};
  s.FrameRounding = s.GrabRounding = 6;
  s.ChildRounding = 0;
  s.PopupRounding = 8;
  s.ScrollbarRounding = 6;
  s.ScrollbarSize = 10;
  s.FrameBorderSize = s.PopupBorderSize = 1;
  s.WindowBorderSize = s.ChildBorderSize = 0;
  s.HoverDelayNormal = 0.4f;
  auto set = [&](ImGuiCol c, ImU32 v) { s.Colors[c] = ImGui::ColorConvertU32ToFloat4(v); };
  set(ImGuiCol_Text, kText);
  set(ImGuiCol_TextDisabled, kFaint);
  set(ImGuiCol_WindowBg, kBack);
  set(ImGuiCol_ChildBg, kNone);
  set(ImGuiCol_PopupBg, kPanel2);
  set(ImGuiCol_Border, kLineStrong);
  set(ImGuiCol_FrameBg, kPanel2);
  set(ImGuiCol_FrameBgHovered, kPanel3);
  set(ImGuiCol_FrameBgActive, kPanel3);
  set(ImGuiCol_Button, kPanel2);
  set(ImGuiCol_ButtonHovered, kPanel3);
  set(ImGuiCol_ButtonActive, kLineStrong);
  set(ImGuiCol_Header, kPanel3);
  set(ImGuiCol_HeaderHovered, kLineStrong);
  set(ImGuiCol_HeaderActive, kLineStrong);
  set(ImGuiCol_Separator, kLineStrong);
  set(ImGuiCol_CheckMark, kAccent);
  set(ImGuiCol_ScrollbarBg, kNone);
  set(ImGuiCol_ScrollbarGrab, kLineStrong);
  set(ImGuiCol_ScrollbarGrabHovered, kFaint);
  set(ImGuiCol_ScrollbarGrabActive, kDim);
  set(ImGuiCol_TextSelectedBg, IM_COL32(79, 157, 247, 110));
  set(ImGuiCol_NavCursor, kFaint);
  set(ImGuiCol_ModalWindowDimBg, IM_COL32(0, 0, 0, 170));
  s.ScaleAllSizes(scale);

  ImFontAtlas* atlas = ImGui::GetIO().Fonts;
  atlas->Clear();
  static constexpr ImWchar text[] = {0x20, 0x17F, 0x2010, 0x2026, 0x20AC, 0x20AC, 0};
  static constexpr ImWchar icons[] = {0xE700, 0xE92F, 0};
  auto font = [&](int resource, float size) -> ImFont* {
    HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(resource), RT_RCDATA);
    if (!r) return atlas->AddFontDefault();
    ImFontConfig c;
    c.FontDataOwnedByAtlas = false;
    c.PixelSnapH = resource == 204;
    c.OversampleH = 3;
    return atlas->AddFontFromMemoryTTF(LockResource(LoadResource(nullptr, r)), static_cast<int>(SizeofResource(nullptr, r)), std::floor(size * scale), &c, text);
  };
  gBody = font(201, 19);  // these sizes are line heights: the letters are 14 px
  gBold = font(202, 19);
  gSmall = font(201, 17);
  gCaps = font(202, 16);
  gTitle = font(203, 17);
  gMono = font(204, 17);
  const char* iconFile = GetFileAttributesA("C:\\Windows\\Fonts\\SegoeIcons.ttf") != INVALID_FILE_ATTRIBUTES ? "C:\\Windows\\Fonts\\SegoeIcons.ttf" : "C:\\Windows\\Fonts\\segmdl2.ttf";
  gIcon = GetFileAttributesA(iconFile) != INVALID_FILE_ATTRIBUTES ? atlas->AddFontFromFileTTF(iconFile, std::floor(15 * scale), nullptr, icons) : gBody;
}

// ── Layout ──────────────────────────────────────────────────────────────────────────────────────

void Ui::draw() {
  const ImGuiViewport* screen = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(screen->Pos);
  ImGui::SetNextWindowSize(screen->Size);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
  ImGui::Begin("main", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::PopStyleVar(2);

  Settings& s = app_.settings;
  const ImVec2 all = screen->Size;
  const float top = px(kTitle), status = px(kStatus), bar = px(44);
  s.left = std::clamp(s.left, 210.f, 420.f);
  s.right = std::clamp(s.right, 270.f, 460.f);
  s.dock = std::clamp(s.dock, 130.f, std::max(130.f, (all.y - top - status - bar) / gScale - 200.f));
  const float left = px(s.left), right = px(s.right), dockH = px(s.dock);
  const float middle = all.x - left - right, height = all.y - top - status, stageH = height - dockH;

  auto region = [&](const char* id, ImVec2 at, ImVec2 size, ImVec2 padding, ImU32 color, auto body, ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse) {
    ImGui::SetCursorPos(at);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, padding);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, color);
    ImGui::BeginChild(id, size, ImGuiChildFlags_AlwaysUseWindowPadding, flags);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    body();
    ImGui::EndChild();
  };
  region("title", {0, 0}, {all.x, top - 1}, {px(12), px(8)}, kPanel, [&] { titleBar(); });
  region("left", {0, top}, {left, height}, {px(8), px(8)}, kPanel, [&] { leftPanel(); });
  region("stagebar", {left, top}, {middle, bar}, {px(10), px(7)}, kBack, [&] { stageBar(); });
  const ImVec2 stageSize{middle, stageH - bar};
  region("stage", {left, top + bar}, stageSize, {px(10), 0}, kBack, [&] { stage({stageSize.x - px(20), stageSize.y - px(10)}); });
  region("dock", {left, top + stageH}, {middle, dockH}, {px(8), px(8)}, kPanel, [&] { dock(); });
  region("right", {left + middle, top}, {right, height}, {px(12), px(8)}, kPanel, [&] { inspector(); });
  region("status", {0, all.y - status + 1}, {all.x, status - 1}, {px(12), px(4)}, kPanel, [&] { statusBar(); });

  // Dividers, dragged to resize. In front of the regions, which are child windows.
  auto divider = [&](const char* id, ImVec2 a, ImVec2 b, ImGuiMouseCursor cursor) {
    const bool vertical = a.x == b.x;
    const float grab = px(4);
    ImGui::SetCursorPos(vertical ? ImVec2(a.x - grab, a.y) : ImVec2(a.x, a.y - grab));
    ImGui::BeginChild(id, vertical ? ImVec2(grab * 2, b.y - a.y) : ImVec2(b.x - a.x, grab * 2), 0, ImGuiWindowFlags_NoScrollbar);
    ImGui::InvisibleButton("grab", ImGui::GetContentRegionAvail());
    const bool lit = ImGui::IsItemHovered() || ImGui::IsItemActive();
    if (lit) ImGui::SetMouseCursor(cursor);
    ImGui::GetWindowDrawList()->AddLine(a, b, lit ? kFaint : kLine);
    const bool active = ImGui::IsItemActive();
    ImGui::EndChild();
    return active;
  };
  const ImVec2 moved = ImGui::GetIO().MouseDelta;
  if (divider("d-left", {left, top}, {left, top + height}, ImGuiMouseCursor_ResizeEW)) s.left += moved.x / gScale;
  if (divider("d-right", {left + middle, top}, {left + middle, top + height}, ImGuiMouseCursor_ResizeEW)) s.right -= moved.x / gScale;
  if (divider("d-dock", {left + px(4), top + stageH}, {left + middle - px(4), top + stageH}, ImGuiMouseCursor_ResizeNS)) s.dock -= moved.y / gScale;
  ImDrawList* d = ImGui::GetWindowDrawList();
  d->AddRectFilled({0, top - 1}, {all.x, top}, kLine);
  d->AddRectFilled({0, all.y - status}, {all.x, all.y - status + 1}, kLine);
  ImGui::End();

  closeDialog();
  toasts();

  std::erase_if(views_, [&](const auto& v) { return std::none_of(app_.instances.begin(), app_.instances.end(), [&](auto& i) { return i.get() == v.first; }); });
  if (toPlay_) {
    Instance* i = toPlay_;
    toPlay_ = nullptr;
    const InputKind k = i->config.input;
    if (!i->live()) app_.toast(i->config.name + " is not ready yet", true);
    else if (k == InputKind::KeyboardMouse || k == InputKind::Devices) app_.input.play(app_.instances, k == InputKind::KeyboardMouse ? i : nullptr);
    else app_.toast(i->config.name + " is played with: " + inputName(k));
  }
  if (toRemove_) {
    if (large_ == toRemove_) large_ = nullptr;
    app_.remove(toRemove_);
    toRemove_ = nullptr;
  }
}

// ── Title bar ───────────────────────────────────────────────────────────────────────────────────

bool Ui::dragsWindow(ImVec2 p) const {
  if (p.y >= px(kTitle)) return false;
  return std::none_of(titleItems_.begin(), titleItems_.end(), [&](const auto& r) { return p.x >= r.first.x && p.x < r.second.x && p.y >= r.first.y && p.y < r.second.y; });
}

void Ui::menu(const char* name, const std::function<void()>& items) {
  const float h = px(kControl), w = measure(gBody, name).x + px(18);
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const bool open = ImGui::IsPopupOpen(name);
  bool show = ImGui::InvisibleButton(name, {w, h});
  const bool hover = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByPopup);
  show |= hover && !open && !openMenu_.empty() && ImGui::IsPopupOpen(openMenu_.c_str());  // slide from one to the next
  titleItems_.push_back({at, {at.x + w, at.y + h}});
  if (open || hover) ImGui::GetWindowDrawList()->AddRectFilled(at, {at.x + w, at.y + h}, kPanel3, px(6));
  textAt(gBody, at.x + px(9), at.y + h / 2, open || hover ? kStrong : kDim, name);
  if (show) {
    openMenu_ = name;
    ImGui::OpenPopup(name);
  }
  ImGui::SetNextWindowPos({at.x, at.y + h + px(4)});
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(px(6), px(6)));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(px(18), px(8)));
  if (ImGui::BeginPopup(name, ImGuiWindowFlags_NoMove)) {
    ImGui::PopStyleVar(2);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(px(18), px(8)));
    items();
    ImGui::PopStyleVar();
    ImGui::EndPopup();
  } else {
    ImGui::PopStyleVar(2);
  }
  ImGui::SameLine(0, 0);
}

void Ui::recordAll() {
  const bool recording = std::any_of(app_.instances.begin(), app_.instances.end(), [&](auto& i) { return app_.recording(i.get()); });
  for (auto& i : app_.instances)
    if (i->live() && app_.recording(i.get()) == recording) app_.toggleRecord(i.get());
}

void Ui::titleBar() {
  titleItems_.clear();
  ImDrawList* d = ImGui::GetWindowDrawList();
  const ImVec2 origin = ImGui::GetWindowPos();
  const float width = ImGui::GetWindowWidth(), mid = origin.y + px(kTitle) / 2;
  float x = origin.x + px(14);
  if (logo) d->AddImage(logo, {x, mid - px(11)}, {x + px(22), mid + px(11)}), x += px(32);
  textAt(gTitle, x, mid, kDim, "FO3WITHME");
  x += measure(gTitle, "FO3WITHME").x + px(7);
  textAt(gTitle, x, mid, kStrong, "DEVKIT");
  x += measure(gTitle, "DEVKIT").x + px(16);

  const bool running = app_.anyRunning(), launching = app_.launching();
  const bool stopped = std::any_of(app_.instances.begin(), app_.instances.end(), [](auto& i) { return !i->running(); });
  const bool live = std::any_of(app_.instances.begin(), app_.instances.end(), [](auto& i) { return i->live(); });
  const bool recording = std::any_of(app_.instances.begin(), app_.instances.end(), [&](auto& i) { return app_.recording(i.get()); });
  const bool room = app_.instances.size() < 8;
  ImGui::SetCursorScreenPos({x, origin.y + px(8)});
  menu("Session", [&] {
    if (ImGui::MenuItem("Launch everything", nullptr, false, stopped && !launching)) app_.launch();
    if (ImGui::MenuItem("Stop everything", nullptr, false, running || launching)) app_.stopAll();
    ImGui::Separator();
    if (ImGui::MenuItem("Save the logs now")) app_.saveLogs();
    if (ImGui::MenuItem("Open the saved logs")) openInExplorer(app_.sessionsDir());
    ImGui::Separator();
    if (ImGui::MenuItem("Exit")) PostMessageW(app_.hwnd, WM_CLOSE, 0, 0);
  });
  menu("Add", [&] {
    if (ImGui::MenuItem("Game window", nullptr, false, room)) app_.selected = app_.add();
    if (ImGui::MenuItem("Companion", nullptr, false, room)) app_.selected = app_.add(true);
  });
  menu("View", [&] {
    if (ImGui::MenuItem("All windows", nullptr, app_.settings.grid)) app_.settings.grid = true;
    if (ImGui::MenuItem("One window", nullptr, !app_.settings.grid)) app_.settings.grid = false;
    ImGui::Separator();
    if (ImGui::MenuItem("Logs", nullptr, dock_ == 0)) dock_ = 0;
    if (ImGui::MenuItem("Console", nullptr, dock_ == 1)) dock_ = 1;
  });
  menu("Capture", [&] {
    if (ImGui::MenuItem("Screenshot of every window", nullptr, false, live)) app_.shot(nullptr);
    if (ImGui::MenuItem(recording ? "Stop recording" : "Record every window", nullptr, false, live)) recordAll();
    ImGui::Separator();
    if (ImGui::MenuItem("Picture of the DevKit", "F12")) app_.pictureOfSelf = true;
    if (ImGui::MenuItem("Capture settings")) page_ = 2;
    if (ImGui::MenuItem("Open the captures folder")) openInExplorer(app_.capturesDir());
  });
  const float menusEnd = ImGui::GetCursorScreenPos().x;

  auto item = [&] { titleItems_.push_back({ImGui::GetItemRectMin(), ImGui::GetItemRectMax()}); };
  // Launch and stop, in the middle.
  const float launchW = px(118), stopW = px(84);
  ImGui::SetCursorScreenPos({std::max(menusEnd + px(20), std::floor(origin.x + (width - launchW - stopW - px(8)) / 2)), origin.y + px(8)});
  ImGui::BeginDisabled(launching || !stopped);
  if (press("launch", ICON_PLAY, launching ? "Launching" : "Launch", Look::Primary, "Starts every player that is stopped: the host, the guests, then the companions", launchW)) app_.launch();
  ImGui::EndDisabled();
  item();
  ImGui::SameLine();
  ImGui::BeginDisabled(!running && !launching);
  if (press("stop", ICON_STOP, "Stop", Look::Normal, "Closes every game and companion", stopW)) app_.stopAll();
  ImGui::EndDisabled();
  item();

  // The window's own buttons. Every size is an odd number of whole pixels, so each shape has a middle
  // pixel and sits exactly in the center; the gap to the edge is the same above, below and beside.
  auto odd = [](float v) { return static_cast<float>(static_cast<int>(v) | 1); };
  const float w = odd(px(31)), h = odd(px(27)), space = std::floor(px(2)), each = w + space;
  const float top = std::floor(origin.y) + std::floor((px(kTitle) - 1 - h) / 2), edge = top - std::floor(origin.y);
  const float right = std::floor(origin.x + width) - edge;
  const float line = std::max(1.f, std::floor(px(1))), r = std::floor(px(5));
  const bool zoomed = IsZoomed(app_.hwnd) != 0;
  for (int n = 0; n < 3; ++n) {
    const ImVec2 at{right - w - each * static_cast<float>(2 - n), top};
    ImGui::SetCursorScreenPos(at);
    ImGui::PushID(n);
    const bool hit = ImGui::InvisibleButton("window", {w, h});
    ImGui::PopID();
    item();
    const bool hover = ImGui::IsItemHovered();
    if (hover) d->AddRectFilled(at, {at.x + w, at.y + h}, n == 2 ? IM_COL32(200, 50, 50, 255) : kPanel3, px(6));
    const ImU32 ink = hover ? kStrong : kDim;
    const float cx = at.x + (w - 1) / 2, cy = at.y + (h - 1) / 2;  // the middle pixel
    auto box = [&](float x0, float y0, float x1, float y1) { d->AddRectFilled({x0, y0}, {x1 + 1, y1 + 1}, ink); };
    auto frame = [&](float x0, float y0, float x1, float y1) {
      box(x0, y0, x1, y0 + line - 1);
      box(x0, y1 - line + 1, x1, y1);
      box(x0, y0 + line, x0 + line - 1, y1 - line);
      box(x1 - line + 1, y0 + line, x1, y1 - line);
    };
    if (n == 0) {
      box(cx - r, cy, cx + r, cy + line - 1);
    } else if (n == 1 && zoomed) {
      const float o = std::floor(px(2));
      frame(cx - r, cy - r + o, cx + r - o, cy + r);
      box(cx - r + o, cy - r, cx + r, cy - r + line - 1);
      box(cx + r - line + 1, cy - r + line, cx + r, cy + r - o);
    } else if (n == 1) {
      frame(cx - r, cy - r, cx + r, cy + r);
    } else {
      // Pixel by pixel, from the distance to the nearest diagonal: AddLine's ends came out uneven.
      for (float dy = -r; dy <= r; ++dy)
        for (float dx = -r; dx <= r; ++dx) {
          const float away = std::fabs(std::fabs(dx) - std::fabs(dy)) * 0.7071f;
          const float cover = std::clamp(line * 0.6f + 0.5f - away, 0.f, 1.f);
          const ImU32 alpha = static_cast<ImU32>(cover * 255.f + 0.5f) << IM_COL32_A_SHIFT;
          if (alpha) d->AddRectFilled({cx + dx, cy + dy}, {cx + dx + 1, cy + dy + 1}, (ink & ~IM_COL32_A_MASK) | alpha);
        }
    }
    if (hit && n == 0) ShowWindow(app_.hwnd, SW_MINIMIZE);
    if (hit && n == 1) ShowWindow(app_.hwnd, zoomed ? SW_RESTORE : SW_MAXIMIZE);
    if (hit && n == 2) PostMessageW(app_.hwnd, WM_CLOSE, 0, 0);
  }

  // What is going on, as chips.
  float end = right - each * 3 - px(10);
  auto chip = [&](const std::string& text, ImU32 dot) {
    const float w = measure(gMono, text.c_str()).x + px(32);
    const ImVec2 a{end - w, mid - px(12)}, b{end, mid + px(12)};
    d->AddRectFilled(a, b, kPanel2, px(12));
    d->AddRect(a, b, kLineStrong, px(12));
    d->AddCircleFilled({a.x + px(13), mid}, px(3.5f), dot);
    textAt(gMono, a.x + px(22), mid, kText, text.c_str());
    end -= w + px(8);
  };
  const auto up = std::count_if(app_.instances.begin(), app_.instances.end(), [](auto& i) { return i->running(); });
  chip(std::to_string(up) + "/" + std::to_string(app_.instances.size()) + " running", up ? kGreen : kFaint);
  if (app_.mock) chip("mock", kAmber);
  if (recording) chip("rec", kRed);
}

// ── Left: players and scenarios ─────────────────────────────────────────────────────────────────

void Ui::leftPanel() {
  auto header = [&](const char* text, float buttons) {
    const ImVec2 at = ImGui::GetCursorScreenPos();
    textAt(gCaps, at.x + px(6), at.y + px(kControl) / 2, kDim, text);
    ImGui::SetCursorPosX(ImGui::GetWindowWidth() - px(8) - buttons);
  };
  const float b = px(kControl), full = ImGui::GetWindowHeight();
  header("PLAYERS", b);
  if (press("add", ICON_ADD, nullptr, Look::Ghost, "Add a game window or a companion")) ImGui::OpenPopup("add-player");
  if (ImGui::BeginPopup("add-player")) {
    const bool room = app_.instances.size() < 8;
    if (ImGui::MenuItem("Game window", nullptr, false, room)) app_.selected = app_.add();
    tip("Another Fallout 3 that you can play, test and record");
    if (ImGui::MenuItem("Companion", nullptr, false, room)) app_.selected = app_.add(true);
    tip("Joins without a game: follows the host and shoots at enemies");
    if (!room) note("A session takes 8 players");
    ImGui::EndPopup();
  }
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(px(8), px(2)));
  ImGui::BeginChild("players", {0, std::min(px(33) * static_cast<float>(app_.instances.size()) + px(4), full * 0.5f)});
  for (const bool bots : {false, true})
    for (auto& i : app_.instances)
      if (i->config.bot == bots) playerRow(*i);
  ImGui::EndChild();
  ImGui::PopStyleVar();

  ImGui::Dummy({0, px(2)});
  const ImVec2 at = ImGui::GetCursorScreenPos();
  ImGui::GetWindowDrawList()->AddLine({at.x - px(8), at.y}, {at.x + ImGui::GetWindowWidth(), at.y}, kLine);
  ImGui::Dummy({0, 0});
  header("SCENARIOS", b * 2 + px(2));
  if (press("edit", ICON_EDIT, nullptr, Look::Ghost, "Edit your copy of the scenarios in Notepad")) app_.editScenarios();
  ImGui::SameLine(0, px(2));
  if (press("reload", ICON_REFRESH, nullptr, Look::Ghost, "Read the file again")) app_.reloadScenarios();
  scenarioList();
}

void Ui::playerRow(Instance& i) {
  ImGui::PushID(&i);
  const float h = px(31), w = ImGui::GetContentRegionAvail().x;
  const ImVec2 at = ImGui::GetCursorScreenPos(), to{at.x + w, at.y + h};
  ImGui::SetNextItemAllowOverlap();
  if (ImGui::InvisibleButton("row", {w, h})) {
    app_.selected = &i;
    page_ = 0;
  }
  const bool hover = ImGui::IsMouseHoveringRect(at, to) && ImGui::IsWindowHovered();
  const bool on = app_.selected == &i;
  const ImVec2 after = ImGui::GetCursorPos();
  ImDrawList* d = ImGui::GetWindowDrawList();
  if (on || hover) d->AddRectFilled(at, to, on ? kPanel3 : kPanel2, px(6));
  if (on) d->AddRect(at, to, kLineStrong, px(6));
  const float mid = at.y + h / 2;
  textAt(gIcon, at.x + px(10), mid, colorOf(i.config), i.config.bot ? ICON_PERSON : ICON_MONITOR);
  textAt(gBody, at.x + px(34), mid, on ? kStrong : kText, i.config.name.c_str());
  if (i.config.host) {
    const float x = at.x + px(34) + measure(gBody, i.config.name.c_str()).x + px(8);
    const ImVec2 a{x, mid - px(9)}, z{x + measure(gSmall, "host").x + px(12), mid + px(9)};
    d->AddRect(a, z, kLineStrong, px(4));
    textAt(gSmall, x + px(6), mid, kFaint, "host");
  }
  if (hover && !app_.launching()) {
    ImGui::SetCursorScreenPos({to.x - px(31), at.y + px(0.5f)});
    if (!i.running()) {
      if (press("go", ICON_PLAY, nullptr, Look::Ghost, "Launch only this one")) app_.launch(&i);
    } else if (press("end", ICON_STOP, nullptr, Look::Ghost, i.stopAskedAt ? "Close it now" : "Close it")) {
      if (i.stopAskedAt) i.kill();
      else i.askStop();
    }
    ImGui::SetCursorPos(after);
    ImGui::Dummy({0, 0});
    ImGui::SetCursorPos(after);
  } else {
    d->AddCircleFilled({to.x - px(14), mid}, px(3.5f), stateColor(i));
    if (!i.config.bot && i.config.input != InputKind::None) textAt(gIcon, to.x - px(42), mid, kFaint, isPad(i.config.input) ? ICON_PAD : ICON_KEYBOARD);
  }
  ImGui::PopID();
}

void Ui::scenarioList() {
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(px(8), px(1)));
  ImGui::BeginChild("scenarios");
  const bool ready = std::any_of(app_.instances.begin(), app_.instances.end(), [](auto& i) { return i->live(); }) && !app_.scenarioRunning();
  int n = 0;
  for (const auto& s : app_.scenarios) {
    ImGui::PushID(n++);
    const float w = ImGui::GetContentRegionAvail().x, h = px(27);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::BeginDisabled(!ready);
    if (ImGui::InvisibleButton("run", {w, h})) app_.runScenario(s);
    const bool hover = ImGui::IsItemHovered();
    tip((s.about + (ready ? "" : "\nLaunch the games and load a save in each one first.")).c_str());
    if (hover) ImGui::GetWindowDrawList()->AddRectFilled(at, {at.x + w, at.y + h}, kPanel2, px(6));
    textAt(gIcon, at.x + px(10), at.y + h / 2, hover ? kGreen : kFaint, ICON_PLAY);
    ImGui::PushClipRect(at, {at.x + w - px(6), at.y + h}, true);
    textAt(gBody, at.x + px(34), at.y + h / 2, hover ? kStrong : kText, s.name.c_str());
    ImGui::PopClipRect();
    ImGui::EndDisabled();
    ImGui::PopID();
  }
  ImGui::EndChild();
  ImGui::PopStyleVar();
}

// ── Stage ───────────────────────────────────────────────────────────────────────────────────────

void Ui::stageBar() {
  Settings& s = app_.settings;
  const float mid = ImGui::GetWindowPos().y + px(22), right = ImGui::GetWindowPos().x + ImGui::GetWindowWidth() - px(10);
  if (press("grid", ICON_GRID, nullptr, s.grid ? Look::On : Look::Ghost, "Every window side by side")) s.grid = true;
  ImGui::SameLine(0, px(2));
  if (press("single", ICON_SINGLE, nullptr, s.grid ? Look::Ghost : Look::On, "Only the selected window, large")) s.grid = false;
  const float x = ImGui::GetItemRectMax().x + px(14);
  if (app_.input.playing()) {
    const Instance* f = app_.input.focus();
    textAt(gBody, x, mid, kAmber, ("Playing" + (f ? " " + f->config.name : std::string()) + ". Right Ctrl gives the mouse back.").c_str());
  } else {
    textAt(gSmall, x, mid, kFaint, "Click a window to play it. Right Ctrl gives the mouse back.");
  }
  const bool live = std::any_of(app_.instances.begin(), app_.instances.end(), [](auto& i) { return i->live(); });
  const bool recording = std::any_of(app_.instances.begin(), app_.instances.end(), [&](auto& i) { return app_.recording(i.get()); });
  const float shotW = px(122), recW = px(106);
  ImGui::SetCursorScreenPos({right - shotW - recW - px(8), mid - px(15)});
  ImGui::BeginDisabled(!live);
  if (press("shot-all", ICON_CAMERA, "Screenshot", Look::Normal, "A picture of every window", shotW)) app_.shot(nullptr);
  ImGui::SameLine();
  if (press("rec-all", recording ? ICON_STOP : ICON_RECORD, recording ? "Stop" : "Record", recording ? Look::Danger : Look::Normal, "A clip of every window", recW, kRed)) recordAll();
  ImGui::EndDisabled();
}

void Ui::stage(ImVec2 size) {
  if (app_.selected && !app_.selected->config.bot) large_ = app_.selected;
  std::vector<Instance*> shown;
  for (auto& i : app_.instances)
    if (!i->config.bot && (app_.settings.grid || !large_ || i.get() == large_)) shown.push_back(i.get());
  const int count = static_cast<int>(shown.size());
  const float gap = px(10), bar = px(36);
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
  ImGui::BeginChild("panel", size, 0, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  ImDrawList* d = ImGui::GetWindowDrawList();
  const ImVec2 p = ImGui::GetWindowPos(), q{p.x + size.x, p.y + size.y};
  const float bar = px(36), mid = p.y + bar / 2;
  const bool mine = app_.input.playing() && (app_.input.focus() == &i || i.driven);
  d->AddRectFilled(p, q, kPanel, px(8));

  float x = p.x + px(12);
  d->AddRectFilled({x, mid - px(5)}, {x + px(10), mid + px(5)}, colorOf(i.config), px(3));
  x += px(19);
  textAt(gBold, x, mid, kStrong, i.config.name.c_str());
  x += measure(gBold, i.config.name.c_str()).x + px(12);
  if (const Recorder* r = app_.recorder(&i)) {
    char text[32];
    const int s = static_cast<int>(r->seconds());
    snprintf(text, sizeof text, "REC %d:%02d", s / 60, s % 60);
    textAt(gMono, x, mid, kRed, text);
  } else {
    std::string text = std::to_string(i.config.width) + "x" + std::to_string(i.config.height);
    if (i.live() && !i.stat("fps").empty()) text += "  " + i.stat("fps") + " fps";
    if (size.x > px(360)) textAt(gMono, x, mid, kFaint, text.c_str());
  }
  ImGui::SetCursorPos({size.x - px(4) - px(kControl) * 4, px(3)});
  ImGui::BeginDisabled(!i.live());
  if (press("shot", ICON_CAMERA, nullptr, Look::Ghost, "Screenshot")) app_.shot(&i);
  ImGui::SameLine(0, 0);
  const bool rec = app_.recording(&i);
  if (press("rec", rec ? ICON_STOP : ICON_RECORD, nullptr, Look::Ghost, rec ? "Stop recording" : "Record a clip", 0, rec ? kRed : 0)) app_.toggleRecord(&i);
  ImGui::SameLine(0, 0);
  if (press("mute", i.muted ? ICON_MUTE : ICON_VOLUME, nullptr, Look::Ghost, i.muted ? "Turn its sound on" : "Mute this game", 0, i.muted ? kAmber : 0)) app_.setMuted(&i, !i.muted);
  ImGui::EndDisabled();
  ImGui::SameLine(0, 0);
  ImGui::BeginDisabled(!i.window);
  if (press("pop", ICON_POPOUT, nullptr, Look::Ghost, i.poppedOut ? "Back inside the DevKit" : "Show it as a normal window", 0, i.poppedOut ? kAmber : 0)) {
    if (i.poppedOut) i.park();
    else i.popOut();
  }
  ImGui::EndDisabled();

  // The picture, as large as fits with the game's own shape.
  const ImVec2 area{size.x - px(2), size.y - bar - px(1)};
  const float aspect = static_cast<float>(i.config.width) / static_cast<float>(i.config.height);
  ImVec2 fit{area.x, area.x / aspect};
  if (fit.y > area.y) fit = {area.y * aspect, area.y};
  if (fit.x > 1 && fit.y > 1) {
    d->AddRectFilled({p.x + 1, p.y + bar}, {q.x - 1, q.y - 1}, IM_COL32(4, 4, 5, 255), px(8), ImDrawFlags_RoundCornersBottom);
    const ImVec2 min{std::floor(p.x + px(1) + (area.x - fit.x) / 2), std::floor(p.y + bar + (area.y - fit.y) / 2)};
    const ImVec2 max{std::floor(min.x + fit.x), std::floor(min.y + fit.y)};
    ImGui::SetCursorScreenPos(min);
    if (ImGui::InvisibleButton("view", {max.x - min.x, max.y - min.y})) {
      app_.selected = &i;
      page_ = 0;
      if (i.running()) toPlay_ = &i;
    }
    LiveView& v = views_[&i];
    v.update(i, static_cast<int>(max.y - min.y), mine, device, context);
    if (i.running() && v.texture()) {
      d->AddImage(reinterpret_cast<ImTextureID>(v.texture()), min, max);
    } else {
      const char* text = i.running() || app_.launching() ? "Starting" : "Not running";
      const ImVec2 c{(min.x + max.x) / 2, (min.y + max.y) / 2};
      d->AddText(gIcon, gIcon->FontSize * 1.8f, {c.x - gIcon->FontSize * 0.9f, c.y - px(34)}, kLineStrong, ICON_MONITOR);
      textAt(gBody, c.x - measure(gBody, text).x / 2, c.y + px(12), kFaint, text);
    }
  }
  const bool on = app_.selected == &i;
  d->AddRect(p, q, mine ? colorOf(i.config) : on ? kFaint : kLine, px(8), 0, mine ? px(2) : 1);
  ImGui::EndChild();
  ImGui::PopID();
}

// ── Right: the inspector ────────────────────────────────────────────────────────────────────────

void Ui::inspector() {
  if (tab(ICON_PERSON, "PLAYER", page_ == 0)) page_ = 0;
  ImGui::SameLine(0, px(2));
  if (tab(ICON_SETTINGS, "SETUP", page_ == 1)) page_ = 1;
  ImGui::SameLine(0, px(2));
  if (tab(ICON_CAMERA, "CAPTURE", page_ == 2)) page_ = 2;
  const ImVec2 at = ImGui::GetCursorScreenPos();
  ImGui::GetWindowDrawList()->AddLine({at.x - px(12), at.y}, {at.x + ImGui::GetWindowWidth(), at.y}, kLine);
  ImGui::Dummy({0, px(2)});
  ImGui::BeginChild("page");
  if (page_ == 1) sessionPage();
  else if (page_ == 2) capturePage();
  else if (app_.selected) playerPage(*app_.selected);
  ImGui::EndChild();
}

void Ui::playerPage(Instance& i) {
  InstanceConfig& c = i.config;
  const bool running = i.running();
  ImGui::PushID(&i);
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const float mid = at.y + px(kControl) / 2, w = ImGui::GetContentRegionAvail().x;
  textAt(gIcon, at.x, mid, colorOf(c), c.bot ? ICON_PERSON : ICON_MONITOR);
  textAt(gBold, at.x + px(25), mid, kStrong, c.name.c_str());
  const std::string state = i.stateText();
  const auto games = std::count_if(app_.instances.begin(), app_.instances.end(), [](auto& o) { return !o->config.bot; });
  const bool removable = !running && (c.bot || games > 1);
  const float stateX = at.x + w - (removable ? px(36) : 0) - measure(gSmall, state.c_str()).x;
  ImGui::GetWindowDrawList()->AddCircleFilled({stateX - px(10), mid}, px(3.5f), stateColor(i));
  textAt(gSmall, stateX, mid, kDim, state.c_str());
  ImGui::SetCursorScreenPos({at.x + w - px(kControl), at.y});
  if (removable) {
    if (press("remove", ICON_DELETE, nullptr, Look::Ghost, "Remove this player")) toRemove_ = &i;
  } else {
    ImGui::Dummy({px(1), px(kControl)});
  }
  if (!running) {
    ImGui::BeginDisabled(app_.launching());
    if (press("go", ICON_PLAY, "Launch", Look::Normal, "Only this one", -1)) app_.launch(&i);
    ImGui::EndDisabled();
  } else if (press("end", ICON_STOP, i.stopAskedAt ? "Close it now" : "Close", Look::Danger, nullptr, -1)) {
    if (i.stopAskedAt) i.kill();
    else i.askStop();
  }

  if (c.bot) {
    section("ORDERS");
    segmented("follow", {"Follow the host", "Stay"}, i.follow ? 0 : 1, [&](int n) { app_.order(&i, n == 0, i.fire); });
    segmented("fire", {"Shoot enemies", "Hold fire"}, i.fire ? 0 : 1, [&](int n) { app_.order(&i, i.follow, n == 0); });
    if (running) {
      std::lock_guard lock(i.report->mutex);
      section("LIVE");
      value("Health", std::to_string(i.report->health) + " / 100", i.report->health > 30 ? kText : kRed);
      value("Kills", std::to_string(i.report->kills));
    }
    note("Plays without a game window. It walks where the host walked, and it cannot see walls.");
  }

  section("IDENTITY");
  ImGui::BeginDisabled(running);
  field("Name");
  ImGui::SetNextItemWidth(-px(kControl) - px(8));
  char name[24];
  snprintf(name, sizeof name, "%s", c.name.c_str());
  if (ImGui::InputText("##name", name, sizeof name, ImGuiInputTextFlags_EnterReturnsTrue) || ImGui::IsItemDeactivatedAfterEdit()) {
    const std::string wanted = safeName(name);
    const bool taken = std::any_of(app_.instances.begin(), app_.instances.end(), [&](auto& o) { return o.get() != &i && _stricmp(o->config.name.c_str(), wanted.c_str()) == 0; });
    if (taken) app_.toast("There is already a " + wanted, true);
    else if (!wanted.empty() && wanted != c.name) {
      c.name = wanted;
      if (!c.bot) i.pipe.open(c.name);
    }
  }
  tip("Letters and digits. It names the log and the character record.");
  ImGui::SameLine();
  ImGui::ColorEdit3("##color", c.color, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel);
  tip("The player's color, here and in the game");
  if (!c.bot) {
    segmented("role", {"Host", "Guest"}, c.host ? 0 : 1, [&](int n) {
      if (app_.anyRunning()) return app_.toast("Stop the session first", true);
      if (n == 1) return app_.toast("Make another player the host instead", true);
      for (auto& o : app_.instances) o->config.host = false;
      c.host = true;
    });
  }
  ImGui::EndDisabled();
  if (c.bot) return ImGui::PopID();

  section("CONTROLS");
  field("Played with");
  if (combo("##input", inputName(c.input))) {
    for (int k = 0; k <= static_cast<int>(InputKind::None); ++k) {
      const auto kind = static_cast<InputKind>(k);
      std::string text = inputName(kind);
      if (isPad(kind) && !app_.input.pad(k - static_cast<int>(InputKind::Pad1))) text += "  (not connected)";
      if (ImGui::Selectable(text.c_str(), c.input == kind)) {
        c.input = kind;
        app_.setPad(&i);
      }
    }
    ImGui::EndCombo();
  }
  if (c.input == InputKind::Devices) {
    auto pick = [&](const char* title, const char* id, const char* empty, bool keyboard, std::string& path) {
      std::string text = empty;
      for (const auto& dev : app_.input.devices())
        if (dev.path == path) text = dev.label;
      field(title);
      if (!combo(id, text.c_str())) return;
      if (ImGui::Selectable(empty, path.empty())) path.clear();
      for (const auto& dev : app_.input.devices())
        if (dev.keyboard == keyboard && ImGui::Selectable(dev.label.c_str(), dev.path == path)) path = dev.path;
      ImGui::EndCombo();
    };
    pick("Keyboard", "##keyboard", "None", true, c.keyboard);
    pick("Mouse", "##mouse", "None", false, c.mouse);
  }

  section("PICTURE");
  std::string size = std::to_string(c.width) + " x " + std::to_string(c.height);
  for (const auto& z : kSizes)
    if (z.w == c.width && z.h == c.height) size = z.name;
  ImGui::BeginDisabled(running);
  field("Render size");
  if (combo("##size", size.c_str())) {
    for (const auto& z : kSizes)
      if (ImGui::Selectable(z.name, z.w == c.width && z.h == c.height)) c.width = z.w, c.height = z.h;
    ImGui::EndCombo();
  }
  ImGui::EndDisabled();
  tip(running ? "It changes at the next launch" : "What the game renders, and so the sharpest capture. The live view fits any size.");

  if (i.live()) {
    section("QUICK COMMANDS");
    struct Quick { const char *name, *line, *hint; };
    static constexpr Quick quick[] = {{"God mode", "tgm", "tgm"}, {"Heal", "player.resethealth", "player.resethealth"}, {"No clip", "tcl", "tcl"},
                                      {"Free camera", "tfc", "tfc"}, {"Menus on/off", "tm", "tm: hides the HUD for a clean capture"}, {"Kill all", "killall", "killall: everybody near"}};
    const float half = std::floor((w - px(8)) / 2);
    int n = 0;
    for (const auto& q : quick) {
      if (n++ % 2) ImGui::SameLine();
      if (press(q.name, nullptr, q.name, Look::Normal, q.hint, half)) app_.console(&i, q.line);
    }
  }
  if (i.live() && !i.status.empty()) {
    section("LIVE");
    value("Session", i.stat("phase"));
    value("Players", i.stat("players"));
    value("Cell", i.stat("cell"));
    value("Position", i.stat("x") + ", " + i.stat("y") + ", " + i.stat("z"));
    value("Frame rate", i.stat("fps").empty() ? "" : i.stat("fps") + " fps");
  }
  ImGui::PopID();
}

void Ui::sessionPage() {
  Settings& s = app_.settings;
  label(gCaps, kDim, "BUILD");
  field("Folder with fo3coop.exe");
  static char build[512];
  static bool editing = false;
  if (!editing) snprintf(build, sizeof build, "%s", s.buildDir.c_str());
  if (ImGui::InputText("##build", build, sizeof build)) s.buildDir = build;
  editing = ImGui::IsItemActive();
  tip(s.buildDir.c_str());
  note("Its plugin is installed in the game at each launch.");
  field("Server port");
  ImGui::BeginDisabled(app_.anyRunning());
  if (ImGui::InputInt("##port", &s.port, 0)) s.port = std::clamp(s.port, 1024, 65535);
  ImGui::EndDisabled();

  section("LOGS");
  note("The logs of every session are saved when its last game closes.");
  if (press("save", ICON_SAVE, "Save them now", Look::Normal, nullptr, -1)) app_.saveLogs();
  if (press("open", ICON_FOLDER, "Open the saved logs", Look::Normal, nullptr, -1)) openInExplorer(app_.sessionsDir());

  section("KEYS");
  value("Right Ctrl", "gives the mouse back");
  value("Ctrl+1 ... 8", "play that window");
  value("F12", "picture of the DevKit");
}

void Ui::capturePage() {
  Settings& s = app_.settings;
  auto choice = [&](const char* title, const char* id, int& current, std::initializer_list<std::pair<const char*, int>> options) {
    field(title);
    const char* text = "Custom";
    for (const auto& [name, v] : options)
      if (v == current) text = name;
    if (combo(id, text)) {
      for (const auto& [name, v] : options)
        if (ImGui::Selectable(name, v == current)) current = v;
      ImGui::EndCombo();
    }
  };
  label(gCaps, kDim, "PICTURE");
  choice("Size", "##height", s.captureHeight, {{"As the game renders it", 0}, {"720p", 720}, {"1080p", 1080}, {"1440p", 1440}, {"4K", 2160}});
  note("Real detail comes from each player's render size: for a true 4K clip, launch that player in 4K.");
  section("CLIPS");
  choice("Frame rate", "##fps", s.fps, {{"24 fps (film)", 24}, {"30 fps", 30}, {"60 fps", 60}});
  choice("Quality", "##mbps", s.megabits, {{"Small file, 12 Mbit/s", 12}, {"Good, 40 Mbit/s", 40}, {"4K and editing, 90 Mbit/s", 90}});
  checkbox("Record the game's sound", &s.audio);
  section("FILES");
  if (press("open", ICON_FOLDER, "Open the captures folder", Look::Normal, nullptr, -1)) openInExplorer(app_.capturesDir());
}

// ── Dock: logs and console ──────────────────────────────────────────────────────────────────────

void Ui::dock() {
  if (tab(ICON_LIST, "LOGS", dock_ == 0)) dock_ = 0;
  ImGui::SameLine(0, px(2));
  if (tab(ICON_CONSOLE, "CONSOLE", dock_ == 1)) dock_ = 1;
  ImGui::SameLine(0, px(14));
  if (dock_ == 0) logsTab();
  else consoleTab();
}

static bool containsText(const std::string& text, const char* what) {
  const size_t n = strlen(what);
  if (!n) return true;
  return std::search(text.begin(), text.end(), what, what + n, [](char a, char b) { return tolower(static_cast<unsigned char>(a)) == tolower(static_cast<unsigned char>(b)); }) != text.end();
}

// Keeps to the newest line while it is in sight; scrolled up, it stays where it was left.
void Ui::logLines(const std::vector<const LogLine*>& lines, float height) {
  ImGui::PushStyleColor(ImGuiCol_ChildBg, kBack);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(px(10), px(8)));
  ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, px(6));
  ImGui::BeginChild("lines", {0, height}, ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
  ImGui::PopStyleVar(2);
  ImGui::PopStyleColor();
  logCenter = {ImGui::GetWindowPos().x + ImGui::GetWindowWidth() / 2, ImGui::GetWindowPos().y + ImGui::GetWindowHeight() / 2};
  logAtEnd = ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 1;
  ImGui::PushFont(gMono);
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(px(10), px(3)));
  ImGuiListClipper clip;
  clip.Begin(static_cast<int>(lines.size()));
  while (clip.Step())
    for (int n = clip.DisplayStart; n < clip.DisplayEnd; ++n) {
      const LogLine& l = *lines[n];
      ImU32 tag = kFaint;
      for (auto& i : app_.instances)
        if (l.source == i->config.name) tag = colorOf(i->config);
      ImGui::PushStyleColor(ImGuiCol_Text, tag);
      ImGui::Text("%-12.24s", l.source.c_str());
      ImGui::PopStyleColor();
      ImGui::SameLine();
      ImGui::PushStyleColor(ImGuiCol_Text, l.level == 'E' ? kRed : l.level == 'W' ? kAmber : l.level == 'D' ? kFaint : kText);
      ImGui::TextUnformatted(l.text.c_str(), l.text.c_str() + l.text.size());
      ImGui::PopStyleColor();
    }
  clip.End();
  if (logAtEnd) ImGui::SetScrollY(ImGui::GetScrollMaxY() + 100000);
  ImGui::PopStyleVar();
  ImGui::PopFont();
  ImGui::EndChild();
}

void Ui::logsTab() {
  std::vector<std::string> sources = {"Everything"};
  for (const auto& i : app_.instances) sources.push_back(i->config.name);
  for (const char* s : {"server", "launcher", "console", "devkit"}) sources.push_back(s);
  if (source_ >= static_cast<int>(sources.size())) source_ = 0;
  std::vector<const LogLine*> lines;
  lines.reserve(app_.logs.lines.size());
  for (const auto& l : app_.logs.lines) {
    if (source_ && l.source != sources[source_] && l.source != sources[source_] + " launcher") continue;
    if (problemsOnly_ && l.level != 'W' && l.level != 'E') continue;
    if (containsText(l.text, filter_)) lines.push_back(&l);
  }

  ImGui::SetNextItemWidth(px(140));
  if (combo("##source", sources[source_].c_str())) {
    for (int n = 0; n < static_cast<int>(sources.size()); ++n)
      if (ImGui::Selectable(sources[n].c_str(), n == source_)) source_ = n;
    ImGui::EndCombo();
  }
  ImGui::SameLine();
  ImGui::SetNextItemWidth(px(190));
  ImGui::InputTextWithHint("##filter", "Filter", filter_, sizeof filter_);
  ImGui::SameLine();
  checkbox("Only problems", &problemsOnly_);
  ImGui::SameLine(ImGui::GetWindowWidth() - px(8) - px(kControl) * 3 - px(4));
  if (press("copy", ICON_COPY, nullptr, Look::Ghost, "Copy these lines")) {
    std::string all;
    for (const LogLine* l : lines) all += l->source + "  " + l->text + "\r\n";
    ImGui::SetClipboardText(all.c_str());
    app_.toast(std::to_string(lines.size()) + " lines copied");
  }
  ImGui::SameLine(0, px(2));
  if (press("save", ICON_SAVE, nullptr, Look::Ghost, "Save the logs of this session now")) app_.saveLogs();
  ImGui::SameLine(0, px(2));
  const bool clear = press("clear", ICON_DELETE, nullptr, Look::Ghost, "Clear the list (the files stay)");
  logLines(lines, 0);
  if (clear) app_.logs.clear();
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
  std::vector<Instance*> games = {nullptr};
  for (const auto& i : app_.instances)
    if (!i->config.bot) targets.push_back(i->config.name), games.push_back(i.get());
  if (target_ >= static_cast<int>(targets.size())) target_ = 0;
  ImGui::AlignTextToFramePadding();
  label(gSmall, kFaint, "Fallout 3 console commands, sent to one window or to all of them");

  std::vector<const LogLine*> lines;
  for (const auto& l : app_.logs.lines)
    if (l.source == "console") lines.push_back(&l);
  logLines(lines, -px(kControl) - px(8));

  ImGui::SetNextItemWidth(px(140));
  if (combo("##target", targets[target_].c_str())) {
    for (int n = 0; n < static_cast<int>(targets.size()); ++n)
      if (ImGui::Selectable(targets[n].c_str(), n == target_)) target_ = n;
    ImGui::EndCombo();
  }
  ImGui::SameLine();
  ImGui::SetNextItemWidth(-px(88));
  ImGui::PushFont(gMono);
  const float padY = std::floor((px(kControl) - ImGui::GetFontSize()) / 2);
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(px(10), padY));
  bool go = ImGui::InputTextWithHint("##command", "tgm, coc MegatonPlaza, player.additem 0000000F 100", command_, sizeof command_,
                                     ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackHistory, historyCallback, this);
  ImGui::PopStyleVar();
  ImGui::PopFont();
  if (go) ImGui::SetKeyboardFocusHere(-1);
  ImGui::SameLine();
  go |= press("run", nullptr, "Run", Look::Normal, nullptr, -1);
  if (go && command_[0]) {
    if (std::none_of(games.begin(), games.end(), [](Instance* i) { return i && i->live(); })) app_.toast("No game is running", true);
    app_.console(games[target_], command_);
    std::erase(history_, std::string(command_));
    history_.push_back(command_);
    historyAt_ = -1;
    command_[0] = 0;
  }
}

void Ui::statusBar() {
  const ImVec2 at = ImGui::GetWindowPos();
  const float mid = at.y + px(kStatus) / 2;
  float x = at.x + px(12);
  auto part = [&](const std::string& text, ImU32 color) { textAt(gMono, x, mid, color, text.c_str()), x += measure(gMono, text.c_str()).x + px(20); };
  part(std::string("v") + fo3coop::kModVersion, kFaint);
  part("port " + std::to_string(app_.settings.port), kFaint);
  part(app_.settings.buildDir, kFaint);
  const Instance* i = app_.selected;
  if (!i || !i->live() || i->stat("cell").empty()) return;
  const std::string text = i->config.name + "  cell " + i->stat("cell") + "  " + i->stat("x") + ", " + i->stat("y") + ", " + i->stat("z");
  textAt(gMono, at.x + ImGui::GetWindowWidth() - px(12) - measure(gMono, text.c_str()).x, mid, kDim, text.c_str());
}

// ── Over everything ─────────────────────────────────────────────────────────────────────────────

void Ui::toasts() {
  float y = ImGui::GetMainViewport()->Size.y - px(kStatus + 12);
  int n = 0;
  for (auto it = app_.toasts.rbegin(); it != app_.toasts.rend() && n < 4; ++it, ++n) {
    ImGui::SetNextWindowPos({ImGui::GetMainViewport()->Size.x - px(18), y}, ImGuiCond_Always, {1, 1});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, px(8));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, kPanel3);
    ImGui::PushStyleColor(ImGuiCol_Text, it->error ? kRed : kText);
    ImGui::Begin(("toast" + std::to_string(n)).c_str(), nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings);
    ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
    ImGui::TextUnformatted(it->text.c_str());
    y -= ImGui::GetWindowHeight() + px(8);
    ImGui::End();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(2);
  }
}

void Ui::closeDialog() {
  if (wantsClose && !ImGui::IsPopupOpen("Games are still open")) ImGui::OpenPopup("Games are still open");
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, {0.5f, 0.5f});
  if (!ImGui::BeginPopupModal("Games are still open", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) return;
  ImGui::PushFont(gBold);
  ImGui::TextUnformatted("Games are still open");
  ImGui::PopFont();
  label(gBody, kDim, "They can close with the DevKit, or stay as normal windows.");
  ImGui::Dummy({0, px(4)});
  if (press("close", nullptr, "Close the games", Look::Danger)) app_.stopAll();
  ImGui::SameLine();
  if (press("leave", nullptr, "Leave them open", Look::Normal)) PostQuitMessage(0);
  ImGui::SameLine();
  if (press("cancel", nullptr, "Cancel", Look::Ghost)) {
    wantsClose = false;
    ImGui::CloseCurrentPopup();
  }
  if (wantsClose && !app_.anyRunning()) PostQuitMessage(0);
  ImGui::EndPopup();
}

}  // namespace dk
