#pragma once
#include <cstdint>

// Development only: the shared memory a game instance fills with its rendered frames for the
// DevKit (client/src/devkit_capture.cpp writes, devkit/src/capture.cpp reads). One mapping:
// FrameHeader, then `slots` frames of height * stride bytes, top row first, 32-bit BGRX.
namespace fo3coop::devkit {

constexpr uint32_t kFramesMagic = 0x4B444F46;  // "FODK"
constexpr uint32_t kMaxFrameSlots = 3;

struct FrameSlot {
  volatile int64_t sequence;  // 1, 2, 3...; 0 while the slot is being written
  int64_t qpc;                // QueryPerformanceCounter when the frame was presented
};

struct FrameHeader {
  uint32_t magic;
  uint32_t width, height, stride;
  uint32_t slots;
  uint32_t reserved;
  volatile int64_t written;  // sequence of the newest complete frame
  FrameSlot slot[kMaxFrameSlots];
};

constexpr uint32_t kFramesOffset = 4096;  // the first frame starts here
static_assert(sizeof(FrameHeader) <= kFramesOffset);

}  // namespace fo3coop::devkit
