#pragma once
#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <thread>

#include "audio.h"

// Screenshots (PNG) and clips (H.264 + AAC in MP4) from the frames a game writes to shared memory
// (fo3coop/devkit_frames.h). `reply` is the plugin's answer to `capture shot|start`.
namespace dk {

using Report = std::function<void(bool ok, const std::string& text)>;  // from a worker thread

// Waits for the one frame and saves it, on a thread of its own.
void saveShot(const std::string& reply, const std::filesystem::path& file, Report report);

bool savePng(const std::filesystem::path& file, const uint8_t* bgrx, uint32_t width, uint32_t height, uint32_t stride);

class Recorder {
 public:
  ~Recorder() { stop(); }
  void start(const std::string& reply, const std::filesystem::path& file, int fps, int megabits, DWORD audioPid, Report report);
  void stop();  // finishes the file
  bool active() const { return active_; }
  double seconds() const { return seconds_; }
  uint32_t frames() const { return frames_; }
  uint32_t dropped() const { return dropped_; }

 private:
  void run(std::string reply, std::filesystem::path file, int fps, int megabits, DWORD audioPid, Report report);
  std::thread thread_;
  std::atomic<bool> stop_{false}, active_{false};
  std::atomic<double> seconds_{0};
  std::atomic<uint32_t> frames_{0}, dropped_{0};
};

}  // namespace dk
