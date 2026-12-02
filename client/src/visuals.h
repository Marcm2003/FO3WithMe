#pragma once
#include <windows.h>

#include <string>

// Local graphical enhancements controller ("Graphical Enhancements - FO3 Remaster").
// Purely local (never synced over the network). Controls:
//  - ReShade 6.8 + FO3Coop-Remaster.ini (MXAO, Lightroom, Bloom, DELC_Sharpen, Deband) when
//    installed: live-toggled via ReShade's KeyEffects hotkey and persisted in ReShade.ini.
//  - Built-in lightweight D3D9 visual enhancement fallback (warmer contrast / reduced green tint)
//    when ReShade is not installed, so toggling from Display Settings always has an immediate effect.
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
  static bool useBuiltinPass();  // true when enabled && ReShade is not loaded in-process
  static void setEnabled(bool on, HWND gameHwnd);
  static void toggle(HWND gameHwnd);
};
