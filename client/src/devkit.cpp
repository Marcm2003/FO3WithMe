#include "devkit.h"

#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <dinput.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>

#include "dev_multi.h"
#include "devkit_capture.h"
#include "fo3coop/log.h"
#include "game.h"

namespace devkit {
namespace {

// ── Pipe ────────────────────────────────────────────────────────────────────────────────────────

std::atomic<bool> gActive{false};
std::mutex gMutex;
std::deque<std::string> gIn;   // lines from the DevKit
std::deque<std::string> gOut;  // answers, written by the pipe thread
RunScriptLineFn gRunScriptLine = nullptr;
StatusFn gStatus;
QuitFn gQuit = nullptr;
std::string gInstance;
int gFps = 0;
WNDPROC gWndProc = nullptr;

void pipeThread(std::string name) {
  const std::string path = "\\\\.\\pipe\\fo3withme-devkit-" + name;
  for (;;) {
    HANDLE pipe = CreateNamedPipeA(path.c_str(), PIPE_ACCESS_DUPLEX, PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
                                   1, 64 * 1024, 64 * 1024, 0, nullptr);
    if (pipe == INVALID_HANDLE_VALUE) {
      LOG_ERROR("devkit: cannot create %s (error %lu)", path.c_str(), GetLastError());
      return;
    }
    const bool connected = ConnectNamedPipe(pipe, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED;
    if (connected) LOG_INFO("devkit: connected on %s", path.c_str());
    std::string pending;
    while (connected) {
      // One synchronous handle, two directions: peek before reading so a write never waits
      // behind a blocking ReadFile.
      DWORD avail = 0;
      if (!PeekNamedPipe(pipe, nullptr, 0, nullptr, &avail, nullptr)) break;
      if (avail) {
        char buf[4096];
        DWORD got = 0;
        if (!ReadFile(pipe, buf, avail < sizeof buf ? avail : sizeof buf, &got, nullptr)) break;
        pending.append(buf, got);
        for (size_t nl; (nl = pending.find('\n')) != std::string::npos; pending.erase(0, nl + 1)) {
          std::string line = pending.substr(0, nl);
          if (!line.empty() && line.back() == '\r') line.pop_back();
          if (line.empty()) continue;
          std::lock_guard lock(gMutex);
          if (gIn.size() < 1024) gIn.push_back(std::move(line));
        }
      }
      std::deque<std::string> out;
      {
        std::lock_guard lock(gMutex);
        out.swap(gOut);
      }
      bool ok = true;
      for (const auto& line : out) {
        DWORD wrote = 0;
        if (!WriteFile(pipe, line.data(), static_cast<DWORD>(line.size()), &wrote, nullptr)) { ok = false; break; }
      }
      if (!ok) break;
      if (!avail && out.empty()) Sleep(5);
    }
    LOG_INFO("devkit: %s closed", path.c_str());
    DisconnectNamedPipe(pipe);
    CloseHandle(pipe);
  }
}

void answer(const std::string& id, bool ok, const std::string& payload) {
  std::string line = id + (ok ? " ok" : " err");
  if (!payload.empty()) line += " " + payload;
  line += "\n";
  std::lock_guard lock(gMutex);
  if (gOut.size() < 1024) gOut.push_back(std::move(line));
}

// ── DirectInput ─────────────────────────────────────────────────────────────────────────────────

using DirectInput8Create_t = HRESULT(WINAPI*)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN);
using CreateDevice_t = HRESULT(STDMETHODCALLTYPE*)(IDirectInput8A*, REFGUID, LPDIRECTINPUTDEVICE8A*, LPUNKNOWN);
using GetDeviceState_t = HRESULT(STDMETHODCALLTYPE*)(IDirectInputDevice8A*, DWORD, LPVOID);
using GetDeviceData_t = HRESULT(STDMETHODCALLTYPE*)(IDirectInputDevice8A*, DWORD, LPDIDEVICEOBJECTDATA, LPDWORD, DWORD);
using SetCooperativeLevel_t = HRESULT(STDMETHODCALLTYPE*)(IDirectInputDevice8A*, HWND, DWORD);

DirectInput8Create_t gDirectInput8Create = nullptr;
CreateDevice_t gCreateDevice = nullptr;
GetDeviceState_t gGetDeviceState = nullptr;
GetDeviceData_t gGetDeviceData = nullptr;
SetCooperativeLevel_t gSetCooperativeLevel = nullptr;

IDirectInputDevice8A* gKeyboard = nullptr;
IDirectInputDevice8A* gMouse = nullptr;
bool gKbmOn = false;  // the DevKit turns it on for the window being played
bool gInjected = false;
uint8_t gKeys[256] = {};       // injected, DIK_* indexed, 0x80 = down
uint8_t gKeysSent[256] = {};   // what GetDeviceData last reported
int32_t gMouseDx = 0, gMouseDy = 0, gWheel = 0;
uint8_t gButtons = 0, gButtonsSent = 0;
DWORD gSequence = 0;

// vtable slots: IDirectInput8A 3 CreateDevice; IDirectInputDevice8A 9 GetDeviceState,
// 10 GetDeviceData, 13 SetCooperativeLevel.
void* swapVtable(void* object, int slot, void* hook) {
  void** vtbl = *reinterpret_cast<void***>(object);
  if (vtbl[slot] == hook) return nullptr;
  DWORD old = 0;
  if (!VirtualProtect(&vtbl[slot], sizeof(void*), PAGE_READWRITE, &old)) return nullptr;
  void* previous = vtbl[slot];
  vtbl[slot] = hook;
  VirtualProtect(&vtbl[slot], sizeof(void*), old, &old);
  return previous;
}

HRESULT STDMETHODCALLTYPE hookSetCooperativeLevel(IDirectInputDevice8A* self, HWND hwnd, DWORD flags) {
  if (self == gKeyboard || self == gMouse) {
    // Inside the DevKit the game window is a child and never the foreground window: read the
    // devices in the background and let the DevKit gate them.
    LOG_INFO("devkit: %s cooperative level %08lX -> background, non-exclusive", self == gKeyboard ? "keyboard" : "mouse", flags);
    flags = DISCL_BACKGROUND | DISCL_NONEXCLUSIVE;
    // The game passes GetActiveWindow(), which is null while another window is in front.
    if (!hwnd) hwnd = static_cast<HWND>(gameWindow());
  }
  return gSetCooperativeLevel(self, hwnd, flags);
}

void fillMouseState(DWORD cb, void* data) {
  std::memset(data, 0, cb);
  if (cb < sizeof(DIMOUSESTATE)) return;
  auto* m = static_cast<DIMOUSESTATE*>(data);
  m->lX = gMouseDx;
  m->lY = gMouseDy;
  m->lZ = gWheel;
  const int buttons = cb >= sizeof(DIMOUSESTATE2) ? 8 : 4;
  auto* rgb = cb >= sizeof(DIMOUSESTATE2) ? static_cast<DIMOUSESTATE2*>(data)->rgbButtons : m->rgbButtons;
  for (int i = 0; i < buttons; ++i) rgb[i] = (gButtons >> i) & 1 ? 0x80 : 0;
  gMouseDx = gMouseDy = gWheel = 0;
}

HRESULT STDMETHODCALLTYPE hookGetDeviceState(IDirectInputDevice8A* self, DWORD cb, LPVOID data) {
  const HRESULT hr = gGetDeviceState(self, cb, data);
  if (self != gKeyboard && self != gMouse) return hr;
  if (gInjected) {
    if (self == gKeyboard) {
      std::memset(data, 0, cb);
      std::memcpy(data, gKeys, cb < sizeof gKeys ? cb : sizeof gKeys);
    } else {
      fillMouseState(cb, data);
    }
    return DI_OK;
  }
  if (!gKbmOn && data) std::memset(data, 0, cb);
  return hr;
}

// Buffered reads: report the injected state as the changes since the last read.
DWORD synthesize(IDirectInputDevice8A* self, DWORD stride, LPDIDEVICEOBJECTDATA out, DWORD room) {
  DWORD n = 0;
  auto put = [&](DWORD ofs, DWORD value) {
    if (n >= room) return;
    auto* d = reinterpret_cast<DIDEVICEOBJECTDATA*>(reinterpret_cast<uint8_t*>(out) + n * stride);
    std::memset(d, 0, stride);
    d->dwOfs = ofs;
    d->dwData = value;
    d->dwTimeStamp = GetTickCount();
    d->dwSequence = ++gSequence;
    ++n;
  };
  if (self == gKeyboard) {
    for (DWORD k = 0; k < 256 && n < room; ++k) {
      if (gKeys[k] == gKeysSent[k]) continue;
      put(k, gKeys[k]);
      gKeysSent[k] = gKeys[k];
    }
  } else {
    if (gMouseDx) put(DIMOFS_X, static_cast<DWORD>(gMouseDx));
    if (gMouseDy) put(DIMOFS_Y, static_cast<DWORD>(gMouseDy));
    if (gWheel) put(DIMOFS_Z, static_cast<DWORD>(gWheel));
    gMouseDx = gMouseDy = gWheel = 0;
    for (int i = 0; i < 8; ++i) {
      const uint8_t bit = static_cast<uint8_t>(1u << i);
      if ((gButtons & bit) == (gButtonsSent & bit)) continue;
      put(DIMOFS_BUTTON0 + i, gButtons & bit ? 0x80 : 0);
      gButtonsSent = static_cast<uint8_t>((gButtonsSent & ~bit) | (gButtons & bit));
    }
  }
  return n;
}

HRESULT STDMETHODCALLTYPE hookGetDeviceData(IDirectInputDevice8A* self, DWORD stride, LPDIDEVICEOBJECTDATA data, LPDWORD inOut,
                                            DWORD flags) {
  const DWORD room = inOut ? *inOut : 0;
  const HRESULT hr = gGetDeviceData(self, stride, data, inOut, flags);
  if ((self != gKeyboard && self != gMouse) || !inOut) return hr;
  if (gInjected) {
    *inOut = data && !(flags & DIGDD_PEEK) ? synthesize(self, stride, data, room) : 0;
    return DI_OK;
  }
  if (!gKbmOn) *inOut = 0;
  return hr;
}

HRESULT STDMETHODCALLTYPE hookCreateDevice(IDirectInput8A* self, REFGUID guid, LPDIRECTINPUTDEVICE8A* out, LPUNKNOWN outer) {
  const HRESULT hr = gCreateDevice(self, guid, out, outer);
  if (FAILED(hr) || !out || !*out) return hr;
  const bool keyboard = IsEqualGUID(guid, GUID_SysKeyboard) != 0;
  const bool mouse = IsEqualGUID(guid, GUID_SysMouse) != 0;
  if (!keyboard && !mouse) return hr;
  (keyboard ? gKeyboard : gMouse) = *out;
  // Keyboard and mouse share one implementation (and vtable) in dinput8: hook each slot once.
  if (void* p = swapVtable(*out, 9, reinterpret_cast<void*>(&hookGetDeviceState)); p && !gGetDeviceState)
    gGetDeviceState = reinterpret_cast<GetDeviceState_t>(p);
  if (void* p = swapVtable(*out, 10, reinterpret_cast<void*>(&hookGetDeviceData)); p && !gGetDeviceData)
    gGetDeviceData = reinterpret_cast<GetDeviceData_t>(p);
  if (void* p = swapVtable(*out, 13, reinterpret_cast<void*>(&hookSetCooperativeLevel)); p && !gSetCooperativeLevel)
    gSetCooperativeLevel = reinterpret_cast<SetCooperativeLevel_t>(p);
  LOG_INFO("devkit: %s device %p hooked", keyboard ? "keyboard" : "mouse", static_cast<void*>(*out));
  return hr;
}

HRESULT WINAPI hookDirectInput8Create(HINSTANCE inst, DWORD version, REFIID riid, LPVOID* out, LPUNKNOWN outer) {
  const HRESULT hr = gDirectInput8Create(inst, version, riid, out, outer);
  if (SUCCEEDED(hr) && out && *out) {
    if (void* p = swapVtable(*out, 3, reinterpret_cast<void*>(&hookCreateDevice)); p && !gCreateDevice)
      gCreateDevice = reinterpret_cast<CreateDevice_t>(p);
    LOG_INFO("devkit: DirectInput created, devices will be gated");
  }
  return hr;
}

// ── Commands ────────────────────────────────────────────────────────────────────────────────────

struct FindWindowCtx {
  DWORD pid;
  HWND found;
};

BOOL CALLBACK findGameWindow(HWND hwnd, LPARAM lp) {
  auto* ctx = reinterpret_cast<FindWindowCtx*>(lp);
  DWORD pid = 0;
  GetWindowThreadProcessId(hwnd, &pid);
  if (pid != ctx->pid) return TRUE;
  char cls[32] = {};
  GetClassNameA(hwnd, cls, sizeof cls);
  if (std::strcmp(cls, "Fallout3") != 0) return TRUE;
  ctx->found = hwnd;
  return FALSE;
}

// Losing the focus opens the pause menu and lets go of the mouse (window procedure 0x006E5130,
// WM_ACTIVATE): inside the DevKit the game is never in front, so it is not told.
LRESULT CALLBACK devkitWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_GETMINMAXINFO) {
    const LRESULT r = CallWindowProcA(gWndProc, hwnd, msg, wp, lp);
    reinterpret_cast<MINMAXINFO*>(lp)->ptMaxTrackSize = {16000, 16000};
    return r;
  }
  if (msg == WM_ACTIVATE && LOWORD(wp) == WA_INACTIVE) return DefWindowProcA(hwnd, msg, wp, lp);
  return CallWindowProcA(gWndProc, hwnd, msg, wp, lp);
}

