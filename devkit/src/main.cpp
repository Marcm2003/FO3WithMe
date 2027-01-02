// FO3WithMe DevKit. Options:
//   --mock            test windows (devkit-mock-game.exe) instead of Fallout 3
//   --selftest <dir>  mock session that checks itself: report.txt, ui.png, captures; exit code 0 = good
#include <d3d11.h>
#include <dwmapi.h>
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
std::filesystem::path gPicture;  // the self-test wants the next frame saved here
std::function<void()> gFrame;  // one turn of the app, without the messages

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
  d.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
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

int frameHeight(HWND hwnd) {
  const UINT dpi = GetDpiForWindow(hwnd);
  return GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
}

// The program's icon as a texture, for the title bar.
ID3D11ShaderResourceView* iconTexture(HINSTANCE inst) {
  constexpr int kSide = 48;
  HICON icon = static_cast<HICON>(LoadImageW(inst, MAKEINTRESOURCEW(101), IMAGE_ICON, kSide, kSide, 0));
  ICONINFO info{};
  if (!icon || !GetIconInfo(icon, &info)) return nullptr;
  std::vector<uint32_t> pixels(kSide * kSide);
  BITMAPINFO bi{};
  bi.bmiHeader = {sizeof bi.bmiHeader, kSide, -kSide, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
  HDC dc = GetDC(nullptr);
  GetDIBits(dc, info.hbmColor, 0, kSide, pixels.data(), &bi, DIB_RGB_COLORS);
  ReleaseDC(nullptr, dc);
  DeleteObject(info.hbmColor);
  DeleteObject(info.hbmMask);
  DestroyIcon(icon);
  const D3D11_TEXTURE2D_DESC d{kSide, kSide, 1, 1, DXGI_FORMAT_B8G8R8A8_UNORM, {1, 0}, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0};
  const D3D11_SUBRESOURCE_DATA data{pixels.data(), kSide * 4, 0};
  ID3D11Texture2D* texture = nullptr;
  ID3D11ShaderResourceView* view = nullptr;
  if (SUCCEEDED(gDevice->CreateTexture2D(&d, &data, &texture))) {
    gDevice->CreateShaderResourceView(texture, nullptr, &view);
    texture->Release();
  }
  return view;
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
      std::vector<dk::Instance*> games;
      for (auto& g : gApp->instances)
        if (!g->config.bot) games.push_back(g.get());
      if (n < games.size()) {
        dk::Instance* i = games[n];
        gApp->selected = i;
        if (i->live() && i->config.input == dk::InputKind::KeyboardMouse) gApp->input.play(gApp->instances, i);
      }
      return 0;
    }
    if (gApp && msg == WM_KEYDOWN && wp == VK_F12) return gApp->pictureOfSelf = true, 0;
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp)) return 1;
  }
  switch (msg) {
    // The DevKit draws its own title bar: the window keeps its other three borders.
    case WM_NCCALCSIZE: {
      if (!wp) break;
      RECT& r = reinterpret_cast<NCCALCSIZE_PARAMS*>(lp)->rgrc[0];
      const LONG top = r.top;
      DefWindowProcW(hwnd, msg, wp, lp);
      r.top = top + (IsZoomed(hwnd) ? frameHeight(hwnd) : 0);
      return 0;
    }
    case WM_NCHITTEST: {
      const LRESULT hit = DefWindowProcW(hwnd, msg, wp, lp);
      if (hit != HTCLIENT || playing) return hit;
      POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
      ScreenToClient(hwnd, &p);
      if (!IsZoomed(hwnd) && p.y < frameHeight(hwnd) / 2) return HTTOP;
      return gUi && gUi->dragsWindow({static_cast<float>(p.x), static_cast<float>(p.y)}) ? HTCAPTION : HTCLIENT;
    }
    case WM_SIZE:
      gHidden = wp == SIZE_MINIMIZED;
      if (gDevice && !gHidden) {
        if (gTarget) gTarget->Release();
        gTarget = nullptr;
        gSwap->ResizeBuffers(0, LOWORD(lp), HIWORD(lp), DXGI_FORMAT_UNKNOWN, 0);
        createTarget();
      }
      return 0;
    // While Windows moves or resizes the window it does not return to the main loop.
    case WM_ENTERSIZEMOVE:
      SetTimer(hwnd, 1, 10, nullptr);
      return 0;
    case WM_EXITSIZEMOVE:
      KillTimer(hwnd, 1);
      return 0;
    case WM_TIMER:
      if (gFrame) gFrame();
      return 0;
    case WM_GETMINMAXINFO:
      reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize = {1180, 700};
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

// What the DevKit drew last, without needing it in front of anything.
bool screenshotOfSelf(const std::filesystem::path& file) {
  ID3D11Texture2D *back = nullptr, *copy = nullptr;
  if (FAILED(gSwap->GetBuffer(0, IID_PPV_ARGS(&back)))) return false;
  D3D11_TEXTURE2D_DESC d{};
  back->GetDesc(&d);
  d.Usage = D3D11_USAGE_STAGING;
  d.BindFlags = 0;
  d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  bool ok = false;
  D3D11_MAPPED_SUBRESOURCE m{};
  if (SUCCEEDED(gDevice->CreateTexture2D(&d, nullptr, &copy))) {
    gContext->CopyResource(copy, back);
    if (SUCCEEDED(gContext->Map(copy, 0, D3D11_MAP_READ, 0, &m))) {
      std::vector<uint8_t> bgrx(static_cast<size_t>(d.Width) * d.Height * 4);
      for (UINT y = 0; y < d.Height; ++y)
        for (UINT x = 0; x < d.Width; ++x) {
          const uint8_t* from = static_cast<const uint8_t*>(m.pData) + static_cast<size_t>(y) * m.RowPitch + x * 4;
          uint8_t* to = &bgrx[(static_cast<size_t>(y) * d.Width + x) * 4];
          to[0] = from[2], to[1] = from[1], to[2] = from[0];
        }
      gContext->Unmap(copy, 0);
      ok = dk::savePng(file, bgrx.data(), d.Width, d.Height, d.Width * 4);
    }
    copy->Release();
  }
  back->Release();
  return ok;
}

// A mock session driven by the clock, without touching the real keyboard or mouse.
class SelfTest {
 public:
  SelfTest(dk::App& app, dk::Ui& ui, std::filesystem::path dir) : app_(app), ui_(ui), dir_(std::move(dir)), report_(dir_ / "report.txt") {
    app_.instances[0]->config.width = 3840, app_.instances[0]->config.height = 2160;
    app_.settings.captureHeight = 0;
    app_.settings.fps = 30;
    // Behind everything: whoever is using the PC goes on.
    SetWindowPos(app_.hwnd, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    auto& a = *app_.instances[0];
    auto& b = *app_.instances[1];
    auto& bot = *app_.add(true);
    // Names of its own: a DevKit in use nearby would take these windows for its Host and Guest.
    a.config.name = "TestHost", b.config.name = "TestGuest";
    a.pipe.open(a.config.name), b.pipe.open(b.config.name);
    app_.selected = &a;
    wait("both mocks start and answer", 15000, [&] { return a.live() && b.live() && !a.status.empty() && !b.status.empty() && a.window && b.window; }, [&] { app_.launch(); });
    wait("window parked on the screen's edge", 3000, [&] { RECT r; GetWindowRect(a.window, &r); return !MonitorFromPoint({r.left + 20, r.top + 20}, MONITOR_DEFAULTTONULL); });
    wait("INI override gives 4K", 3000, [&] { return a.stat("size") == "3840x2160"; });
    wait("and a window as large, whatever the monitor", 3000, [&] { return a.stat("client") == "3840x2160"; });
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
    wait("live views move", 3000, [&] { return ui_.viewFrames(a) > 30 && ui_.viewFrames(b) > 30; });
    wait("picture of the DevKit", 1000, [&] { return gPicture.empty(); }, [&] { gPicture = dir_ / "ui.png"; });
    wait("picture of a companion", 2000, [&] { return gPicture.empty(); }, [&] {
      app_.selected = &bot;
      gPicture = dir_ / "companion.png";
    });
    wait("picture of the capture settings", 2000, [&] { return gPicture.empty(); }, [&] {
      app_.selected = &a;
      ui_.show(2, 1);
      gPicture = dir_ / "capture.png";
    });
    wait("the title bar moves the window, its buttons do not", 1000, [&] {
      RECT r;
      GetClientRect(app_.hwnd, &r);
      auto hit = [&](int x, int y) {
        POINT p{x, y};
        ClientToScreen(app_.hwnd, &p);
        return SendMessageW(app_.hwnd, WM_NCHITTEST, 0, MAKELPARAM(p.x, p.y));
      };
      return hit(100, 20) == HTCAPTION && hit(r.right / 2 - 20, 22) == HTCLIENT && hit(r.right - 20, 20) == HTCLIENT && hit(r.right / 2, 300) == HTCLIENT;
    });
    wait("the companion answers", 5000, [&] { return bot.stateText() == "Connecting"; });
    wait("a minimized window comes back and keeps running", 5000, [&] { return minimized_ && !IsIconic(a.window) && a.parked; }, [&] {
      ShowWindow(a.window, SW_SHOWMINNOACTIVE);
      minimized_ = true;
    });
    pause(2500);
    // And while it cannot be restored: hidden windows are not drawn by Windows either.
    wait("the live view goes on without a visible window", 4000, [&] { return ui_.viewFrames(a) > seen_ + 60; }, [&] {
      ShowWindow(a.window, SW_HIDE);
      seen_ = ui_.viewFrames(a);
    });
    wait("full speed after that", 6000, [&] { return std::atoi(a.stat("fps").c_str()) > 50; }, [&] { ShowWindow(a.window, SW_SHOWNOACTIVATE); });
    wait("the wheel scrolls the console up and it stays", 3000, [&] { return !ui_.logAtEnd && ++held_ > 20; }, [&] {
      for (int n = 0; n < 100; ++n) app_.logs.add("console", "line " + std::to_string(n));
      ui_.show(0, 1);
      wheelSoon_ = 3;
    });
    wait("and back down it follows again", 3000, [&] { return ui_.logAtEnd; }, [&] { wheelSoon_ = -60; });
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
    // The step before may have only just shown the list: give it a few frames.
    if (wheelSoon_ && ++wheelWait_ > 15) {
      ImGui::GetIO().AddMousePosEvent(ui_.logCenter.x, ui_.logCenter.y);
      ImGui::GetIO().AddMouseWheelEvent(0, wheelSoon_);
      wheelSoon_ = 0, wheelWait_ = 0;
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
  dk::Ui& ui_;
  std::filesystem::path dir_;
  std::ofstream report_;
  std::deque<Step> steps_;
  bool minimized_ = false;
  uint32_t seen_ = 0;
  int held_ = 0, wheelWait_ = 0;
  float wheelSoon_ = 0;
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
  WNDCLASSEXW wc{sizeof wc, CS_CLASSDC, wndProc, 0, 0, inst, LoadIconW(inst, MAKEINTRESOURCEW(101)), LoadCursorW(nullptr, IDC_ARROW), CreateSolidBrush(RGB(9, 9, 11)), nullptr, L"FO3WithMeDevKit", nullptr};
  wc.hIconSm = wc.hIcon;
  RegisterClassExW(&wc);
  const float dpi = static_cast<float>(GetDpiForSystem()) / 96.0f;
  RECT work;
  SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
  const int w = std::min<int>(static_cast<int>(1760 * dpi), work.right - work.left), h = std::min<int>(static_cast<int>(1000 * dpi), work.bottom - work.top);
  HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"FO3WithMe DevKit", WS_OVERLAPPEDWINDOW, work.left + (work.right - work.left - w) / 2, work.top + (work.bottom - work.top - h) / 2, w, h, nullptr, nullptr, inst, nullptr);
  const BOOL dark = TRUE;
  DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof dark);
  const COLORREF border = RGB(51, 51, 55);
  DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR, &border, sizeof border);
  SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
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
    ui.device = gDevice;
    ui.context = gContext;
    ui.logo = reinterpret_cast<ImTextureID>(iconTexture(inst));
    gApp = &app;
    gUi = &ui;
    std::unique_ptr<SelfTest> test;
    if (!testDir.empty()) test = std::make_unique<SelfTest>(app, ui, testDir);
    if (!test) ShowWindow(hwnd, SW_SHOWDEFAULT);
    gFrame = [&] {
      // A turn that takes long is a freeze: say where, for the logs.
      const ULONGLONG began = GetTickCount64();
      app.update();
      const ULONGLONG updated = GetTickCount64();
      holdMouse(hwnd, app.input.playing());
      if (test) test->frame();
      if (gHidden) {
        Sleep(10);
        return;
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
      const ULONGLONG drawn = GetTickCount64();
      const float clear[4] = {0.035f, 0.035f, 0.043f, 1};
      gContext->OMSetRenderTargets(1, &gTarget, nullptr);
      gContext->ClearRenderTargetView(gTarget, clear);
      ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
      if (app.pictureOfSelf) {
        app.pictureOfSelf = false;
        std::error_code ec;
        std::filesystem::create_directories(app.capturesDir(), ec);
        const auto file = app.capturesDir() / (dk::timestamp() + "_DevKit.png");
        const bool ok = screenshotOfSelf(file);
        app.toast(ok ? "Picture of the DevKit: " + file.filename().string() : "The picture could not be saved", !ok);
      }
      if (!gPicture.empty()) {
        screenshotOfSelf(gPicture);
        gPicture.clear();
      }
      // No waiting for the screen while playing: input goes out as soon as it arrives.
      gSwap->Present(app.input.playing() ? 0 : 1, 0);
      if (const ULONGLONG end = GetTickCount64(); end - began > 500)
        app.logs.add("devkit", "the DevKit stalled: update " + std::to_string(updated - began) + " ms, drawing " + std::to_string(drawn - updated) + " ms, screen " + std::to_string(end - drawn) + " ms", 'W');
      if (app.input.playing()) MsgWaitForMultipleObjects(0, nullptr, FALSE, 4, QS_ALLINPUT);
    };
    for (bool open = true; open;) {
      MSG m;
      while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
        if (m.message == WM_QUIT) open = false, code = static_cast<int>(m.wParam);
      }
      if (!open) break;
      gFrame();
    }
    gFrame = nullptr;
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
