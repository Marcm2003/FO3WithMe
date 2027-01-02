#pragma once

#include <cstdint>
#include <functional>
#include <string>

// Development only: the FO3WithMe DevKit (devkit/, docs/DEVKIT.md) drives this game instance.
// Active when the DevKit launched it with FO3COOP_DEVKIT=<instance name>: a named pipe
// \\.\pipe\fo3withme-devkit-<name> takes one text command per line and answers each one.
//
//   request   <id> <verb> [args]\n
//   answer    <id> ok [payload]\n   or   <id> err <why>\n
//
// Verbs: ping, status, quit, console <line>, notify <text>, input kbm on|off, input pad <n|-1>,
// input injected on|off, capture shot <height>, capture start <height> <fps>, capture stop,
// keys <64 hex digits: 256 DirectInput key bits>, mouse <dx> <dy> <wheel> <buttons>.
// Commands run on the game's main thread, in devkit::frame().
namespace devkit {

using RunScriptLineFn = bool (*)(const char* line);
// key=value pairs separated by spaces, for `status`.
using StatusFn = std::function<std::string()>;

using QuitFn = void (*)();

// Starts the pipe thread. `runScriptLine` runs one console line (may be null). `quit` closes the game.
bool start(const std::string& instance, RunScriptLineFn runScriptLine, StatusFn status, QuitFn quit);
bool active();
// Main thread, every frame, and on the fallback timer (`drawn` false).
void frame(bool drawn);

// The game's main window, once it exists (class "Fallout3" in this process).
void* gameWindow();

// Keyboard and mouse through DirectInput (Fallout3.exe imports DINPUT8.dll!DirectInput8Create):
// hooks the keyboard and mouse devices the game creates so the DevKit decides which instance
// they drive. Both are opened in the background, non-exclusive (the window may be inside the
// DevKit), and read as idle while gated off. Call at plugin load, before the game creates them.
bool hookDirectInput();
// Lets the game window be larger than the desktop (a 4K render on a smaller monitor), which Windows
// cuts down otherwise, with the picture. Before the game registers its window class.
bool hookWindowClass();
void setKeyboardMouse(bool on);
// Replaces the real devices with what the DevKit sends (a second keyboard or mouse read through
// Raw Input), until setInjected(false).
void setInjected(bool on);
// True while the DevKit plays this window: for code that reads the keyboard from Windows itself
// (the overlay), which only sees the window in front. `dik` is a DIK_* code, button 0 the left one.
bool driven();
bool keyDown(uint8_t dik);
bool buttonDown(int button);
void injectKeys(const uint8_t keys[256]);
void injectMouse(int32_t dx, int32_t dy, int32_t wheel, uint8_t buttons);

}  // namespace devkit
