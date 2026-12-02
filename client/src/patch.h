#pragma once
#include <cstdint>

namespace patch {

// Redirects the `call rel32` at `site` to `hook` and returns the previous target, so the hook can
// chain to it (whatever it is: the game's function, or another mod's hook on the same call).
// Returns nullptr — and changes nothing — when `site` does not hold a `call rel32`.
// `expected` is the game's own target; a different one is logged, not refused.
void* hookCall(uintptr_t site, void* hook, uintptr_t expected, const char* what);

// Same as hookCall, for a `jmp rel32` (`E9`) tail-call site.
void* hookJmp(uintptr_t site, void* hook, uintptr_t expected, const char* what);

// Replaces a single vtable pointer at `slot` and returns the previous function pointer.
void* hookVtable(uintptr_t slot, void* hook, uintptr_t expected, const char* what);

}  // namespace patch
