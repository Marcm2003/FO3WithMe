#pragma once
#include <windows.h>

#include <memory>
#include <string>
#include <vector>

#include "instance.h"

// Keyboards and mice through Raw Input, so each one can play its own instance. While playing, every
// key goes to a game and none to the DevKit; Right Ctrl gives the mouse back.
namespace dk {

struct Device {
  std::string path;   // stable across restarts, kept in the settings
  std::string label;  // "Keyboard 1 (VID 1532 PID 026B)"
  bool keyboard;
  HANDLE handle;
};

class Input {
 public:
  using Instances = std::vector<std::unique_ptr<Instance>>;
  void attach(HWND app);
  void refreshDevices();
  const std::vector<Device>& devices() const { return devices_; }

  bool playing() const { return playing_; }
  Instance* focus() const { return focus_; }
  // `focus` is the instance the keyboard and mouse play; null when only own devices do.
  void play(Instances& all, Instance* focus);
  void release(Instances& all);
  void onRawInput(Instances& all, HRAWINPUT handle);
  void onDeviceRemoved(Instance* gone) { if (focus_ == gone) focus_ = nullptr; }
  void frame(Instances& all);  // sends what changed

  // Which of the four XInput pads are plugged in.
  bool pad(int i) const { return pads_[i]; }

 private:
  Instance* target(Instances& all, HANDLE device, bool keyboard);
  HWND app_ = nullptr;
  std::vector<Device> devices_;
  bool playing_ = false;
  Instance* focus_ = nullptr;
  bool pads_[4] = {};
  ULONGLONG lastPads_ = 0;
};

}  // namespace dk