using RegisterClassA_t = ATOM(WINAPI*)(const WNDCLASSA*);
RegisterClassA_t gRegisterClassA = nullptr;

ATOM WINAPI hookRegisterClassA(const WNDCLASSA* wc) {
  if (gWndProc || !wc || reinterpret_cast<uintptr_t>(wc->lpszClassName) <= 0xFFFF || std::strcmp(wc->lpszClassName, "Fallout3") != 0) return gRegisterClassA(wc);
  WNDCLASSA ours = *wc;
  gWndProc = wc->lpfnWndProc;
  ours.lpfnWndProc = &devkitWndProc;
  LOG_INFO("devkit: window class taken, any window size allowed");
  return gRegisterClassA(&ours);
}

bool parseHexKeys(const std::string& hex, uint8_t keys[256]) {
  if (hex.size() != 64) return false;
  for (int i = 0; i < 32; ++i) {
    const unsigned byte = static_cast<unsigned>(std::strtoul(hex.substr(i * 2, 2).c_str(), nullptr, 16));
    for (int b = 0; b < 8; ++b) keys[i * 8 + b] = (byte >> b) & 1 ? 0x80 : 0;
  }
  return true;
}

void run(const std::string& line) {
  const size_t a = line.find(' ');
  const std::string id = line.substr(0, a);
  const std::string rest = a == std::string::npos ? "" : line.substr(a + 1);
  const size_t b = rest.find(' ');
  const std::string verb = rest.substr(0, b);
  const std::string args = b == std::string::npos ? "" : rest.substr(b + 1);

  if (verb == "ping") {
    answer(id, true, "pong " + std::to_string(GetCurrentProcessId()));
  } else if (verb == "status") {
    char head[96];
    std::snprintf(head, sizeof head, "pid=%lu hwnd=%p fps=%d kbm=%d injected=%d", GetCurrentProcessId(), gameWindow(), gFps, gKbmOn ? 1 : 0,
                  gInjected ? 1 : 0);
    answer(id, true, std::string(head) + (gStatus ? " " + gStatus() : ""));
  } else if (verb == "quit") {
    LOG_INFO("devkit: quit");
    gQuit();
  } else if (verb == "console") {
    if (!gRunScriptLine) return answer(id, false, "no console here");
    if (args.empty()) return answer(id, false, "empty command");
    LOG_INFO("devkit: console %s", args.c_str());
    const bool ok = gRunScriptLine(args.c_str());
    answer(id, ok, ok ? "" : "the game could not run it");
  } else if (verb == "notify") {
    game::notify(args.c_str(), 4.0f);
    answer(id, true, "");
  } else if (verb == "input") {
    if (args == "kbm on" || args == "kbm off") {
      setKeyboardMouse(args == "kbm on");
      answer(id, true, "");
    } else if (args == "injected on" || args == "injected off") {
      setInjected(args == "injected on");
      answer(id, true, "");
    } else if (args.rfind("pad ", 0) == 0) {
      const int pad = std::atoi(args.c_str() + 4);
      answer(id, game::routeGamepad(pad), "");
    } else {
      answer(id, false, "input kbm on|off, input injected on|off, input pad <n|-1>");
    }
  } else if (verb == "capture") {
    int height = 0, fps = 0;
    std::string reply;
    if (args == "stop") {
      capture::stop(capture::Use::Capture);
      answer(id, true, "");
    } else if (std::sscanf(args.c_str(), "shot %d", &height) == 1) {
      const bool ok = capture::start(capture::Use::Capture, game::getD3D9Device(), gInstance, height, 0, true, reply);
      answer(id, ok, reply);
    } else if (std::sscanf(args.c_str(), "start %d %d", &height, &fps) == 2) {
      const bool ok = capture::start(capture::Use::Capture, game::getD3D9Device(), gInstance, height, fps, false, reply);
      answer(id, ok, reply);
    } else {
      answer(id, false, "capture shot <height>, capture start <height> <fps>, capture stop");
    }
  } else if (verb == "view") {
    int height = 0, fps = 0;
    std::string reply;
    if (args == "stop") {
      capture::stop(capture::Use::View);
      answer(id, true, "");
    } else if (std::sscanf(args.c_str(), "%d %d", &height, &fps) == 2) {
      const bool ok = capture::start(capture::Use::View, game::getD3D9Device(), gInstance, height, fps, false, reply);
      answer(id, ok, reply);
    } else {
      answer(id, false, "view <height> <fps>, view stop");
    }
  } else if (verb == "keys") {
    uint8_t keys[256];
    if (!parseHexKeys(args, keys)) return answer(id, false, "keys wants 64 hex digits");
    injectKeys(keys);
    answer(id, true, "");
  } else if (verb == "mouse") {
    long dx = 0, dy = 0, wheel = 0;
    unsigned buttons = 0;
    if (std::sscanf(args.c_str(), "%ld %ld %ld %u", &dx, &dy, &wheel, &buttons) != 4) return answer(id, false, "mouse dx dy wheel buttons");
    injectMouse(dx, dy, wheel, static_cast<uint8_t>(buttons));
    answer(id, true, "");
  } else {
    answer(id, false, "unknown verb " + verb);
  }
}

}  // namespace

