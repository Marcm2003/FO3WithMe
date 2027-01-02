#pragma once
#include <windows.h>

#include <atomic>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// One Fallout 3 (or mock) window: its settings, its processes and the named pipe to its plugin
// (client/src/devkit.h documents the protocol).
namespace dk {

enum class InputKind { KeyboardMouse, Devices, Pad1, Pad2, Pad3, Pad4, None };

struct InstanceConfig {
  std::string name = "Host";  // letters and digits: it names the log and the pipe
  bool host = false;
  bool bot = false;  // a companion (tools/bot/companion.h): no game and no window
  float color[3] = {0.42f, 0.83f, 0.52f};
  InputKind input = InputKind::KeyboardMouse;
  std::string keyboard, mouse;  // Raw Input device paths, for InputKind::Devices
  int width = 1280, height = 720;
};

// Line client on \\.\pipe\fo3withme-devkit-<name>, on its own thread.
class Pipe {
 public:
  using Answer = std::function<void(bool ok, const std::string& payload)>;
  ~Pipe() { close(); }
  void open(const std::string& name);
  void close();
  bool connected() const { return connected_; }
  // `answer` runs on the UI thread, in poll().
  void send(const std::string& command, Answer answer = {});
  void poll();

 private:
  void run(std::string path);
  std::thread thread_;
  std::atomic<bool> stop_{false}, connected_{false};
  std::mutex mutex_;
  std::string out_;
  std::deque<std::string> in_;
  std::map<unsigned, Answer> waiting_;
  unsigned nextId_ = 1;
};

// What a companion last said about itself, written by the thread that reads its output.
struct BotReport {
  std::mutex mutex;
  std::string doing;
  int health = 100, kills = 0;
};

struct Instance {
  explicit Instance(InstanceConfig c) : config(std::move(c)) {}
  ~Instance();

  InstanceConfig config;
  Pipe pipe;
  std::map<std::string, std::string> status;  // the last answer to `status`

  HANDLE process = nullptr;  // the launcher (fo3coop.exe), or the mock game itself
  DWORD processId = 0;
  DWORD gamePid = 0;
  HWND window = nullptr;
  bool parked = false;     // moved off the screen: shown in the live view
  bool poppedOut = false;  // left on the desktop as a normal window
  bool muted = false;
  bool configured = false;  // input sent after the pipe connected
  HANDLE orders = nullptr;  // a companion's standard input
  std::shared_ptr<BotReport> report = std::make_shared<BotReport>();
  bool follow = true, fire = true;
  void order(const std::string& line);
  ULONGLONG lastAsk = 0, stopAskedAt = 0, lastStatus = 0, lastWindowSearch = 0, lastRestore = 0;

  bool running() const { return process || gamePid; }
  bool live() const { return pipe.connected(); }
  std::string stat(const char* key) const;
  std::string stateText() const;

  // Once per UI frame: processes, window, status.
  void update(bool mock);
  void askStop();
  void kill();
  void park();
  void popOut();
  void forget();  // closed: back to the stopped state

  // Injected input, sent when it changed (input.cpp fills it).
  uint8_t keys[256] = {};
  int dx = 0, dy = 0, wheel = 0;
  uint8_t buttons = 0;
  bool keysDirty = false, mouseDirty = false, driven = false;
  void setDriven(bool on);
  void flushInput();
};

// Runs `exe args` with extra environment variables and no console window; its output goes to
// `line`, from a thread. `input` receives the write end of its standard input. Returns the process handle (null: it did not start).
HANDLE launch(const std::wstring& exe, const std::wstring& args, const std::wstring& dir,
              const std::vector<std::pair<std::wstring, std::wstring>>& env, std::function<void(std::string)> line, DWORD* pid,
              HANDLE* input = nullptr);

std::string safeName(const std::string& name);

}  // namespace dk
