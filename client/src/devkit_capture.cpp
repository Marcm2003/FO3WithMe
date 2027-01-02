#include "devkit_capture.h"

#include <windows.h>
#include <d3d9.h>

#include <cstring>

#include "fo3coop/devkit_frames.h"
#include "fo3coop/log.h"

namespace devkit::capture {
namespace {

using namespace fo3coop::devkit;

using Present_t = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, const RECT*, const RECT*, HWND, const RGNDATA*);
using Reset_t = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
using SwapPresent_t = HRESULT(STDMETHODCALLTYPE*)(IDirect3DSwapChain9*, const RECT*, const RECT*, HWND, const RGNDATA*, DWORD);

Present_t gPresent = nullptr;
Reset_t gReset = nullptr;
SwapPresent_t gSwapPresent = nullptr;
bool gInPresent = false;

constexpr int kTargets = 3;  // a stream reads back a frame two captures old, so the GPU is not stalled

struct State {
  bool on = false, oneShot = false;
  UINT width = 0, height = 0, slots = 0;
  int64_t interval = 0, next = 0, sequence = 0;
  HANDLE mapping = nullptr, event = nullptr;
  uint8_t* view = nullptr;
  IDirect3DSurface9* target[kTargets] = {};
  int64_t targetQpc[kTargets] = {};
  IDirect3DSurface9* system = nullptr;
  int current = 0;
  int64_t readTicks = 0, copyTicks = 0, presents = 0;  // what a stream costs the game, logged when it ends
} g;
unsigned gGeneration = 0;

int64_t now() {
  LARGE_INTEGER t;
  QueryPerformanceCounter(&t);
  return t.QuadPart;
}

template <class T>
void release(T*& p) {
  if (p) p->Release();
  p = nullptr;
}

void releaseSurfaces() {
  for (auto& t : g.target) release(t);
  release(g.system);
  std::memset(g.targetQpc, 0, sizeof g.targetQpc);
}

bool createSurfaces(IDirect3DDevice9* dev) {
  for (auto& t : g.target)
    if (FAILED(dev->CreateRenderTarget(g.width, g.height, D3DFMT_X8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &t, nullptr))) return false;
  return SUCCEEDED(dev->CreateOffscreenPlainSurface(g.width, g.height, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &g.system, nullptr));
}

bool publish(IDirect3DDevice9* dev, IDirect3DSurface9* from, int64_t qpc) {
  const int64_t t0 = now();
  if (FAILED(dev->GetRenderTargetData(from, g.system))) return false;
  D3DLOCKED_RECT r{};
  if (FAILED(g.system->LockRect(&r, nullptr, D3DLOCK_READONLY))) return false;
  const int64_t t1 = now();
  auto* header = reinterpret_cast<FrameHeader*>(g.view);
  const int64_t seq = ++g.sequence;
  const UINT index = static_cast<UINT>(seq % g.slots);
  FrameSlot& slot = header->slot[index];
  slot.sequence = 0;
  MemoryBarrier();
  const size_t stride = header->stride;
  uint8_t* to = g.view + kFramesOffset + index * stride * g.height;
  for (UINT y = 0; y < g.height; ++y) std::memcpy(to + y * stride, static_cast<const uint8_t*>(r.pBits) + y * r.Pitch, stride);
  g.system->UnlockRect();
  g.readTicks += t1 - t0;
  g.copyTicks += now() - t1;
  slot.qpc = qpc;
  MemoryBarrier();
  slot.sequence = seq;
  header->written = seq;
  SetEvent(g.event);
  return true;
}

void onPresent(IDirect3DDevice9* dev) {
  if (!g.on) return;
  ++g.presents;
  const int64_t t = now();
  if (t < g.next) return;
  // Keep the pace instead of drifting, unless the game is slower than the stream.
  g.next = g.next + g.interval > t ? g.next + g.interval : t + g.interval / 2;
  if (!g.system && !createSurfaces(dev)) {
    LOG_WARN("devkit: capture surfaces unavailable, capture stopped");
    return stop();
  }
  IDirect3DSurface9* back = nullptr;
  if (FAILED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back)) || !back) return;
  const HRESULT hr = dev->StretchRect(back, nullptr, g.target[g.current], nullptr, D3DTEXF_LINEAR);
  back->Release();
  if (FAILED(hr)) {
    LOG_WARN("devkit: StretchRect failed (%08lX), capture stopped", static_cast<unsigned long>(hr));
    return stop();
  }
  g.targetQpc[g.current] = t;
  if (g.oneShot) {
    publish(dev, g.target[g.current], t);
    g.on = false;  // the mapping stays until the next start() or stop(), for the DevKit to read
    releaseSurfaces();
    return;
  }
  g.current = (g.current + 1) % kTargets;
  if (g.targetQpc[g.current]) publish(dev, g.target[g.current], g.targetQpc[g.current]);
}

HRESULT STDMETHODCALLTYPE hookPresent(IDirect3DDevice9* dev, const RECT* a, const RECT* b, HWND w, const RGNDATA* d) {
  const bool outer = !gInPresent;
  if (outer) {
    gInPresent = true;
    onPresent(dev);
  }
  const HRESULT hr = gPresent(dev, a, b, w, d);
  if (outer) gInPresent = false;
  return hr;
}

