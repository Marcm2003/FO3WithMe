#include "instance.h"

#include <dwmapi.h>
#include <shobjidl.h>
#include <tlhelp32.h>

#include <cstdio>
#include <sstream>

#include "fo3coop/game_files.h"

namespace dk {

std::string safeName(const std::string& name) {
  std::string out;
  for (char c : name)
    if (isalnum(static_cast<unsigned char>(c)) && out.size() < 20) out += c;
  return out;
}

// ── Pipe ────────────────────────────────────────────────────────────────────────────────────────

void Pipe::open(const std::string& name) {
  close();
  stop_ = false;
  thread_ = std::thread([this, path = "\\\\.\\pipe\\fo3withme-devkit-" + name] { run(path); });
}

void Pipe::close() {
  stop_ = true;
  if (thread_.joinable()) thread_.join();
  connected_ = false;
  std::lock_guard lock(mutex_);
  out_.clear();
  in_.clear();
  waiting_.clear();
}

void Pipe::send(const std::string& command, Answer answer) {
  if (!connected_) return;
  std::lock_guard lock(mutex_);
  if (out_.size() > 1 << 20) return;  // the game is not reading (loading): don't pile up
  const unsigned id = nextId_++;
  out_ += std::to_string(id) + " " + command + "\n";
  if (answer) waiting_[id] = std::move(answer);
}

void Pipe::poll() {
  std::deque<std::string> in;
  {
    std::lock_guard lock(mutex_);
    in.swap(in_);
  }
  for (const auto& line : in) {
    std::istringstream s(line);
    unsigned id = 0;
    std::string result, payload;
    s >> id >> result;
    std::getline(s >> std::ws, payload);
    Answer answer;
    {
      std::lock_guard lock(mutex_);
      if (auto it = waiting_.find(id); it != waiting_.end()) {
        answer = std::move(it->second);
        waiting_.erase(it);
      }
    }
    if (answer) answer(result == "ok", payload);
  }
}

void Pipe::run(std::string path) {
  while (!stop_) {
    HANDLE pipe = CreateFileA(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (pipe == INVALID_HANDLE_VALUE) {
      for (int i = 0; i < 10 && !stop_; ++i) Sleep(30);
      continue;
    }
    connected_ = true;
    std::string pending;
    while (!stop_) {
      std::string out;
      {
        std::lock_guard lock(mutex_);
        out.swap(out_);
      }
      DWORD n = 0;
      if (!out.empty() && !WriteFile(pipe, out.data(), static_cast<DWORD>(out.size()), &n, nullptr)) break;
      DWORD avail = 0;
      if (!PeekNamedPipe(pipe, nullptr, 0, nullptr, &avail, nullptr)) break;
      if (avail) {
        char buf[4096];
        if (!ReadFile(pipe, buf, avail < sizeof buf ? avail : sizeof buf, &n, nullptr)) break;
        pending.append(buf, n);
        for (size_t nl; (nl = pending.find('\n')) != std::string::npos; pending.erase(0, nl + 1)) {
          std::lock_guard lock(mutex_);
          in_.push_back(pending.substr(0, nl));
        }
      }
      if (out.empty() && !avail) Sleep(1);
    }
    connected_ = false;
    CloseHandle(pipe);
    std::lock_guard lock(mutex_);
    out_.clear();
    waiting_.clear();
  }
}

// ── Processes ───────────────────────────────────────────────────────────────────────────────────

HANDLE launch(const std::wstring& exe, const std::wstring& args, const std::wstring& dir,
              const std::vector<std::pair<std::wstring, std::wstring>>& env, std::function<void(std::string)> line, DWORD* pid,
              HANDLE* input) {
  std::wstring block;
  wchar_t* current = GetEnvironmentStringsW();
  for (const wchar_t* p = current; *p; p += wcslen(p) + 1) {
    const std::wstring entry = p;
    const std::wstring key = entry.substr(0, entry.find(L'=', 1));
    bool replaced = false;
    for (const auto& [k, v] : env) replaced |= _wcsicmp(k.c_str(), key.c_str()) == 0;
    if (!replaced) block += entry + L'\0';
  }
  FreeEnvironmentStringsW(current);
  for (const auto& [k, v] : env)
    if (!v.empty()) block += k + L"=" + v + L'\0';
  block += L'\0';

  SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
  HANDLE read = nullptr, write = nullptr;
  if (!CreatePipe(&read, &write, &sa, 0)) return nullptr;
  SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);

  HANDLE inherited[2] = {write, nullptr}, feed = nullptr;
  if (input && CreatePipe(&inherited[1], &feed, &sa, 0)) SetHandleInformation(feed, HANDLE_FLAG_INHERIT, 0);

  // Only these are inherited: the output pipe of one launch must not stay open in another.
  SIZE_T size = 0;
  InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
  std::vector<uint8_t> attributes(size);
  STARTUPINFOEXW si{};
  si.StartupInfo.cb = sizeof si;
  si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
  si.StartupInfo.hStdOutput = si.StartupInfo.hStdError = write;
  si.StartupInfo.hStdInput = inherited[1];
  si.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.data());
  InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &size);
  UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited, (inherited[1] ? 2 : 1) * sizeof(HANDLE), nullptr, nullptr);

  PROCESS_INFORMATION pi{};
  std::wstring cmd = L"\"" + exe + L"\" " + args;
  const BOOL ok = CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, TRUE,
                                 CREATE_UNICODE_ENVIRONMENT | CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, block.data(), dir.c_str(),
                                 &si.StartupInfo, &pi);
  DeleteProcThreadAttributeList(si.lpAttributeList);
  CloseHandle(write);
  if (inherited[1]) CloseHandle(inherited[1]);
  if (!ok) {
    if (feed) CloseHandle(feed);
    line("could not start " + fo3coop::files::narrow(exe) + " (error " + std::to_string(GetLastError()) + ")");
    CloseHandle(read);
    return nullptr;
  }
  CloseHandle(pi.hThread);
  if (input) *input = feed;
  if (pid) *pid = pi.dwProcessId;
  std::thread([read, line] {
    std::string pending;
    char buf[1024];
    DWORD n = 0;
    while (ReadFile(read, buf, sizeof buf, &n, nullptr) && n) {
      pending.append(buf, n);
      for (size_t nl; (nl = pending.find('\n')) != std::string::npos; pending.erase(0, nl + 1)) {
        std::string l = pending.substr(0, nl);
        if (!l.empty() && l.back() == '\r') l.pop_back();
        line(l);
      }
    }
    if (!pending.empty()) line(pending);
    CloseHandle(read);
  }).detach();
  return pi.hProcess;
}

