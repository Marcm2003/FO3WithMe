#include "dev_multi.h"

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "fo3coop/log.h"

namespace game {
namespace {

using CreateMutexA_t = HANDLE(WINAPI*)(LPSECURITY_ATTRIBUTES, BOOL, LPCSTR);
using FindWindowA_t = HWND(WINAPI*)(LPCSTR, LPCSTR);

CreateMutexA_t gCreateMutexA = nullptr;
FindWindowA_t gFindWindowA = nullptr;

constexpr const char* kGameMutex = "Fallout3GameMutex";
constexpr const char* kGameWindowClass = "Fallout3";

bool isString(LPCSTR p) { return reinterpret_cast<uintptr_t>(p) > 0xFFFF; }  // not an ATOM

// XINPUT1_3.dll, imported by ordinal: 2 XInputGetState, 3 XInputSetState (RE-NOTES).
constexpr const char* kXInputDll = "XINPUT1_3.dll";
constexpr WORD kXInputGetState = 2;
constexpr WORD kXInputSetState = 3;
bool gGamepadIgnored = false;  // true once both XInput imports point at this plugin

HANDLE WINAPI hookCreateMutexA(LPSECURITY_ATTRIBUTES sa, BOOL owner, LPCSTR name) {
  if (isString(name) && std::strcmp(name, kGameMutex) == 0) {
    char unique[64];
    std::snprintf(unique, sizeof unique, "%s-%lu", kGameMutex, GetCurrentProcessId());
    LOG_INFO("dev-multi: game mutex renamed to %s", unique);
    return gCreateMutexA(sa, owner, unique);
  }
  return gCreateMutexA(sa, owner, name);
}

HWND WINAPI hookFindWindowA(LPCSTR cls, LPCSTR title) {
  if (isString(cls) && !title && std::strcmp(cls, kGameWindowClass) == 0) {
    LOG_INFO("dev-multi: search for another game window ignored");
    SetLastError(ERROR_SUCCESS);
    return nullptr;
  }
  return gFindWindowA(cls, title);
}

void* swapSlot(IMAGE_THUNK_DATA32* slot, void* hook) {
  DWORD old = 0;
  if (!VirtualProtect(&slot->u1.Function, sizeof(DWORD), PAGE_READWRITE, &old)) return nullptr;
  void* previous = reinterpret_cast<void*>(static_cast<uintptr_t>(slot->u1.Function));
  slot->u1.Function = static_cast<DWORD>(reinterpret_cast<uintptr_t>(hook));
  VirtualProtect(&slot->u1.Function, sizeof(DWORD), old, &old);
  return previous;
}

}  // namespace

void* patchImport(const char* dll, const char* func, void* hook, unsigned short ordinal) {
  auto* base = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
  const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
  const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
  const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
  if (!dir.VirtualAddress) return nullptr;
  const HMODULE target = GetModuleHandleA(dll);
  const auto resolved = target ? reinterpret_cast<uintptr_t>(GetProcAddress(target, func ? func : MAKEINTRESOURCEA(ordinal))) : 0;
  for (auto* imp = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress); imp->Name; ++imp) {
    if (_stricmp(reinterpret_cast<const char*>(base + imp->Name), dll) != 0) continue;
    auto* slots = reinterpret_cast<IMAGE_THUNK_DATA32*>(base + imp->FirstThunk);
    if (imp->OriginalFirstThunk) {
      auto* names = reinterpret_cast<const IMAGE_THUNK_DATA32*>(base + imp->OriginalFirstThunk);
      for (; names->u1.AddressOfData; ++names, ++slots) {
        if (names->u1.Ordinal & IMAGE_ORDINAL_FLAG32) {
          if (!func && IMAGE_ORDINAL32(names->u1.Ordinal) == ordinal) return swapSlot(slots, hook);
          continue;
        }
        const auto* byName = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData);
        if (func && std::strcmp(reinterpret_cast<const char*>(byName->Name), func) == 0) return swapSlot(slots, hook);
      }
    } else if (resolved) {
      for (; slots->u1.Function; ++slots)
        if (slots->u1.Function == resolved) return swapSlot(slots, hook);
    }
  }
  return nullptr;
}

