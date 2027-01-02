#pragma once
#include <dwmapi.h>

#include <functional>
#include <map>

#include "app.h"
#include "imgui.h"

namespace dk {

// Draws the DevKit and keeps the live views (DWM thumbnails of the game windows) in place.
class Ui {
 public:
  explicit Ui(App& app) : app_(app) {}
  ~Ui();
  static void loadStyle(float scale);
  void draw();
  bool wantsClose = false;  // asked to close with games open
  ImTextureID logo = 0;

  // The window has no caption of its own: is this client point a free part of the title bar?
  bool dragsWindow(ImVec2 point) const;

  // For the self-test.
  void showConsole() { dock_ = 1; }
  ImVec2 logCenter{};
  bool logAtEnd = true;

 private:
  void titleBar();
  void menu(const char* name, const std::function<void()>& items);
  void leftPanel();
  void playerRow(Instance& i);
  void scenarioList();
  void stageBar();
  void stage(ImVec2 size);
  void panel(Instance& i, ImVec2 size);
  void inspector();
  void playerPage(Instance& i);
  void sessionPage();
  void capturePage();
  void dock();
  void logsTab();
  void consoleTab();
  void logLines(const std::vector<const LogLine*>& lines, float height);
  void statusBar();
  void toasts();
  void closeDialog();
  void liveView(Instance& i, ImVec2 min, ImVec2 max);
  void recordAll();

  App& app_;
  struct View {
    HWND window = nullptr;
    HTHUMBNAIL thumbnail = nullptr;
    bool drawn = false;
  };
  std::map<Instance*, View> views_;
  Instance* toPlay_ = nullptr;
  Instance* toRemove_ = nullptr;
  Instance* large_ = nullptr;  // the one shown when only one is
  std::vector<std::pair<ImVec2, ImVec2>> titleItems_;
  std::string openMenu_;
  int page_ = 0, dock_ = 0;  // selected tabs
  char filter_[128] = {};
  char command_[256] = {};
  int source_ = 0, target_ = 0;
  bool problemsOnly_ = false;
  std::vector<std::string> history_;
  int historyAt_ = -1;
  friend int historyCallback(ImGuiInputTextCallbackData*);
};

}  // namespace dk
