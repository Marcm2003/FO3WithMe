#include "devkit_capture.h"

#include <windows.h>
#include <d3d9.h>

#include <cstring>
#include <mutex>
#include <vector>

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

constexpr int kTargets = 3;  // frames on their way back from the GPU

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

// One consumer of the frames: the live view, or a recording or screenshot.
struct Stream {
  const char* what = "";
  bool on = false, oneShot = false, skips = false;
  UINT width = 0, height = 0, slots = 0;
  int64_t interval = 0, next = 0, sequence = 0;
  HANDLE mapping = nullptr, event = nullptr;
  uint8_t* view = nullptr;
  std::vector<IDirect3DSurface9*> steps;  // on the way down to the target size
  IDirect3DSurface9* target[kTargets] = {};
  IDirect3DQuery9* done[kTargets] = {};
  int64_t targetQpc[kTargets] = {};  // 0: free
  IDirect3DSurface9* system[kTargets] = {};  // the copies land here while the game goes on
  int places = kTargets, current = 0, oldest = 0;
  int64_t askTicks = 0, readTicks = 0, copyTicks = 0, presents = 0;  // what a stream costs the game, logged when it ends

  void releaseSurfaces() {
    for (auto& t : steps) release(t);
    steps.clear();
    for (auto& t : target) release(t);
    for (auto& q : done) release(q);
    for (auto& t : system) release(t);
    std::memset(targetQpc, 0, sizeof targetQpc);
    current = oldest = 0;
  }

  bool createSurfaces(IDirect3DDevice9* dev, const D3DSURFACE_DESC& back) {
    auto add = [&](UINT w, UINT h, IDirect3DSurface9*& to) { return SUCCEEDED(dev->CreateRenderTarget(w, h, D3DFMT_X8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &to, nullptr)); };
    UINT w = back.Width, h = back.Height;
    // An antialiased back buffer is resolved at its own size first. Then halves: one big step
    // would skip pixels and make text crawl.
    if (back.MultiSampleType != D3DMULTISAMPLE_NONE && !add(w, h, steps.emplace_back(nullptr))) return false;
    while (h / 2 > height) {
      w /= 2, h /= 2;
      if (!add(w, h, steps.emplace_back(nullptr))) return false;
    }
    places = width * height > 5'000'000 ? 2 : kTargets;  // 33 MB each at 4K, in a 32-bit process
    for (int i = 0; i < places; ++i) {
      if (!add(width, height, target[i])) return false;
      if (FAILED(dev->CreateOffscreenPlainSurface(width, height, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &system[i], nullptr))) return false;
      dev->CreateQuery(D3DQUERYTYPE_EVENT, &done[i]);  // without it a frame is read when its place is needed
    }
    return true;
  }

  bool publish(IDirect3DSurface9* from, int64_t qpc) {
    const int64_t t0 = now();
    D3DLOCKED_RECT r{};
    if (FAILED(from->LockRect(&r, nullptr, D3DLOCK_READONLY))) return false;
    const int64_t t1 = now();
    auto* header = reinterpret_cast<FrameHeader*>(view);
    const int64_t seq = ++sequence;
    const UINT index = static_cast<UINT>(seq % slots);
    FrameSlot& slot = header->slot[index];
    slot.sequence = 0;
    MemoryBarrier();
    const size_t stride = header->stride;
    uint8_t* to = view + kFramesOffset + index * stride * height;
    for (UINT y = 0; y < height; ++y) std::memcpy(to + y * stride, static_cast<const uint8_t*>(r.pBits) + y * r.Pitch, stride);
    from->UnlockRect();
    readTicks += t1 - t0;
    copyTicks += now() - t1;
    slot.qpc = qpc;
    MemoryBarrier();
    slot.sequence = seq;
    header->written = seq;
    SetEvent(event);
    return true;
  }

  void publishOldest() {
    publish(system[oldest], targetQpc[oldest]);
    targetQpc[oldest] = 0;
    oldest = (oldest + 1) % places;
  }