bool start(const std::string& instance, RunScriptLineFn runScriptLine, StatusFn status, QuitFn quit) {
  if (gActive.exchange(true)) return true;
  std::string name = instance;
  for (auto& ch : name)
    if (!isalnum(static_cast<unsigned char>(ch))) ch = '_';
  gInstance = name;
  gRunScriptLine = runScriptLine;
  gStatus = std::move(status);
  gQuit = quit;
  std::thread(pipeThread, name).detach();
  LOG_INFO("devkit: bridge for instance %s (console %s)", name.c_str(), runScriptLine ? "ready" : "unavailable");
  return true;
}

bool active() { return gActive; }

void frame(bool drawn) {
  if (!gActive) return;
  static DWORD second = GetTickCount();
  static int count = 0;
  if (drawn) ++count;
  if (const DWORD now = GetTickCount(); now - second >= 1000) {
    gFps = static_cast<int>(count * 1000 / (now - second));
    count = 0;
    second = now;
  }
  if (!gWndProc) {
    if (HWND hwnd = static_cast<HWND>(gameWindow()))
      gWndProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrA(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&devkitWndProc)));
  }
  std::deque<std::string> in;
  {
    std::lock_guard lock(gMutex);
    in.swap(gIn);
  }
  for (const auto& line : in) {
    try {
      run(line);
    } catch (...) {
      LOG_ERROR("devkit: command failed: %s", line.c_str());
    }
  }
}