namespace {

DWORD parentOf(DWORD pid) {
  DWORD parent = 0;
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  PROCESSENTRY32W e{};
  e.dwSize = sizeof e;
  for (BOOL ok = Process32FirstW(snap, &e); ok; ok = Process32NextW(snap, &e))
    if (e.th32ProcessID == pid) parent = e.th32ParentProcessID;
  CloseHandle(snap);
  return parent;
}

// The game window that belongs to a pid, or to a child of the launcher.
struct Search {
  DWORD gamePid, launcherPid;
  HWND found;
};

BOOL CALLBACK findWindow(HWND hwnd, LPARAM lp) {
  auto* s = reinterpret_cast<Search*>(lp);
  wchar_t cls[32] = {};
  GetClassNameW(hwnd, cls, 32);
  if (wcscmp(cls, L"Fallout3") != 0) return TRUE;
  DWORD pid = 0;
  GetWindowThreadProcessId(hwnd, &pid);
  if (s->gamePid ? pid != s->gamePid : pid != s->launcherPid && parentOf(pid) != s->launcherPid) return TRUE;
  s->found = hwnd;
  return FALSE;
}

bool alive(DWORD pid) {
  HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, pid);
  if (!h) return false;
  const bool yes = WaitForSingleObject(h, 0) == WAIT_TIMEOUT;
  CloseHandle(h);
  return yes;
}

}  // namespace

Instance::~Instance() {
  if (orders) CloseHandle(orders);
  if (process) CloseHandle(process);
}

std::string Instance::stat(const char* key) const {
  const auto it = status.find(key);
  return it == status.end() ? std::string() : it->second;
}

void Instance::order(const std::string& line) {
  if (!orders) return;
  const std::string text = line + "\n";
  DWORD n = 0;
  WriteFile(orders, text.data(), static_cast<DWORD>(text.size()), &n, nullptr);
}

std::string Instance::stateText() const {
  if (!running()) return "Stopped";
  if (stopAskedAt) return "Closing";
  if (config.bot) {
    std::lock_guard lock(report->mutex);
    return report->doing.empty() ? "Starting" : report->doing;
  }
  if (!window) return "Starting";
  if (!live()) return "Loading";
  const ULONGLONG now = GetTickCount64();
  if (lastStatus && now - lastStatus > 4000) return "Busy";
  return "Running";
}

void Instance::forget() {
  if (orders) CloseHandle(orders);
  orders = nullptr;
  report = std::make_shared<BotReport>();
  if (process) CloseHandle(process);
  process = nullptr;
  processId = gamePid = 0;
  window = nullptr;
  parked = poppedOut = muted = configured = driven = false;
  lastAsk = stopAskedAt = lastStatus = 0;
  status.clear();
  pipe.close();
}

