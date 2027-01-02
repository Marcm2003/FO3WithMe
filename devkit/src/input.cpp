#include "input.h"

#include <cstdio>

namespace dk {
namespace {

std::string idOf(const std::string& path) {
  auto field = [&](const char* tag) {
    const size_t at = path.find(tag);
    return at == std::string::npos ? std::string("?") : path.substr(at + 4, 4);
  };
  return "VID " + field("VID_") + " PID " + field("PID_");
}

using XInputGetState_t = DWORD(WINAPI*)(DWORD, void*);

}  // namespace

void Input::attach(HWND app) {
  app_ = app;
  RAWINPUTDEVICE d[2] = {{0x01, 0x06, RIDEV_DEVNOTIFY, app}, {0x01, 0x02, RIDEV_DEVNOTIFY, app}};
  RegisterRawInputDevices(d, 2, sizeof d[0]);
  refreshDevices();
}

void Input::refreshDevices() {
  devices_.clear();
  UINT n = 0;
  GetRawInputDeviceList(nullptr, &n, sizeof(RAWINPUTDEVICELIST));
  std::vector<RAWINPUTDEVICELIST> list(n);
  n = GetRawInputDeviceList(list.data(), &n, sizeof(RAWINPUTDEVICELIST));
  if (n == static_cast<UINT>(-1)) return;
  int keyboards = 0, mice = 0;
  for (UINT i = 0; i < n; ++i) {
    if (list[i].dwType != RIM_TYPEKEYBOARD && list[i].dwType != RIM_TYPEMOUSE) continue;
    char path[512] = {};
    UINT size = sizeof path;
    GetRawInputDeviceInfoA(list[i].hDevice, RIDI_DEVICENAME, path, &size);
    if (strstr(path, "RDP_") || !path[0]) continue;
    const bool keyboard = list[i].dwType == RIM_TYPEKEYBOARD;
    const int number = keyboard ? ++keyboards : ++mice;
    devices_.push_back({path, (keyboard ? "Keyboard " : "Mouse ") + std::to_string(number) + " (" + idOf(path) + ")", keyboard, list[i].hDevice});
  }
}

Instance* Input::target(Instances& all, HANDLE device, bool keyboard) {
  for (const auto& d : devices_) {
    if (d.handle != device) continue;
    for (auto& i : all)
      if (i->config.input == InputKind::Devices && (keyboard ? i->config.keyboard : i->config.mouse) == d.path) return i.get();
  }
  return focus_;
}

void Input::play(Instances& all, Instance* focus) {
  playing_ = true;
  focus_ = focus;
  for (auto& i : all) i->setDriven(i.get() == focus || i->config.input == InputKind::Devices);
}

void Input::release(Instances& all) {
  playing_ = false;
  focus_ = nullptr;
  for (auto& i : all) i->setDriven(false);
}

void Input::onRawInput(Instances& all, HRAWINPUT handle) {
  if (!playing_) return;
  RAWINPUT raw;
  UINT size = sizeof raw;
  if (GetRawInputData(handle, RID_INPUT, &raw, &size, sizeof(RAWINPUTHEADER)) == static_cast<UINT>(-1)) return;
  if (raw.header.dwType == RIM_TYPEKEYBOARD) {
    const RAWKEYBOARD& k = raw.data.keyboard;
    if (k.VKey == 0xFF || !k.MakeCode) return;  // half of an escaped sequence
    Instance* to = target(all, raw.header.hDevice, true);
    if (!to || !to->driven) return;
    // DIK_* codes are the scan code, with the high bit for extended keys.
    uint8_t dik = static_cast<uint8_t>((k.MakeCode & 0x7F) | (k.Flags & RI_KEY_E0 ? 0x80 : 0));
    if (k.Flags & RI_KEY_E1) dik = 0xC5;  // Pause
    const uint8_t down = k.Flags & RI_KEY_BREAK ? 0 : 1;
    if (to->keys[dik] == down) return;
    if (to->keysDirty && !down) to->flushInput();  // a tap within one frame still shows as down
    to->keys[dik] = down;
    to->keysDirty = true;
  } else if (raw.header.dwType == RIM_TYPEMOUSE) {
    const RAWMOUSE& m = raw.data.mouse;
    Instance* to = target(all, raw.header.hDevice, false);
    if (!to || !to->driven || (m.usFlags & MOUSE_MOVE_ABSOLUTE)) return;
    to->dx += m.lLastX;
    to->dy += m.lLastY;
    const USHORT f = m.usButtonFlags;
    if (f & RI_MOUSE_WHEEL) to->wheel += static_cast<SHORT>(m.usButtonData);
    const uint8_t before = to->buttons;
    auto button = [&](USHORT down, USHORT up, int bit) {
      if (f & down) to->buttons |= static_cast<uint8_t>(1 << bit);
      if (f & up) to->buttons &= static_cast<uint8_t>(~(1 << bit));
    };
    button(RI_MOUSE_LEFT_BUTTON_DOWN, RI_MOUSE_LEFT_BUTTON_UP, 0);
    button(RI_MOUSE_RIGHT_BUTTON_DOWN, RI_MOUSE_RIGHT_BUTTON_UP, 1);
    button(RI_MOUSE_MIDDLE_BUTTON_DOWN, RI_MOUSE_MIDDLE_BUTTON_UP, 2);
    button(RI_MOUSE_BUTTON_4_DOWN, RI_MOUSE_BUTTON_4_UP, 3);
    button(RI_MOUSE_BUTTON_5_DOWN, RI_MOUSE_BUTTON_5_UP, 4);
    to->mouseDirty = true;
    if (to->buttons != before) to->flushInput();
  }
}

void Input::frame(Instances& all) {
  if (playing_) {
    if (focus_ && !focus_->live()) return release(all);
    for (auto& i : all) i->flushInput();
  }
  const ULONGLONG now = GetTickCount64();
  if (now - lastPads_ > 2000) {  // polling an empty slot is slow: not every frame
    lastPads_ = now;
    static const auto get = reinterpret_cast<XInputGetState_t>(GetProcAddress(LoadLibraryW(L"xinput1_4.dll"), "XInputGetState"));
    uint8_t state[32];
    for (DWORD p = 0; p < 4; ++p) pads_[p] = get && get(p, state) == ERROR_SUCCESS;
  }
}

}  // namespace dk
