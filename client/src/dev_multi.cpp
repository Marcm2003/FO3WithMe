#include "dev_multi.h"

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstring>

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

// Points the main module's import of dll!func at `hook`; returns the previous target. Matches by
// name through the import name table, or by resolved address when the table is missing (bound
// or packed imports).
void* patchImport(const char* dll, const char* func, void* hook) {
  auto* base = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
  const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
  const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
  const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
  if (!dir.VirtualAddress) return nullptr;
  const HMODULE target = GetModuleHandleA(dll);
  const auto resolved = target ? reinterpret_cast<uintptr_t>(GetProcAddress(target, func)) : 0;
  for (auto* imp = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress); imp->Name; ++imp) {
    if (_stricmp(reinterpret_cast<const char*>(base + imp->Name), dll) != 0) continue;
    auto* slots = reinterpret_cast<IMAGE_THUNK_DATA32*>(base + imp->FirstThunk);
    if (imp->OriginalFirstThunk) {
      auto* names = reinterpret_cast<const IMAGE_THUNK_DATA32*>(base + imp->OriginalFirstThunk);
      for (; names->u1.AddressOfData; ++names, ++slots) {
        if (names->u1.Ordinal & IMAGE_ORDINAL_FLAG32) continue;
        const auto* byName = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData);
        if (std::strcmp(reinterpret_cast<const char*>(byName->Name), func) == 0) return swapSlot(slots, hook);
      }
    } else if (resolved) {
      for (; slots->u1.Function; ++slots)
        if (slots->u1.Function == resolved) return swapSlot(slots, hook);
    }
  }
  return nullptr;
}

}  // namespace

bool allowSecondInstance() {
  if (!gCreateMutexA) gCreateMutexA = reinterpret_cast<CreateMutexA_t>(patchImport("KERNEL32.dll", "CreateMutexA", reinterpret_cast<void*>(&hookCreateMutexA)));
  if (!gFindWindowA) gFindWindowA = reinterpret_cast<FindWindowA_t>(patchImport("USER32.dll", "FindWindowA", reinterpret_cast<void*>(&hookFindWindowA)));
  return gCreateMutexA && gFindWindowA;
}

}  // namespace game