HRESULT STDMETHODCALLTYPE hookSwapPresent(IDirect3DSwapChain9* chain, const RECT* a, const RECT* b, HWND w, const RGNDATA* d, DWORD flags) {
  const bool outer = !gInPresent;
  if (outer) {
    gInPresent = true;
    IDirect3DDevice9* dev = nullptr;
    if (SUCCEEDED(chain->GetDevice(&dev)) && dev) {
      onPresent(dev);
      dev->Release();
    }
  }
  const HRESULT hr = gSwapPresent(chain, a, b, w, d, flags);
  if (outer) gInPresent = false;
  return hr;
}

HRESULT STDMETHODCALLTYPE hookReset(IDirect3DDevice9* dev, D3DPRESENT_PARAMETERS* p) {
  releaseSurfaces();  // default-pool surfaces would make Reset fail
  return gReset(dev, p);
}

template <class F>
bool swapSlot(void* object, int slot, F hook, F& next) {
  void** vtbl = *reinterpret_cast<void***>(object);
  if (vtbl[slot] == reinterpret_cast<void*>(hook)) return true;
  DWORD old = 0;
  if (!VirtualProtect(&vtbl[slot], sizeof(void*), PAGE_EXECUTE_READWRITE, &old)) return false;
  next = reinterpret_cast<F>(vtbl[slot]);
  vtbl[slot] = reinterpret_cast<void*>(hook);
  VirtualProtect(&vtbl[slot], sizeof(void*), old, &old);
  return true;
}

// vtable slots: IDirect3DDevice9 16 Reset, 17 Present; IDirect3DSwapChain9 3 Present.
bool hook(IDirect3DDevice9* dev) {
  static bool done = false;
  if (done) return true;
  if (!swapSlot(dev, 16, &hookReset, gReset) || !swapSlot(dev, 17, &hookPresent, gPresent)) return false;
  IDirect3DSwapChain9* chain = nullptr;
  if (SUCCEEDED(dev->GetSwapChain(0, &chain)) && chain) {
    swapSlot(chain, 3, &hookSwapPresent, gSwapPresent);
    chain->Release();
  }
  LOG_INFO("devkit: Present hooked for captures");
  return done = true;
}

}  // namespace

bool start(void* d3d9Device, const std::string& instance, int height, int fps, bool oneShot, std::string& reply) {
  auto* dev = static_cast<IDirect3DDevice9*>(d3d9Device);
  if (!dev) return reply = "no Direct3D device yet", false;
  if (!hook(dev)) return reply = "could not hook Present", false;
  stop();

  IDirect3DSurface9* back = nullptr;
  D3DSURFACE_DESC desc{};
  if (FAILED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back)) || !back) return reply = "no back buffer", false;
  back->GetDesc(&desc);
  back->Release();
  if (height < 0 || height > 4320) return reply = "height must be 0..4320", false;
  // H.264 wants even sizes.
  g.height = (height ? static_cast<UINT>(height) : desc.Height) & ~1u;
  g.width = height ? static_cast<UINT>(static_cast<uint64_t>(desc.Width) * g.height / desc.Height) & ~1u : desc.Width & ~1u;
  if (!g.width || !g.height) return reply = "empty back buffer", false;
  // 4K frames are 33 MB each in a 32-bit process: fewer slots for big ones.
  g.slots = oneShot ? 1 : g.width * g.height > 5'000'000 ? 2 : kMaxFrameSlots;

  const uint32_t stride = g.width * 4;
  const uint64_t size = kFramesOffset + static_cast<uint64_t>(stride) * g.height * g.slots;
  const std::string name = "Local\\fo3withme-devkit-" + instance + "-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(++gGeneration);
  g.mapping = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, static_cast<DWORD>(size >> 32), static_cast<DWORD>(size), name.c_str());
  g.view = g.mapping ? static_cast<uint8_t*>(MapViewOfFile(g.mapping, FILE_MAP_ALL_ACCESS, 0, 0, 0)) : nullptr;
  g.event = CreateEventA(nullptr, FALSE, FALSE, (name + "-ev").c_str());
  if (!g.view || !g.event) {
    stop();
    return reply = "not enough memory for " + std::to_string(size / 1'000'000) + " MB of frames", false;
  }
  auto* header = reinterpret_cast<FrameHeader*>(g.view);
  header->width = g.width;
  header->height = g.height;
  header->stride = stride;
  header->slots = g.slots;
  header->magic = kFramesMagic;

  LARGE_INTEGER freq;
  QueryPerformanceFrequency(&freq);
  g.interval = oneShot || fps <= 0 ? 0 : freq.QuadPart / fps;
  g.next = now();
  g.sequence = 0;
  g.current = 0;
  g.oneShot = oneShot;
  g.on = true;
  reply = std::to_string(g.width) + " " + std::to_string(g.height) + " " + name;
  LOG_INFO("devkit: %s %ux%u (rendered %ux%u)", oneShot ? "screenshot" : "recording", g.width, g.height, desc.Width, desc.Height);
  return true;
}

void stop() {
  if (g.view && !g.oneShot && g.sequence) {
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    const double ms = 1000.0 / static_cast<double>(f.QuadPart) / static_cast<double>(g.sequence);
    LOG_INFO("devkit: recorded %lld of %lld frames drawn, per frame %.1f ms reading back, %.1f ms copying", g.sequence, g.presents, g.readTicks * ms, g.copyTicks * ms);
  }
  g.readTicks = g.copyTicks = g.presents = 0;
  g.on = false;
  releaseSurfaces();
  if (g.view) UnmapViewOfFile(g.view);
  if (g.mapping) CloseHandle(g.mapping);
  if (g.event) CloseHandle(g.event);
  g.view = nullptr;
  g.mapping = g.event = nullptr;
}

}  // namespace devkit::capture