void Instance::update(bool) {
  pipe.poll();
  const ULONGLONG now = GetTickCount64();
  if (process && WaitForSingleObject(process, 0) == WAIT_OBJECT_0) return forget();
  if (config.bot) {
    if (stopAskedAt && now - stopAskedAt > 3000) kill();
    return;
  }
  // Minimized, a window is not drawn and its live view freezes: put it back where it lives.
  if (window && IsIconic(window) && now - lastRestore > 200) {
    lastRestore = now;
    ShowWindowAsync(window, SW_SHOWNOACTIVATE);
    parked = false;  // its taskbar button came back
    park();
  }
  if (!process && gamePid && now - lastWindowSearch > 500 && !alive(gamePid)) return forget();

  if (running() && now - lastWindowSearch > 500) {
    lastWindowSearch = now;
    if (window && !IsWindow(window)) window = nullptr, parked = false;
    if (!window) {
      Search s{gamePid, processId, nullptr};
      EnumWindows(findWindow, reinterpret_cast<LPARAM>(&s));
      if (s.found && IsWindowVisible(s.found)) {
        window = s.found;
        GetWindowThreadProcessId(window, &gamePid);
      }
    }
    // The game moves and resizes its window while it starts, so the parking spot is checked.
    if (window && !poppedOut) park();
  }

  if (live()) {
    if (!configured) {
      configured = true;
      driven = false;
      const int pad = config.input >= InputKind::Pad1 && config.input <= InputKind::Pad4 ? static_cast<int>(config.input) - static_cast<int>(InputKind::Pad1) : -1;
      pipe.send("input pad " + std::to_string(pad));
    }
    static constexpr ULONGLONG kEvery = 500;
    if (now - lastAsk > kEvery) {
      lastAsk = now;
      pipe.send("status", [this](bool ok, const std::string& payload) {
        if (!ok) return;
        lastStatus = GetTickCount64();
        status.clear();
        std::istringstream s(payload);
        for (std::string kv; s >> kv;)
          if (const size_t eq = kv.find('='); eq != std::string::npos) status[kv.substr(0, eq)] = kv.substr(eq + 1);
      });
    }
  } else {
    configured = false;
  }
  if (stopAskedAt && now - stopAskedAt > 6000) kill();
}

void Instance::askStop() {
  if (!running() || stopAskedAt) return;
  stopAskedAt = GetTickCount64();
  if (config.bot) order("quit");
  else if (live()) pipe.send("console qqq");  // the game's own quit-to-desktop command
  else kill();
}

void Instance::kill() {
  // The launcher closes its server and exits on its own once the game is gone.
  const DWORD pid = gamePid ? gamePid : processId;
  if (HANDLE h = pid ? OpenProcess(PROCESS_TERMINATE, FALSE, pid) : nullptr) {
    TerminateProcess(h, 1);
    CloseHandle(h);
  }
}

// A parked window has no taskbar button: clicking it there would only minimize it. On a thread of
// its own, because the taskbar can take seconds to answer while a game starts.
static void showInTaskbar(HWND window, bool show) {
  std::thread([window, show] {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ITaskbarList* bar = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&bar)))) {
      bar->HrInit();
      show ? bar->AddTab(window) : bar->DeleteTab(window);
      bar->Release();
    }
    CoUninitialize();
  }).detach();
}

void Instance::park() {
  if (!window) return;
  if (!parked) showInTaskbar(window, false);
  // A line two pixels wide and 60 high stays on the last monitor's right edge: a window with nothing
  // to see is presented at 33 fps, whatever the game does (measured with the mock: 280 fps with the
  // line). Not in the corner itself, which Windows 11 rounds off.
  POINT corner{0, 0};
  EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR, HDC, LPRECT m, LPARAM out) -> BOOL {
    auto* c = reinterpret_cast<POINT*>(out);
    if (m->right > c->x) *c = {m->right, m->bottom};
    return TRUE;
  }, reinterpret_cast<LPARAM>(&corner));
  RECT r{};
  GetWindowRect(window, &r);
  // The frame's left border is an invisible strip: the visible part starts after it.
  RECT visible = r;
  DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &visible, sizeof visible);
  const int x = corner.x - 2 - (visible.left - r.left), y = corner.y - 60 - (visible.top - r.top);
  if (r.left != x || r.top != y) SetWindowPos(window, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
  parked = true;
  poppedOut = false;
}

void Instance::popOut() {
  if (!window) return;
  poppedOut = true;
  parked = false;
  showInTaskbar(window, true);
  SetWindowPos(window, HWND_TOP, 60, 60, 0, 0, SWP_NOSIZE | SWP_ASYNCWINDOWPOS);
}

// ── Injected input ──────────────────────────────────────────────────────────────────────────────

void Instance::setDriven(bool on) {
  if (driven == on || !live()) return;
  driven = on;
  memset(keys, 0, sizeof keys);
  dx = dy = wheel = 0;
  buttons = 0;
  keysDirty = mouseDirty = false;
  // Turning it off also releases every key inside the game.
  pipe.send(on ? "input injected on" : "input injected off");
}

void Instance::flushInput() {
  if (!driven) return;
  if (keysDirty) {
    char hex[65];
    for (int i = 0; i < 32; ++i) {
      unsigned byte = 0;
      for (int b = 0; b < 8; ++b) byte |= (keys[i * 8 + b] ? 1u : 0u) << b;
      snprintf(hex + i * 2, 3, "%02x", byte);
    }
    pipe.send(std::string("keys ") + hex);
  }
  if (mouseDirty)
    pipe.send("mouse " + std::to_string(dx) + " " + std::to_string(dy) + " " + std::to_string(wheel) + " " + std::to_string(buttons));
  dx = dy = wheel = 0;
  keysDirty = mouseDirty = false;
}

}  // namespace dk