namespace {

using GetPrivateProfileStringA_t = DWORD(WINAPI*)(LPCSTR, LPCSTR, LPCSTR, LPSTR, DWORD, LPCSTR);
using GetPrivateProfileIntA_t = UINT(WINAPI*)(LPCSTR, LPCSTR, INT, LPCSTR);
GetPrivateProfileStringA_t gGetPrivateProfileStringA = nullptr;
GetPrivateProfileIntA_t gGetPrivateProfileIntA = nullptr;

struct IniOverride {
  std::string section, key, value;
};
std::vector<IniOverride> gIni;

const IniOverride* findIni(LPCSTR section, LPCSTR key) {
  if (!isString(section) || !isString(key)) return nullptr;
  for (const auto& o : gIni)
    if (_stricmp(o.section.c_str(), section) == 0 && _stricmp(o.key.c_str(), key) == 0) return &o;
  return nullptr;
}

DWORD WINAPI hookGetPrivateProfileStringA(LPCSTR section, LPCSTR key, LPCSTR def, LPSTR out, DWORD size, LPCSTR file) {
  if (const IniOverride* o = findIni(section, key); o && out && size) {
    const size_t n = o->value.size() < size - 1 ? o->value.size() : size - 1;
    std::memcpy(out, o->value.data(), n);
    out[n] = '\0';
    return static_cast<DWORD>(n);
  }
  return gGetPrivateProfileStringA(section, key, def, out, size, file);
}

UINT WINAPI hookGetPrivateProfileIntA(LPCSTR section, LPCSTR key, INT def, LPCSTR file) {
  if (const IniOverride* o = findIni(section, key)) return static_cast<UINT>(std::atoi(o->value.c_str()));
  return gGetPrivateProfileIntA(section, key, def, file);
}

int gPad = 0;  // which controller this window reads as its first; -1: none

using XInputGetState_t = DWORD(WINAPI*)(DWORD, void*);
using XInputSetState_t = DWORD(WINAPI*)(DWORD, void*);
XInputGetState_t gXInputGetStateNext = nullptr;
XInputSetState_t gXInputSetStateNext = nullptr;

DWORD WINAPI routeXInputGetState(DWORD user, void* state) {
  if (gPad < 0 || user != 0 || !gXInputGetStateNext) return ERROR_DEVICE_NOT_CONNECTED;
  return gXInputGetStateNext(static_cast<DWORD>(gPad), state);
}

DWORD WINAPI routeXInputSetState(DWORD user, void* vibration) {
  if (gPad < 0 || user != 0 || !gXInputSetStateNext) return ERROR_DEVICE_NOT_CONNECTED;
  return gXInputSetStateNext(static_cast<DWORD>(gPad), vibration);
}

}  // namespace

bool allowSecondInstance() {
  if (!gCreateMutexA) gCreateMutexA = reinterpret_cast<CreateMutexA_t>(patchImport("KERNEL32.dll", "CreateMutexA", reinterpret_cast<void*>(&hookCreateMutexA)));
  if (!gFindWindowA) gFindWindowA = reinterpret_cast<FindWindowA_t>(patchImport("USER32.dll", "FindWindowA", reinterpret_cast<void*>(&hookFindWindowA)));
  return gCreateMutexA && gFindWindowA;
}

bool ignoreGamepad() { return routeGamepad(-1); }

bool routeGamepad(int pad) {
  gPad = pad < 0 ? -1 : (pad > 3 ? 3 : pad);
  if (!gGamepadIgnored) {
    gXInputGetStateNext = reinterpret_cast<XInputGetState_t>(
        patchImport(kXInputDll, nullptr, reinterpret_cast<void*>(&routeXInputGetState), kXInputGetState));
    gXInputSetStateNext = reinterpret_cast<XInputSetState_t>(
        patchImport(kXInputDll, nullptr, reinterpret_cast<void*>(&routeXInputSetState), kXInputSetState));
    gGamepadIgnored = gXInputGetStateNext && gXInputSetStateNext;
  }
  LOG_INFO("input: gamepad %s", gPad < 0 ? "ignored" : ("read from controller " + std::to_string(gPad + 1)).c_str());
  return gGamepadIgnored;
}

int overrideIni(const std::string& spec) {
  gIni.clear();
  size_t start = 0;
  while (start <= spec.size()) {
    const size_t end = spec.find('|', start);
    const std::string item = spec.substr(start, end == std::string::npos ? std::string::npos : end - start);
    const size_t colon = item.find(':'), eq = item.find('=');
    if (colon != std::string::npos && eq != std::string::npos && colon < eq)
      gIni.push_back({item.substr(0, colon), item.substr(colon + 1, eq - colon - 1), item.substr(eq + 1)});
    if (end == std::string::npos) break;
    start = end + 1;
  }
  if (gIni.empty()) return 0;
  if (!gGetPrivateProfileStringA)
    gGetPrivateProfileStringA = reinterpret_cast<GetPrivateProfileStringA_t>(
        patchImport("KERNEL32.dll", "GetPrivateProfileStringA", reinterpret_cast<void*>(&hookGetPrivateProfileStringA)));
  if (!gGetPrivateProfileIntA)
    gGetPrivateProfileIntA = reinterpret_cast<GetPrivateProfileIntA_t>(
        patchImport("KERNEL32.dll", "GetPrivateProfileIntA", reinterpret_cast<void*>(&hookGetPrivateProfileIntA)));
  if (!gGetPrivateProfileStringA || !gGetPrivateProfileIntA) return -1;
  for (const auto& o : gIni) LOG_INFO("dev-multi: INI %s:%s = %s for this window", o.key.c_str(), o.section.c_str(), o.value.c_str());
  return static_cast<int>(gIni.size());
}

}  // namespace game
