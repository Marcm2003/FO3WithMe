#pragma once
#include <dwmapi.h>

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

 private:
  void topBar();
  void sidebar();
  void card(Instance& i, int index);
  void stage(ImVec2 size);
  void panel(Instance& i, ImVec2 size);
  void logsTab();
  void consoleTab();
  void scenariosTab();
  void captureTab();
  void toasts();
  void closeDialog();
  void liveView(Instance& i, ImVec2 min, ImVec2 max);

  App& app_;
  struct View {
    HWND window = nullptr;
    HTHUMBNAIL thumbnail = nullptr;
    bool drawn = false;
  };
  std::map<Instance*, View> views_;
  Instance* toPlay_ = nullptr;
  Instance* toRemove_ = nullptr;
  char filter_[128] = {};
  char command_[256] = {};
  int source_ = 0, target_ = 0;
  bool problemsOnly_ = false, follow_ = true;
  std::vector<std::string> history_;
  int historyAt_ = -1;
  friend int historyCallback(ImGuiInputTextCallbackData*);
};

}  // namespace dk