void* gameWindow() {
  static HWND cached = nullptr;
  if (cached && IsWindow(cached)) return cached;
  FindWindowCtx ctx{GetCurrentProcessId(), nullptr};
  EnumWindows(findGameWindow, reinterpret_cast<LPARAM>(&ctx));
  cached = ctx.found;
  return cached;
}

bool hookDirectInput() {
  if (gDirectInput8Create) return true;
  gDirectInput8Create = reinterpret_cast<DirectInput8Create_t>(
      game::patchImport("DINPUT8.dll", "DirectInput8Create", reinterpret_cast<void*>(&hookDirectInput8Create)));
  return gDirectInput8Create != nullptr;
}

bool hookWindowClass() {
  if (!gRegisterClassA) gRegisterClassA = reinterpret_cast<RegisterClassA_t>(game::patchImport("USER32.dll", "RegisterClassA", reinterpret_cast<void*>(&hookRegisterClassA)));
  return gRegisterClassA != nullptr;
}

void setKeyboardMouse(bool on) {
  if (gKbmOn != on) LOG_INFO("devkit: keyboard and mouse %s", on ? "on" : "off");
  gKbmOn = on;
}

void setInjected(bool on) {
  if (gInjected != on) LOG_INFO("devkit: injected keyboard and mouse %s", on ? "on" : "off");
  gInjected = on;
  if (!on) {
    std::memset(gKeys, 0, sizeof gKeys);
    gMouseDx = gMouseDy = gWheel = 0;
    gButtons = 0;
  }
}

bool driven() { return gActive && gInjected; }
bool keyDown(uint8_t dik) { return (gKeys[dik] & 0x80) != 0; }
bool buttonDown(int button) { return ((gButtons >> button) & 1) != 0; }

void injectKeys(const uint8_t keys[256]) { std::memcpy(gKeys, keys, sizeof gKeys); }

void injectMouse(int32_t dx, int32_t dy, int32_t wheel, uint8_t buttons) {
  gMouseDx += dx;
  gMouseDy += dy;
  gWheel += wheel;
  gButtons = buttons;
}

}  // namespace devkit
