#pragma once
#include <windows.h>

#include <sstream>
#include <string>

#include "fo3coop/devkit_frames.h"

namespace dk {

using namespace fo3coop::devkit;

// The game's side of the shared memory.
struct Frames {
  HANDLE mapping = nullptr, event = nullptr;
  const uint8_t* view = nullptr;
  uint32_t width = 0, height = 0, stride = 0, slots = 0;

  ~Frames() {
    if (view) UnmapViewOfFile(view);
    if (mapping) CloseHandle(mapping);
    if (event) CloseHandle(event);
  }
  const FrameHeader* header() const { return reinterpret_cast<const FrameHeader*>(view); }
  const uint8_t* pixels(int64_t seq) const { return view + kFramesOffset + static_cast<size_t>(seq % slots) * stride * height; }

  bool open(const std::string& reply, std::string& why) {
    std::istringstream s(reply);
    std::string w, h, name;
    s >> w >> h >> name;
    mapping = OpenFileMappingA(FILE_MAP_READ, FALSE, name.c_str());
    event = OpenEventA(SYNCHRONIZE, FALSE, (name + "-ev").c_str());
    view = mapping ? static_cast<const uint8_t*>(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0)) : nullptr;
    if (!view || !event || header()->magic != kFramesMagic) return why = "cannot open the game's frames (error " + std::to_string(GetLastError()) + ")", false;
    width = header()->width, height = header()->height, stride = header()->stride, slots = header()->slots;
    MEMORY_BASIC_INFORMATION info{};
    VirtualQuery(view, &info, sizeof info);
    if (!slots || slots > kMaxFrameSlots || stride < width * 4 || info.RegionSize < kFramesOffset + static_cast<uint64_t>(stride) * height * slots)
      return why = "the game's frames make no sense", false;
    return true;
  }
};

}  // namespace dk
