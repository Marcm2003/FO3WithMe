// Stands in for Fallout 3 when developing the DevKit: a "Fallout3" window drawn with Direct3D 9
// at the size the INI override asks for, with the plugin's real pipe, input and capture code.
#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <d3d9.h>
#include <dinput.h>
#include <mmsystem.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "dev_multi.h"
#include "devkit.h"
#include "fo3coop/log.h"

static IDirect3DDevice9* gDevice = nullptr;
static std::string gConsole = "none";
static bool gQuit = false;
static HWND gWindow = nullptr;

namespace game {  // what devkit.cpp wants from the game
void* getD3D9Device() { return gDevice; }
void notify(const char* text, float) { LOG_INFO("notify: %s", text); }
}  // namespace game

static std::string env(const char* name) {
  const char* v = std::getenv(name);
  return v ? v : "";
}

static void tone() {  // something to hear in the clips
  static WAVEFORMATEX f{WAVE_FORMAT_PCM, 1, 44100, 88200, 2, 16, 0};
  static std::vector<int16_t> data(44100);
  for (size_t i = 0; i < data.size(); ++i) data[i] = static_cast<int16_t>(600 * std::sin(i * 6.2831853 * 220 / 44100));
  static WAVEHDR h{};
  HWAVEOUT out;
  if (waveOutOpen(&out, WAVE_MAPPER, &f, 0, 0, 0) != MMSYSERR_NOERROR) return;
  h.lpData = reinterpret_cast<LPSTR>(data.data());
  h.dwBufferLength = static_cast<DWORD>(data.size() * 2);
  h.dwFlags = WHDR_BEGINLOOP | WHDR_ENDLOOP;
  h.dwLoops = 0xFFFFFFFF;
  waveOutPrepareHeader(out, &h, sizeof h);
  waveOutWrite(out, &h, sizeof h);
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE, LPSTR, int) {
  fo3coop::log::open(env("FO3COOP_MOCK_LOG"));
  const std::string name = env("FO3COOP_DEVKIT");
  game::overrideIni(env("FO3COOP_INI"));
  LOG_INFO("mock: DirectInput %s", devkit::hookDirectInput() ? "hooked" : "NOT hooked");
  LOG_INFO("mock: window class %s", devkit::hookWindowClass() ? "hooked" : "NOT hooked");
  const int w = GetPrivateProfileIntA("Display", "iSize W", 1280, ".\\none.ini"), h = GetPrivateProfileIntA("Display", "iSize H", 720, ".\\none.ini");

  WNDCLASSA wc{};
  wc.lpfnWndProc = [](HWND wnd, UINT m, WPARAM a, LPARAM b) -> LRESULT {
    if (m == WM_CLOSE) return gQuit = true, 0;
    return DefWindowProcA(wnd, m, a, b);
  };
  wc.hInstance = inst;
  wc.lpszClassName = "Fallout3";
  RegisterClassA(&wc);
  HWND hwnd = CreateWindowExA(0, "Fallout3", "Fallout3", WS_OVERLAPPEDWINDOW, 100, 100, 1000, 600, nullptr, nullptr, inst, nullptr);
  RECT full{0, 0, w, h};  // a window of the render size, as the game's
  AdjustWindowRect(&full, WS_OVERLAPPEDWINDOW, FALSE);
  SetWindowPos(hwnd, nullptr, 0, 0, full.right - full.left, full.bottom - full.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
  int atX = 0, atY = 0;  // FO3COOP_MOCK_AT=x,y: to measure how Windows treats a window there
  if (sscanf(env("FO3COOP_MOCK_AT").c_str(), "%d,%d", &atX, &atY) == 2) SetWindowPos(hwnd, nullptr, atX, atY, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
  ShowWindow(hwnd, SW_SHOWNOACTIVATE);
  gWindow = hwnd;

  IDirect3D9* d3d = Direct3DCreate9(D3D_SDK_VERSION);
  D3DPRESENT_PARAMETERS pp{};
  pp.Windowed = TRUE;
  pp.BackBufferWidth = w, pp.BackBufferHeight = h;
  pp.BackBufferFormat = D3DFMT_X8R8G8B8;
  pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
  pp.PresentationInterval = env("FO3COOP_MOCK_NOVSYNC").empty() ? D3DPRESENT_INTERVAL_ONE : D3DPRESENT_INTERVAL_IMMEDIATE;
  pp.hDeviceWindow = hwnd;
  if (w >= 3840 && env("FO3COOP_MOCK_PLAIN").empty()) pp.MultiSampleType = D3DMULTISAMPLE_4_SAMPLES;  // the captures must cope with it
  if (!d3d || FAILED(d3d->CreateDevice(0, D3DDEVTYPE_HAL, hwnd, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &gDevice))) return 1;

  IDirectInput8A* di = nullptr;
  IDirectInputDevice8A *keyboard = nullptr, *mouse = nullptr;
  DirectInput8Create(inst, DIRECTINPUT_VERSION, IID_IDirectInput8A, reinterpret_cast<void**>(&di), nullptr);
  di->CreateDevice(GUID_SysKeyboard, &keyboard, nullptr);
  keyboard->SetCooperativeLevel(GetActiveWindow(), DISCL_FOREGROUND | DISCL_EXCLUSIVE);  // as the game does
  keyboard->SetDataFormat(&c_dfDIKeyboard);
  di->CreateDevice(GUID_SysMouse, &mouse, nullptr);
  const HRESULT level = mouse->SetCooperativeLevel(GetActiveWindow(), DISCL_FOREGROUND | DISCL_EXCLUSIVE);
  mouse->SetDataFormat(&c_dfDIMouse2);
  LOG_INFO("mock: mouse cooperative level %08lX", static_cast<unsigned long>(level));
  tone();

  static int keys = 0;
  static long moved = 0;
  devkit::start(name, [](const char* line) { gConsole = line; if (gConsole == "qqq") gQuit = true; return true; }, [&] {
    std::string console = gConsole;
    for (auto& c : console) if (c == ' ') c = '_';
    RECT r{};
    GetClientRect(gWindow, &r);
    return "role=mock phase=Live players=2 cell=00000000 x=0 y=0 z=0 size=" + std::to_string(w) + "x" + std::to_string(h) + " client=" + std::to_string(r.right) + "x" + std::to_string(r.bottom) + " keys=" + std::to_string(keys) +
           " mouse=" + (moved ? "moved" : "still") + " console=" + console;
  });
  const float tint = name.empty() ? 0.f : static_cast<float>((name[0] * 37) % 100) / 100.f;
  DWORD second = GetTickCount();
  int drawn = 0;
  for (int frame = 0; !gQuit; ++frame) {
    if (++drawn, GetTickCount() - second >= 1000) {
      RECT r;
      GetWindowRect(hwnd, &r);
      LOG_INFO("mock: %d fps, window at %ld, %ld", drawn, r.left, r.top);
      drawn = 0;
      second = GetTickCount();
    }
    MSG m;
    while (PeekMessageA(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageA(&m);
    devkit::frame(true);
    uint8_t k[256] = {};
    DIMOUSESTATE2 ms{};
    keyboard->Acquire();
    mouse->Acquire();
    if (SUCCEEDED(keyboard->GetDeviceState(sizeof k, k))) { keys = 0; for (uint8_t v : k) keys += v ? 1 : 0; }
    if (SUCCEEDED(mouse->GetDeviceState(sizeof ms, &ms))) moved += labs(ms.lX) + labs(ms.lY);
    gDevice->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_COLORVALUE(0.10f + tint * 0.15f, 0.16f, 0.25f - tint * 0.15f, 1), 1, 0);
    gDevice->BeginScene();
    // Stripes, and a box that moves with time and the mouse, drawn with Clear.
    for (int i = 0; i < 16; ++i) {
      D3DRECT r{i * w / 16, h * 3 / 4, i * w / 16 + w / 32, h};
      gDevice->Clear(1, &r, D3DCLEAR_TARGET, D3DCOLOR_XRGB(40 + i * 12, 200 - i * 8, 120), 1, 0);
    }
    const int x = (frame * w / 240 + static_cast<int>(moved)) % (w - w / 8);
    D3DRECT box{x, h / 4, x + w / 8, h / 4 + w / 8};
    gDevice->Clear(1, &box, D3DCLEAR_TARGET, keys ? D3DCOLOR_XRGB(255, 120, 90) : D3DCOLOR_XRGB(240, 200, 90), 1, 0);
    gDevice->EndScene();
    gDevice->Present(nullptr, nullptr, nullptr, nullptr);
  }
  return 0;
}
