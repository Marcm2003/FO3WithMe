#pragma once
#include <functional>
#include <map>

#include "app.h"
#include "imgui.h"
#include "view.h"

namespace dk {

// Draws the DevKit and the games in it.
class Ui {
 public:
  explicit Ui(App& app) : app_(app) {}
  static void loadStyle(float scale);
  void draw();
  bool wantsClose = false;  // asked to close with games open
  ImTextureID logo = 0;
  ID3D11Device* device = nullptr;
  ID3D11DeviceContext* context = nullptr;

  // The window has no caption of its own: is this client point a free part of the title bar?
  bool dragsWindow(ImVec2 point) const;

  // For the self-test.
  uint32_t viewFrames(Instance& i) { return views_[&i].frames(); }
  void show(int page, int dock) { page_ = page, dock_ = dock; }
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
  void recordAll();

  App& app_;
  std::map<Instance*, LiveView> views_;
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
