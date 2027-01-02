#pragma once
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <thread>

namespace dk {

constexpr int kAudioRate = 48000, kAudioChannels = 2;

// Mutes one game in the Windows volume mixer. False if it has no sound session yet.
bool muteProcess(DWORD pid, bool mute);

// What one process plays (Windows 10 2004+), 48 kHz 16-bit stereo. `data` runs on its own thread.
class ProcessAudio {
 public:
  using Data = std::function<void(const int16_t* frames, uint32_t count)>;
  ~ProcessAudio() { stop(); }
  bool start(DWORD pid, Data data, std::string& why);
  void stop();

 private:
  void run(DWORD pid, Data data, HANDLE ready, HRESULT* result);
  std::thread thread_;
  std::atomic<bool> stop_{false};
};

}  // namespace dk
