#include "patch.h"

#include <windows.h>

#include <cstring>

#include "fo3coop/log.h"

namespace patch {
namespace {

void* hookRel32(uintptr_t site, uint8_t opcode, void* hook, uintptr_t expected, const char* what) {
  auto* code = reinterpret_cast<uint8_t*>(site);
  if (code[0] != opcode) {
    LOG_ERROR("hook %s: expected opcode %02X at %08X (found %02X); not installed", what, opcode, static_cast<unsigned>(site), code[0]);
    return nullptr;
  }
  int32_t rel = 0;
  std::memcpy(&rel, code + 1, sizeof rel);
  const uintptr_t previous = site + 5 + static_cast<intptr_t>(rel);
  if (previous != expected)
    LOG_WARN("hook %s: site %08X goes to %08X, not the game's %08X (another mod?); chaining to it", what, static_cast<unsigned>(site),
             static_cast<unsigned>(previous), static_cast<unsigned>(expected));

  DWORD old = 0;
  if (!VirtualProtect(code, 5, PAGE_EXECUTE_READWRITE, &old)) {
    LOG_ERROR("hook %s: VirtualProtect failed (%lu)", what, GetLastError());
    return nullptr;
  }
  const int32_t newRel = static_cast<int32_t>(reinterpret_cast<uintptr_t>(hook) - (site + 5));
  std::memcpy(code + 1, &newRel, sizeof newRel);
  VirtualProtect(code, 5, old, &old);
  FlushInstructionCache(GetCurrentProcess(), code, 5);
  LOG_INFO("hook %s installed at %08X", what, static_cast<unsigned>(site));
  return reinterpret_cast<void*>(previous);
}

}  // namespace

void* hookCall(uintptr_t site, void* hook, uintptr_t expected, const char* what) {
  return hookRel32(site, 0xE8, hook, expected, what);
}

void* hookJmp(uintptr_t site, void* hook, uintptr_t expected, const char* what) {
  return hookRel32(site, 0xE9, hook, expected, what);
}

void* hookVtable(uintptr_t slot, void* hook, uintptr_t expected, const char* what) {
  auto* entry = reinterpret_cast<uintptr_t*>(slot);
  const uintptr_t previous = *entry;
  if (previous != expected)
    LOG_WARN("hook %s: vtable %08X holds %08X, not the game's %08X (another mod?); chaining to it", what, static_cast<unsigned>(slot),
             static_cast<unsigned>(previous), static_cast<unsigned>(expected));

  DWORD old = 0;
  if (!VirtualProtect(entry, sizeof(uintptr_t), PAGE_EXECUTE_READWRITE, &old)) {
    LOG_ERROR("hook %s: VirtualProtect failed (%lu)", what, GetLastError());
    return nullptr;
  }
  *entry = reinterpret_cast<uintptr_t>(hook);
  VirtualProtect(entry, sizeof(uintptr_t), old, &old);
  LOG_INFO("hook %s installed at vtable %08X", what, static_cast<unsigned>(slot));
  return reinterpret_cast<void*>(previous);
}

bool patchBytes(uintptr_t site, const uint8_t* expected, const uint8_t* replacement, size_t len, const char* what) {
  auto* code = reinterpret_cast<uint8_t*>(site);
  if (std::memcmp(code, replacement, len) == 0) return true;
  if (std::memcmp(code, expected, len) != 0) {
    LOG_ERROR("patch %s: unexpected bytes at %08X (first byte %02X, expected %02X); not applied", what,
              static_cast<unsigned>(site), code[0], expected[0]);
    return false;
  }
  DWORD old = 0;
  if (!VirtualProtect(code, len, PAGE_EXECUTE_READWRITE, &old)) {
    LOG_ERROR("patch %s: VirtualProtect failed (%lu)", what, GetLastError());
    return false;
  }
  std::memcpy(code, replacement, len);
  VirtualProtect(code, len, old, &old);
  FlushInstructionCache(GetCurrentProcess(), code, len);
  LOG_INFO("patch %s applied at %08X (%zu bytes)", what, static_cast<unsigned>(site), len);
  return true;
}

}  // namespace patch
