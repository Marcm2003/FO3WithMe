// FO3WithMe DevKit. Options:
//   --mock            test windows (devkit-mock-game.exe) instead of Fallout 3
//   --selftest <dir>  mock session that checks itself: report.txt, ui.png, captures; exit code 0 = good
#include <d3d11.h>
#include <shellapi.h>
#include <windowsx.h>

#include <cstdio>
#include <fstream>
#include <functional>

#include "app.h"
#include "fo3coop/game_files.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"
#include "ui.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace {

ID3D11Device* gDevice = nullptr;
ID3D11DeviceContext* gContext = nullptr;
IDXGISwapChain* gSwap = nullptr;
ID3D11RenderTargetView* gTarget = nullptr;
dk::App* gApp = nullptr;
dk::Ui* gUi = nullptr;
bool gHidden = false;
float gNewScale = 0;

void createTarget() {
  ID3D11Texture2D* back = nullptr;
  if (SUCCEEDED(gSwap->GetBuffer(0, IID_PPV_ARGS(&back)))) {
    gDevice->CreateRenderTargetView(back, nullptr, &gTarget);
    back->Release();
  }
}

bool createDevice(HWND hwnd) {
  DXGI_SWAP_CHAIN_DESC d{};
  d.BufferCount = 2;
  d.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
  d.OutputWindow = hwnd;
  d.SampleDesc.Count = 1;
  d.Windowed = TRUE;
  d.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;  // DWM thumbnails are composed over this kind of window
  for (D3D_DRIVER_TYPE type : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP})
    if (SUCCEEDED(D3D11CreateDeviceAndSwapChain(nullptr, type, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &d, &gSwap, &gDevice, nullptr, &gContext))) {
      createTarget();
      return true;
    }
  return false;
}

// While playing, the cursor stays hidden in the middle of the DevKit and no key reaches it.
void holdMouse(HWND hwnd, bool hold) {
  static bool held = false;
  if (hold) {
    RECT r;
    GetClientRect(hwnd, &r);
    POINT c{r.right / 2, r.bottom / 2};
    ClientToScreen(hwnd, &c);
    const RECT clip{c.x, c.y, c.x + 1, c.y + 1};
    ClipCursor(&clip);
  }
  if (hold == held) return;
  held = hold;
  if (!hold) ClipCursor(nullptr);
  ShowCursor(!hold);
}

LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  const bool playing = gApp && gApp->input.playing();
  if (msg == WM_INPUT && gApp) {
    gApp->input.onRawInput(gApp->instances, reinterpret_cast<HRAWINPUT>(lp));
    return DefWindowProcW(hwnd, msg, wp, lp);
  }
  if (msg == WM_INPUT_DEVICE_CHANGE && gApp) gApp->input.refreshDevices();
  if (gApp && (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) && wp == VK_CONTROL && (HIWORD(lp) & KF_EXTENDED) && playing) {
    gApp->input.release(gApp->instances);
    return 0;
  }
  if (playing) {
    if (msg == WM_ACTIVATE && LOWORD(wp) == WA_INACTIVE) gApp->input.release(gApp->instances);
    if (msg == WM_CHAR) {  // text boxes inside the game
      if (dk::Instance* i = gApp->input.focus(); i && i->window) PostMessageW(i->window, msg, wp, lp);
      return 0;
    }
    if (msg == WM_SETCURSOR) return SetCursor(nullptr), TRUE;
    if (msg >= WM_KEYFIRST && msg <= WM_KEYLAST && !(msg == WM_SYSKEYDOWN && (wp == VK_F4 || wp == VK_TAB))) return 0;
    if (msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST) return 0;
  } else {
    if (gApp && msg == WM_KEYDOWN && wp >= '1' && wp <= '8' && GetKeyState(VK_CONTROL) < 0) {
      const size_t n = wp - '1';
      if (n < gApp->instances.size()) {
        dk::Instance* i = gApp->instances[n].get();
        gApp->selected = i;
        if (i->live() && i->config.input == dk::InputKind::KeyboardMouse) gApp->input.play(gApp->instances, i);
      }
      return 0;
    }
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp)) return 1;
  }
  switch (msg) {
    case WM_SIZE:
      gHidden = wp == SIZE_MINIMIZED;
      if (gDevice && !gHidden) {
        if (gTarget) gTarget->Release();
        gTarget = nullptr;
        gSwap->ResizeBuffers(0, LOWORD(lp), HIWORD(lp), DXGI_FORMAT_UNKNOWN, 0);
        createTarget();
      }
      return 0;
    case WM_GETMINMAXINFO:
      reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize = {1100, 700};
      return 0;
    case WM_DPICHANGED: {
      const RECT* r = reinterpret_cast<const RECT*>(lp);
      SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
      gNewScale = static_cast<float>(HIWORD(wp)) / 96.0f;
      return 0;
    }
    case WM_SYSCOMMAND:
      if ((wp & 0xFFF0) == SC_KEYMENU) return 0;
      break;
    case WM_CLOSE:
      if (gApp && gUi && gApp->anyRunning()) gUi->wantsClose = true;
      else PostQuitMessage(0);
      return 0;
    case WM_DESTROY:
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

// What is on the screen where the DevKit is, live views included.
bool screenshotOfScreen(HWND hwnd, const std::filesystem::path& file) {
  RECT r;
  GetClientRect(hwnd, &r);
  POINT p{0, 0};
  ClientToScreen(hwnd, &p);
  HDC screen = GetDC(nullptr), mem = CreateCompatibleDC(screen);
  BITMAPINFO bi{};
  bi.bmiHeader = {sizeof bi.bmiHeader, r.right, -r.bottom, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
  void* bits = nullptr;
  HBITMAP bmp = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  HGDIOBJ old = SelectObject(mem, bmp);
  BitBlt(mem, 0, 0, r.right, r.bottom, screen, p.x, p.y, SRCCOPY);
  GdiFlush();
  const bool ok = dk::savePng(file, static_cast<const uint8_t*>(bits), r.right, r.bottom, r.right * 4);
  SelectObject(mem, old);
  DeleteObject(bmp);
  DeleteDC(mem);
  ReleaseDC(nullptr, screen);
  return ok;
}

// A mock session driven by the clock, without touching the real keyboard or mouse.
class SelfTest {
 public:
  SelfTest(dk::App& app, std::filesystem::path dir) : app_(app), dir_(std::move(dir)), report_(dir_ / "report.txt") {
    app_.instances[0]->config.width = 3840, app_.instances[0]->config.height = 2160;
    app_.settings.captureHeight = 0;
    app_.settings.fps = 30;
    SetWindowPos(app_.hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    auto& a = *app_.instances[0];
    auto& b = *app_.instances[1];
    wait("both mocks start and answer", 15000, [&] { return a.live() && b.live() && !a.status.empty() && !b.status.empty() && a.window && b.window; }, [&] { app_.launch(); });
    wait("window parked on the screen's edge", 3000, [&] { RECT r; GetWindowRect(a.window, &r); return !MonitorFromPoint({r.left + 20, r.top + 20}, MONITOR_DEFAULTTONULL); });
    wait("INI override gives 4K", 3000, [&] { return a.stat("size") == "3840x2160"; });
    wait("W key and mouse reach only the first", 3000, [&] { return a.stat("keys") == "1" && a.stat("mouse") == "moved" && b.stat("keys") == "0"; }, [&] {
      a.setDriven(true);
      a.keys[0x11] = 1, a.keysDirty = true;
      a.dx = 25, a.mouseDirty = true;
      a.flushInput();
    });
    wait("keys are released afterwards", 3000, [&] { return a.stat("keys") == "0"; }, [&] { a.setDriven(false); });
    wait("console line answered", 3000, [&] { return a.stat("console") == "tgm"; }, [&] { app_.console(&a, "tgm"); });
    pause(2500);  // the first second runs at full speed whatever happens
    wait("parked windows run at full speed", 6000, [&] { return std::atoi(a.stat("fps").c_str()) > 50 && std::atoi(b.stat("fps").c_str()) > 50; });
    wait("picture of the DevKit", 1000, [&] { return screenshotOfScreen(app_.hwnd, dir_ / "ui.png"); });
    wait("4K and 720p screenshots", 15000, [&] { return count(".png") == 2; }, [&] { app_.shot(nullptr); });
    wait("recording both windows", 5000, [&] { return app_.recording(&a) && app_.recording(&b) && app_.recorder(&a)->frames() > 5; }, [&] { app_.toggleRecord(&a); app_.toggleRecord(&b); });
    pause(5000);
    wait("two clips", 8000, [&] { return !app_.recording(&a) && !app_.recording(&b) && count(".mp4") == 2; }, [&] { app_.toggleRecord(&a); app_.toggleRecord(&b); });
    wait("a scenario runs on both", 3000, [&] { return b.stat("console").rfind("coc", 0) == 0; }, [&] { app_.runScenario(app_.scenarios.at(0)); });
    wait("everything closes", 12000, [&] { return !app_.anyRunning(); }, [&] { app_.stopAll(); });
    wait("session logs saved", 3000, [&] { return std::filesystem::exists(app_.sessionsDir()); });
  }
  int exitCode = 0;
  void frame() {
    const ULONGLONG now = GetTickCount64();
    if (steps_.empty()) {
      for (const auto& l : app_.logs.lines) report_ << "  " << l.source << " | " << l.text << "\n";
      return PostQuitMessage(exitCode);
    }
    Step& s = steps_.front();
    if (!s.started) {
      s.started = now;
      if (s.begin) s.begin();
      return;
    }
    const bool good = s.check && s.check();
    if (!good && now - s.started < s.limit) return;
    if (s.check) report_ << (good ? "ok    " : "FAIL  ") << s.name << " (" << now - s.started << " ms)" << std::endl;
    if (s.check && !good) exitCode = 1;
    steps_.pop_front();
  }

 private:
  struct Step {
    std::string name;
    ULONGLONG limit;
    std::function<bool()> check;
    std::function<void()> begin;
    ULONGLONG started = 0;
  };
  void wait(std::string name, ULONGLONG limit, std::function<bool()> check, std::function<void()> begin = {}) { steps_.push_back({std::move(name), limit, std::move(check), std::move(begin)}); }
  void pause(ULONGLONG ms) { steps_.push_back({"", ms, {}, {}}); }
  int count(const char* extension) const {
    int n = 0;
    std::error_code ec;
    for (const auto& f : std::filesystem::directory_iterator(app_.capturesDir(), ec))
      if (f.path().extension() == extension && f.file_size() > 0) ++n;
    return n;
  }
  dk::App& app_;
  std::filesystem::path dir_;
  std::ofstream report_;
  std::deque<Step> steps_;
};

}  // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
  int argc = 0;
  wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  bool mock = false;
  std::filesystem::path testDir;
  for (int i = 1; i < argc; ++i) {
    if (!wcscmp(argv[i], L"--mock")) mock = true;
    if (!wcscmp(argv[i], L"--selftest") && i + 1 < argc) mock = true, testDir = std::filesystem::absolute(argv[++i]);
  }
  std::filesystem::path data = fo3coop::files::coopDir() / (mock ? "devkit-mock" : "devkit");
  if (!testDir.empty()) {
    data = testDir / "data";
    std::error_code ec;
    if (std::filesystem::exists(data, ec)) return 2;  // wants a fresh folder, so old captures do not count
    std::filesystem::create_directories(data, ec);
  }

  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  WNDCLASSEXW wc{sizeof wc, CS_CLASSDC, wndProc, 0, 0, inst, LoadIconW(inst, MAKEINTRESOURCEW(101)), LoadCursorW(nullptr, IDC_ARROW), CreateSolidBrush(RGB(14, 17, 19)), nullptr, L"FO3WithMeDevKit", nullptr};
  wc.hIconSm = wc.hIcon;
  RegisterClassExW(&wc);
  const float dpi = static_cast<float>(GetDpiForSystem()) / 96.0f;
  RECT work;
  SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
  const int w = std::min<int>(static_cast<int>(1760 * dpi), work.right - work.left), h = std::min<int>(static_cast<int>(1000 * dpi), work.bottom - work.top);
  HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"FO3WithMe DevKit", WS_OVERLAPPEDWINDOW, work.left + (work.right - work.left - w) / 2, work.top + (work.bottom - work.top - h) / 2, w, h, nullptr, nullptr, inst, nullptr);
  const BOOL dark = TRUE;
  DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof dark);
  const COLORREF caption = RGB(21, 25, 28);
  DwmSetWindowAttribute(hwnd, DWMWA_CAPTION_COLOR, &caption, sizeof caption);
  if (!createDevice(hwnd)) return MessageBoxW(hwnd, L"Direct3D 11 is not available.", L"FO3WithMe DevKit", MB_ICONERROR), 1;

  ImGui::CreateContext();
  ImGui::GetIO().IniFilename = nullptr;
  dk::Ui::loadStyle(static_cast<float>(GetDpiForWindow(hwnd)) / 96.0f);
  ImGui_ImplWin32_Init(hwnd);
  ImGui_ImplDX11_Init(gDevice, gContext);
  int code = 0;
  {
    dk::App app(hwnd, mock, data);
    dk::Ui ui(app);
    gApp = &app;
    gUi = &ui;
    std::unique_ptr<SelfTest> test;
    if (!testDir.empty()) test = std::make_unique<SelfTest>(app, testDir);
    ShowWindow(hwnd, test ? SW_SHOWNOACTIVATE : SW_SHOWDEFAULT);
    for (bool open = true; open;) {
      MSG m;
      while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
        if (m.message == WM_QUIT) open = false, code = static_cast<int>(m.wParam);
      }
      if (!open) break;
      app.update();
      holdMouse(hwnd, app.input.playing());
      if (test) test->frame();
      if (gHidden) {
        Sleep(10);
        continue;
      }
      if (gNewScale > 0) {
        ImGui_ImplDX11_InvalidateDeviceObjects();
        dk::Ui::loadStyle(gNewScale);
        gNewScale = 0;
      }
      ImGui_ImplDX11_NewFrame();
      ImGui_ImplWin32_NewFrame();
      ImGui::NewFrame();
      ui.draw();
      ImGui::Render();
      const float clear[4] = {0.055f, 0.067f, 0.075f, 1};
      gContext->OMSetRenderTargets(1, &gTarget, nullptr);
      gContext->ClearRenderTargetView(gTarget, clear);
      ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
      // No waiting for the screen while playing: input goes out as soon as it arrives.
      gSwap->Present(app.input.playing() ? 0 : 1, 0);
      if (app.input.playing()) MsgWaitForMultipleObjects(0, nullptr, FALSE, 4, QS_ALLINPUT);
    }
    holdMouse(hwnd, false);
    gApp = nullptr;
    gUi = nullptr;
  }
  ImGui_ImplDX11_Shutdown();
  ImGui_ImplWin32_Shutdown();
  ImGui::DestroyContext();
  DestroyWindow(hwnd);
  return code;
}
