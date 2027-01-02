#pragma once
#include <windows.h>

#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "capture.h"
#include "input.h"
#include "instance.h"
#include "logs.h"
#include "scenarios.h"

// Everything the DevKit does, without the drawing (ui.cpp).
namespace dk {

struct Settings {
  std::string buildDir;  // folder with fo3coop.exe
  int port = 7850;
  int captureHeight = 0;  // 0: as rendered
  int fps = 60, megabits = 40;
  bool audio = true;
  bool grid = true;  // false: one window large
  float left = 250, right = 300, dock = 240;
};

struct Toast {
  std::string text;
  bool error;
  ULONGLONG until;
};

class App {
 public:
  App(HWND hwnd, bool mock, std::filesystem::path dataDir);
  ~App();

  void update();  // once per frame

  // Sessions.
  void launch(Instance* one = nullptr);  // null: all that are stopped
  void stopAll();
  bool anyRunning() const;
  bool launching() const { return !pending_.empty() || doctor_; }
  Instance* add(bool bot = false);
  void remove(Instance* i);
  Instance* host() const;

  void console(Instance* to, const std::string& line);  // null: all
  void runScenario(const Scenario& s);
  bool scenarioRunning() const { return !steps_.empty(); }
  void reloadScenarios();
  void editScenarios();

  void shot(Instance* i);  // null: all
  void toggleRecord(Instance* i);
  bool recording(const Instance* i) const;
  const Recorder* recorder(const Instance* i) const;
  void order(Instance* i, bool follow, bool fire);  // a companion
  void setMuted(Instance* i, bool muted);
  void setPad(Instance* i);  // after its input changed
  void saveLogs();

  void toast(const std::string& text, bool error = false);  // any thread
  void saveSettings();
  std::filesystem::path capturesDir() const { return data_ / "captures"; }
  std::filesystem::path sessionsDir() const { return data_ / "sessions"; }

  HWND hwnd;
  const bool mock;
  Settings settings;
  std::vector<std::unique_ptr<Instance>> instances;
  Instance* selected = nullptr;
  Input input;
  Logs logs;
  std::vector<Scenario> scenarios;
  std::deque<Toast> toasts;  // UI thread
  bool pictureOfSelf = false;  // asked for: the DevKit itself, as it looks

 private:
  void loadSettings();
  bool start(Instance& i);
  bool startBot(Instance& i);
  void finishDoctor();
  std::filesystem::path newFile(const Instance& i, const char* extension) const;

  std::filesystem::path data_, exeDir_;
  std::deque<Instance*> pending_;
  ULONGLONG nextLaunch_ = 0;
  HANDLE doctor_ = nullptr;
  bool installed_ = false;  // doctor --fix ran since a game last had the plugin open
  bool session_ = false;
  std::deque<ScenarioStep> steps_;
  ULONGLONG stepsWait_ = 0;
  std::vector<std::pair<const Instance*, std::unique_ptr<Recorder>>> recorders_;
  std::mutex toastMutex_;
  std::vector<Toast> newToasts_;
};

std::string timestamp();
void openInExplorer(const std::filesystem::path& p);

}  // namespace dk
