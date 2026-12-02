#pragma once
#include <windows.h>

#include <string>

// Local graphical enhancements controller (ReShade 6.8 + FO3Coop-Remaster.ini).
// Purely local (never synced over the network). Only activates when ReShade is genuinely
// installed and loaded — never applies a fake D3D9 color filter.
class Visuals {
public:
  struct Status {
    bool enabled = false;
    bool reshadeLoaded = false;
    bool reshadeInstalled = false;
    std::string detail;
  };

  static void init();
  static Status status();
  static bool enabled();
  static void setEnabled(bool on, HWND gameHwnd);
  static void toggle(HWND gameHwnd);
};