  void onPresent(IDirect3DDevice9* dev) {
    if (!on) return;
    ++presents;
    // What the GPU has finished, so nothing waits for it.
    while (targetQpc[oldest] && done[oldest] && done[oldest]->GetData(nullptr, 0, D3DGETDATA_FLUSH) == S_OK) publishOldest();
    const int64_t t = now();
    if (t < next) return;
    // Keep the pace instead of drifting, unless the game is slower than the stream.
    next = next + interval > t ? next + interval : t + interval / 2;
    IDirect3DSurface9* back = nullptr;
    if (FAILED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back)) || !back) return;
    D3DSURFACE_DESC desc{};
    back->GetDesc(&desc);
    if (!system[0] && !createSurfaces(dev, desc)) {
      back->Release();
      LOG_WARN("devkit: no surfaces for the %s, stopped", what);
      return stop();
    }
    if (targetQpc[current]) {  // every place taken: the view skips this frame, a recording waits
      if (skips && done[current]) return back->Release(), void();
      publishOldest();
    }
    HRESULT hr = S_OK;
    IDirect3DSurface9* from = back;
    for (IDirect3DSurface9* step : steps) {
      if (FAILED(hr = dev->StretchRect(from, nullptr, step, nullptr, from == back && desc.MultiSampleType != D3DMULTISAMPLE_NONE ? D3DTEXF_NONE : D3DTEXF_LINEAR))) break;
      from = step;
    }
    if (SUCCEEDED(hr)) hr = dev->StretchRect(from, nullptr, target[current], nullptr, D3DTEXF_LINEAR);
    back->Release();
    if (FAILED(hr)) {
      LOG_WARN("devkit: StretchRect failed (%08lX), %s stopped", static_cast<unsigned long>(hr), what);
      return stop();
    }
    const int64_t asked = now();
    if (FAILED(dev->GetRenderTargetData(target[current], system[current]))) return;
    askTicks += now() - asked;
    targetQpc[current] = t;
    if (oneShot) {
      publish(system[current], t);
      on = false;  // the mapping stays until the next start() or stop(), for the DevKit to read
      releaseSurfaces();
      return;
    }
    if (done[current]) done[current]->Issue(D3DISSUE_END);
    current = (current + 1) % places;
  }

  void stop() {
    if (view && !oneShot && sequence) {
      LARGE_INTEGER f;
      QueryPerformanceFrequency(&f);
      const double ms = 1000.0 / static_cast<double>(f.QuadPart) / static_cast<double>(sequence);
      LOG_INFO("devkit: %s %ux%u, %lld of %lld frames drawn, per frame %.1f ms asking, %.1f ms waiting, %.1f ms copying", what, width, height, sequence, presents, askTicks * ms, readTicks * ms, copyTicks * ms);
    }
    askTicks = readTicks = copyTicks = presents = 0;
    on = false;
    releaseSurfaces();
    if (view) UnmapViewOfFile(view);
    if (mapping) CloseHandle(mapping);
    if (event) CloseHandle(event);
    view = nullptr;
    mapping = event = nullptr;
  }
};

Stream gStreams[2];  // by Use
unsigned gGeneration = 0;
std::recursive_mutex gMutex;  // the game may present from its loading thread

void onPresent(IDirect3DDevice9* dev) {
  std::lock_guard lock(gMutex);
  for (Stream& s : gStreams) s.onPresent(dev);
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
  std::lock_guard lock(gMutex);
  for (Stream& s : gStreams) s.releaseSurfaces();  // default-pool surfaces would make Reset fail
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

bool start(Use use, void* d3d9Device, const std::string& instance, int height, int fps, bool oneShot, std::string& reply) {
  auto* dev = static_cast<IDirect3DDevice9*>(d3d9Device);
  if (!dev) return reply = "no Direct3D device yet", false;
  if (!hook(dev)) return reply = "could not hook Present", false;
  std::lock_guard lock(gMutex);
  Stream& g = gStreams[static_cast<int>(use)];
  g.stop();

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
    g.stop();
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
  g.oneShot = oneShot;
  g.skips = use == Use::View;
  g.what = use == Use::View ? "live view" : oneShot ? "screenshot" : "recording";
  g.on = true;
  reply = std::to_string(g.width) + " " + std::to_string(g.height) + " " + name;
  LOG_INFO("devkit: %s %ux%u (rendered %ux%u)", g.what, g.width, g.height, desc.Width, desc.Height);
  return true;
}

void stop(Use use) {
  std::lock_guard lock(gMutex);
  gStreams[static_cast<int>(use)].stop();
}

}  // namespace devkit::capture
