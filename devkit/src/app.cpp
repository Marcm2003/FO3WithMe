#include "app.h"

#include <shellapi.h>

#include <algorithm>
#include <cstdio>

#include "fo3coop/game_files.h"

namespace fs = std::filesystem;
namespace files = fo3coop::files;

namespace dk {

std::string timestamp() {
  SYSTEMTIME t;
  GetLocalTime(&t);
  char text[32];
  snprintf(text, sizeof text, "%04u-%02u-%02u_%02u-%02u-%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
  return text;
}

void openInExplorer(const fs::path& p) {
  std::error_code ec;
  if (!p.has_extension()) fs::create_directories(p, ec);
  ShellExecuteW(nullptr, L"open", p.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

App::App(HWND window, bool useMock, fs::path dataDir) : hwnd(window), mock(useMock), data_(std::move(dataDir)) {
  wchar_t exe[MAX_PATH];
  GetModuleFileNameW(nullptr, exe, MAX_PATH);
  exeDir_ = fs::path(exe).parent_path();
  std::error_code ec;
  fs::create_directories(data_, ec);
  settings.buildDir = files::narrow(exeDir_.wstring());
  loadSettings();
  if (instances.empty()) {
    add();
    add();
  }
  selected = instances.front().get();
  for (auto& i : instances)
    if (!i->config.bot) i->pipe.open(i->config.name);  // finds games left running by an earlier DevKit
  input.attach(hwnd);
  reloadScenarios();
}

App::~App() {
  input.release(instances);
  recorders_.clear();
  saveSettings();
  // Games still open go back to the desktop, or nobody could reach them.
  for (auto& i : instances)
    if (i->window && i->parked) i->popOut();
}

// ── Settings ────────────────────────────────────────────────────────────────────────────────────

void App::loadSettings() {
  const std::string file = files::narrow((data_ / "settings.ini").wstring());
  auto text = [&](const std::string& section, const char* key, const std::string& def) {
    char buf[1024];
    GetPrivateProfileStringA(section.c_str(), key, def.c_str(), buf, sizeof buf, file.c_str());
    return std::string(buf);
  };
  auto number = [&](const std::string& section, const char* key, int def) { return static_cast<int>(GetPrivateProfileIntA(section.c_str(), key, def, file.c_str())); };
  settings.buildDir = text("DevKit", "build", settings.buildDir);
  settings.port = number("DevKit", "port", settings.port);
  settings.captureHeight = number("DevKit", "captureHeight", settings.captureHeight);
  settings.fps = std::clamp(number("DevKit", "fps", settings.fps), 10, 120);
  settings.megabits = std::clamp(number("DevKit", "megabits", settings.megabits), 2, 200);
  settings.audio = number("DevKit", "audio", 1) != 0;
  settings.grid = number("DevKit", "grid", 1) != 0;
  settings.left = static_cast<float>(number("DevKit", "left", 250));
  settings.right = static_cast<float>(number("DevKit", "right", 300));
  settings.dock = static_cast<float>(number("DevKit", "dock", 240));
  const int count = std::clamp(number("DevKit", "instances", 0), 0, 8);
  for (int n = 0; n < count; ++n) {
    const std::string s = "Instance" + std::to_string(n + 1);
    InstanceConfig c;
    c.name = safeName(text(s, "name", "Player" + std::to_string(n + 1)));
    if (c.name.empty() || std::any_of(instances.begin(), instances.end(), [&](auto& i) { return i->config.name == c.name; })) continue;
    c.bot = number(s, "bot", 0) != 0;
    c.host = !c.bot && number(s, "host", n == 0) != 0 && !host();
    unsigned rgb = 0x6BD485;
    sscanf(text(s, "color", "6BD485").c_str(), "%x", &rgb);
    for (int k = 0; k < 3; ++k) c.color[k] = static_cast<float>((rgb >> (16 - 8 * k)) & 255) / 255.0f;
    c.input = static_cast<InputKind>(std::clamp(number(s, "input", 0), 0, static_cast<int>(InputKind::None)));
    c.keyboard = text(s, "keyboard", "");
    c.mouse = text(s, "mouse", "");
    c.width = std::clamp(number(s, "width", 1280), 640, 7680);
    c.height = std::clamp(number(s, "height", 720), 480, 4320);
    instances.push_back(std::make_unique<Instance>(c));
  }
}

static std::string hexColor(const InstanceConfig& c) {
  char text[8];
  snprintf(text, sizeof text, "%02X%02X%02X", static_cast<int>(c.color[0] * 255 + 0.5f), static_cast<int>(c.color[1] * 255 + 0.5f), static_cast<int>(c.color[2] * 255 + 0.5f));
  return text;
}

void App::saveSettings() {
  const std::string file = files::narrow((data_ / "settings.ini").wstring());
  auto put = [&](const std::string& section, const char* key, const std::string& value) {
    WritePrivateProfileStringA(section.c_str(), key, ("\"" + value + "\"").c_str(), file.c_str());
  };
  auto num = [&](const std::string& section, const char* key, int value) { WritePrivateProfileStringA(section.c_str(), key, std::to_string(value).c_str(), file.c_str()); };
  put("DevKit", "build", settings.buildDir);
  num("DevKit", "port", settings.port);
  num("DevKit", "captureHeight", settings.captureHeight);
  num("DevKit", "fps", settings.fps);
  num("DevKit", "megabits", settings.megabits);
  num("DevKit", "audio", settings.audio);
  num("DevKit", "grid", settings.grid);
  num("DevKit", "left", static_cast<int>(settings.left));
  num("DevKit", "right", static_cast<int>(settings.right));
  num("DevKit", "dock", static_cast<int>(settings.dock));
  num("DevKit", "instances", static_cast<int>(instances.size()));
  for (size_t n = 0; n < instances.size(); ++n) {
    const std::string s = "Instance" + std::to_string(n + 1);
    const InstanceConfig& c = instances[n]->config;
    put(s, "name", c.name);
    num(s, "host", c.host);
    num(s, "bot", c.bot);
    put(s, "color", hexColor(c));
    num(s, "input", static_cast<int>(c.input));
    put(s, "keyboard", c.keyboard);
    put(s, "mouse", c.mouse);
    num(s, "width", c.width);
    num(s, "height", c.height);
  }
}

// ── Instances ───────────────────────────────────────────────────────────────────────────────────

Instance* App::host() const {
  for (auto& i : instances)
    if (i->config.host) return i.get();
  return nullptr;
}

Instance* App::add(bool bot) {
  static constexpr float kColors[][3] = {{0.42f, 0.83f, 0.52f}, {0.98f, 0.70f, 0.30f}, {0.38f, 0.68f, 0.98f}, {0.93f, 0.45f, 0.62f}, {0.72f, 0.58f, 0.96f}, {0.35f, 0.82f, 0.80f}};
  if (instances.size() >= 8) return nullptr;
  InstanceConfig c;
  c.bot = bot;
  c.host = !bot && !host();
  auto taken = [&](const std::string& n) { return std::any_of(instances.begin(), instances.end(), [&](auto& i) { return i->config.name == n; }); };
  const std::string base = bot ? "Companion" : c.host ? "Host" : "Guest";
  c.name = base;
  for (int n = 2; taken(c.name); ++n) c.name = base + std::to_string(n);
  memcpy(c.color, kColors[instances.size() % std::size(kColors)], sizeof c.color);
  instances.push_back(std::make_unique<Instance>(c));
  return instances.back().get();
}

void App::remove(Instance* gone) {
  const auto games = std::count_if(instances.begin(), instances.end(), [](auto& i) { return !i->config.bot; });
  if (gone->running() || (!gone->config.bot && games < 2)) return;
  input.onDeviceRemoved(gone);
  std::erase(pending_, gone);
  std::erase_if(recorders_, [&](auto& r) { return r.first == gone; });
  std::erase_if(instances, [&](auto& i) { return i.get() == gone; });
  selected = instances.front().get();
}

bool App::anyRunning() const {
  return std::any_of(instances.begin(), instances.end(), [](auto& i) { return i->running(); });
}

void App::launch(Instance* one) {
  const bool running = anyRunning();
  auto queue = [&](Instance* i) {
    if (!i->running() && std::find(pending_.begin(), pending_.end(), i) == pending_.end()) pending_.push_back(i);
  };
  if (one) queue(one);
  else {
    for (auto& i : instances) if (i->config.host) queue(i.get());
    for (auto& i : instances) if (!i->config.host && !i->config.bot) queue(i.get());
    for (auto& i : instances) if (i->config.bot) queue(i.get());
  }
  if (pending_.empty()) return;
  saveSettings();
  if (!session_) {
    session_ = true;
    logs.clear();
  }
  if (mock || running) {
    installed_ = true;  // a running game has the plugin open: it cannot be replaced now
    return;
  }
  installed_ = false;
  if (doctor_) return;
  const fs::path dir = files::widen(settings.buildDir);
  logs.add("launcher", "doctor --fix (installs the plugin of " + settings.buildDir + ")");
  doctor_ = dk::launch((dir / "fo3coop.exe").wstring(), L"doctor --fix", dir.wstring(), {}, [this](std::string l) { logs.add("launcher", l); }, nullptr);
  if (!doctor_) {
    pending_.clear();
    toast("fo3coop.exe does not start: check the build folder", true);
  }
}

void App::finishDoctor() {
  if (!doctor_ || WaitForSingleObject(doctor_, 0) != WAIT_OBJECT_0) return;
  DWORD code = 1;
  GetExitCodeProcess(doctor_, &code);
  CloseHandle(doctor_);
  doctor_ = nullptr;
  installed_ = code == 0;
  if (code) {
    pending_.clear();
    toast("The install is not ready: see the launcher's lines in Logs", true);
  }
}

bool App::startBot(Instance& i) {
  const InstanceConfig& c = i.config;
  int index = 0;  // its place in the line behind the host
  for (auto& o : instances) {
    if (o.get() == &i) break;
    index += o->config.bot;
  }
  const fs::path dir = mock ? exeDir_ : fs::path(files::widen(settings.buildDir));
  // The test windows have no server: port 1 keeps a mock companion out of a real game.
  const std::wstring args = L"--companion --server 127.0.0.1:" + std::to_wstring(mock ? 1 : settings.port) + L" --name " + files::widen(c.name) + L" --index " + std::to_wstring(index) +
                            L" --color " + files::widen(hexColor(c));
  i.forget();
  i.process = dk::launch((dir / "fo3coop-bot.exe").wstring(), args, dir.wstring(), {}, [this, name = c.name, report = i.report](std::string l) {
    char doing[32];
    int health = 0, kills = 0;
    if (sscanf(l.c_str(), "state %31s %d %d", doing, &health, &kills) != 3) return logs.add(name, l);
    std::lock_guard lock(report->mutex);
    report->doing = doing;
    report->doing[0] = static_cast<char>(toupper(static_cast<unsigned char>(doing[0])));
    report->health = health;
    report->kills = kills;
  }, &i.processId, &i.orders);
  if (!i.process) toast(c.name + " did not start: is fo3coop-bot.exe in the build folder?", true);
  else order(&i, i.follow, i.fire);
  return i.process != nullptr;
}

void App::order(Instance* i, bool follow, bool fire) {
  i->follow = follow;
  i->fire = fire;
  i->order(follow ? "follow" : "stay");
  i->order(fire ? "fire" : "hold");
}

bool App::start(Instance& i) {
  const InstanceConfig& c = i.config;
  const Instance* h = host();
  if (!c.host && !mock && (!h || !h->running())) {
    toast(c.name + " needs the host running first", true);
    return false;
  }
  if (c.bot) return startBot(i);
  const std::wstring w = std::to_wstring(c.width), hgt = std::to_wstring(c.height);
  std::vector<std::pair<std::wstring, std::wstring>> env = {
      {L"FO3COOP_DEVKIT", files::widen(c.name)},
      {L"FO3COOP_INPUT", c.input >= InputKind::Pad1 && c.input <= InputKind::Pad4 ? L"gamepad:" + std::to_wstring(static_cast<int>(c.input) - static_cast<int>(InputKind::Pad1) + 1) : L"keyboard"},
      {L"FO3COOP_INI", L"Display:iSize W=" + w + L"|Display:iSize H=" + hgt + L"|Display:bFull Screen=0|General:bAlwaysActive=1"},
  };
  fs::path dir = files::widen(settings.buildDir), exe = dir / "fo3coop.exe";
  fs::path log = files::coopDir() / "logs" / ("plugin-" + c.name + ".log");
  const std::wstring name = files::widen(c.name), color = files::widen(hexColor(c));
  std::wstring args = c.host ? L"host --local-only --dev-multi --port " + std::to_wstring(settings.port) + L" --name " + name + L" --color " + color
                             : L"join --dev-multi --server 127.0.0.1:" + std::to_wstring(settings.port) + L" --name " + name + L" --color " + color;
  if (mock) {
    dir = exeDir_;
    exe = dir / "devkit-mock-game.exe";
    log = data_ / ("mock-" + c.name + ".log");
    args.clear();
    env.push_back({L"FO3COOP_MOCK_LOG", log.wstring()});
  } else if (c.host) {
    logs.follow("server", files::coopDir() / "logs" / "server.log");
  }
  logs.follow(c.name, log);
  i.forget();
  const std::string source = c.name + " launcher";
  i.process = dk::launch(exe.wstring(), args, dir.wstring(), env, [this, source](std::string l) { logs.add(source, l); }, &i.processId);
  i.pipe.open(c.name);
  if (!i.process) toast(c.name + " did not start", true);
  return i.process != nullptr;
}

void App::stopAll() {
  pending_.clear();
  steps_.clear();
  input.release(instances);
  // The host last, so its guests do not log a lost connection.
  for (auto& i : instances) {
    if (auto it = std::find_if(recorders_.begin(), recorders_.end(), [&](auto& r) { return r.first == i.get(); }); it != recorders_.end()) it->second->stop();
    i->askStop();
  }
}

void App::update() {
  const ULONGLONG now = GetTickCount64();
  finishDoctor();
  if (installed_ && !pending_.empty() && now >= nextLaunch_) {
    Instance* i = pending_.front();
    pending_.pop_front();
    if (start(*i)) nextLaunch_ = now + (mock || i->config.bot ? 300 : 3000);  // the server and the first window come up
  }
  for (auto& i : instances) {
    const bool was = i->running();
    i->update(mock);
    if (was && !i->running()) {
      input.onDeviceRemoved(i.get());
      std::erase_if(recorders_, [&](auto& r) { return r.first == i.get(); });
      logs.add("devkit", i->config.name + " closed");
      if (!i->config.bot) i->pipe.open(i->config.name);
    } else if (!was && i->live() && !i->stat("pid").empty()) {
      i->gamePid = std::strtoul(i->stat("pid").c_str(), nullptr, 10);  // left running by an earlier DevKit
      session_ = true;
    }
  }
  input.frame(instances);
  logs.poll();
  if (session_ && pending_.empty() && !doctor_ && !anyRunning()) {
    session_ = false;
    if (logs.total) saveLogs();
  }

  while (!steps_.empty() && now >= stepsWait_) {
    const ScenarioStep step = steps_.front();
    steps_.pop_front();
    using T = ScenarioStep::Target;
    if (step.target == T::Wait) stepsWait_ = now + static_cast<ULONGLONG>(step.seconds * 1000);
    else
      for (auto& i : instances)
        if (i->live() && (step.target == T::All || (step.target == T::Host) == i->config.host)) console(i.get(), step.command);
  }

  {
    std::lock_guard lock(toastMutex_);
    for (auto& t : newToasts_) toasts.push_back(t);
    newToasts_.clear();
  }
  while (!toasts.empty() && toasts.front().until < now) toasts.pop_front();
}

// ── Commands ────────────────────────────────────────────────────────────────────────────────────

void App::console(Instance* to, const std::string& line) {
  for (auto& i : instances) {
    if ((to && to != i.get()) || !i->live()) continue;
    const std::string name = i->config.name;
    logs.add("console", name + "> " + line);
    i->pipe.send("console " + line, [this, name](bool ok, const std::string& why) {
      if (!ok) logs.add("console", name + ": " + why, 'E');
    });
  }
}

void App::runScenario(const Scenario& s) {
  steps_.assign(s.steps.begin(), s.steps.end());
  stepsWait_ = 0;
  logs.add("devkit", "scenario: " + s.name);
}

void App::reloadScenarios() {
  const fs::path mine = data_ / "scenarios.txt";
  std::error_code ec;
  std::vector<std::string> problems;
  scenarios = loadScenarios(fs::exists(mine, ec) ? mine : exeDir_ / "devkit-scenarios.txt", problems);
  for (const auto& p : problems) logs.add("devkit", p, 'W');
}

void App::editScenarios() {
  const fs::path mine = data_ / "scenarios.txt";
  std::error_code ec;
  if (!fs::exists(mine, ec)) fs::copy_file(exeDir_ / "devkit-scenarios.txt", mine, ec);
  ShellExecuteW(nullptr, L"open", L"notepad.exe", (L"\"" + mine.wstring() + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
}

void App::setPad(Instance* i) {
  i->configured = false;  // sends the pad again
  if (input.playing()) input.release(instances);
}

void App::setMuted(Instance* i, bool muted) {
  if (!i->gamePid || !muteProcess(i->gamePid, muted)) return toast(i->config.name + " has no sound yet", true);
  i->muted = muted;
}

// ── Captures ────────────────────────────────────────────────────────────────────────────────────

fs::path App::newFile(const Instance& i, const char* extension) const {
  std::error_code ec;
  fs::create_directories(capturesDir(), ec);
  const std::string base = timestamp() + "_" + i.config.name;
  fs::path file = capturesDir() / (base + extension);
  for (int n = 2; fs::exists(file, ec); ++n) file = capturesDir() / (base + "_" + std::to_string(n) + extension);
  return file;
}

void App::shot(Instance* only) {
  for (auto& p : instances) {
    Instance* i = p.get();
    if ((only && only != i) || !i->live()) continue;
    if (recording(i)) {
      toast(i->config.name + " is recording: stop it to take a screenshot", true);
      continue;
    }
    const fs::path file = newFile(*i, ".png");
    i->pipe.send("capture shot " + std::to_string(settings.captureHeight), [this, file](bool ok, const std::string& reply) {
      if (!ok) return toast("Screenshot failed: " + reply, true);
      saveShot(reply, file, [this](bool good, const std::string& text) { toast(text, !good); });
    });
  }
}

const Recorder* App::recorder(const Instance* i) const {
  for (auto& r : recorders_)
    if (r.first == i && r.second->active()) return r.second.get();
  return nullptr;
}

bool App::recording(const Instance* i) const { return recorder(i) != nullptr; }

void App::toggleRecord(Instance* i) {
  for (auto& r : recorders_) {
    if (r.first != i || !r.second->active()) continue;
    r.second->stop();
    i->pipe.send("capture stop");
    return;
  }
  if (!i->live()) return;
  const fs::path file = newFile(*i, ".mp4");
  i->pipe.send("capture start " + std::to_string(settings.captureHeight) + " " + std::to_string(settings.fps), [this, i, file](bool ok, const std::string& reply) {
    if (!ok) return toast("Recording failed: " + reply, true);
    std::erase_if(recorders_, [&](auto& r) { return r.first == i; });
    recorders_.emplace_back(i, std::make_unique<Recorder>());
    recorders_.back().second->start(reply, file, settings.fps, settings.megabits, settings.audio ? i->gamePid : 0,
                                    [this](bool good, const std::string& text) { toast(text, !good); });
  });
}

void App::saveLogs() {
  const fs::path dir = sessionsDir() / timestamp();
  if (logs.save(dir)) toast("Logs saved: " + dir.filename().string());
  else toast("Could not save the logs", true);
}

void App::toast(const std::string& text, bool error) {
  logs.add("devkit", text, error ? 'E' : ' ');
  std::lock_guard lock(toastMutex_);
  newToasts_.push_back({text, error, GetTickCount64() + (error ? 8000 : 4500)});
}

}  // namespace dk
