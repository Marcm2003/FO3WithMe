#pragma once
#include <cstdint>
#include <deque>
#include <filesystem>
#include <mutex>
#include <string>

namespace dk {

struct LogLine {
  std::string source, text;
  char level;  // D I W E, or ' ' for program output
  unsigned number;
};

// Follows one log file from where it was when the session started (the plugin appends).
struct LogTail {
  std::string source;
  std::filesystem::path file;
  uint64_t start = 0, offset = 0;
  std::string pending;
};

// Every log of the session in one list, newest last.
class Logs {
 public:
  void follow(const std::string& source, const std::filesystem::path& file);
  void unfollow(const std::string& source);
  void poll();
  void add(const std::string& source, const std::string& text, char level = ' ');  // any thread
  void clear();
  // Copies what each log gained during this session, and the DevKit's own list, to `dir`.
  bool save(const std::filesystem::path& dir);

  std::deque<LogLine> lines;  // UI thread
  unsigned total = 0;

 private:
  void push(const std::string& source, std::string text, char level);
  std::deque<LogTail> tails_;
  std::mutex mutex_;
  std::deque<LogLine> incoming_;
  uint64_t lastPoll_ = 0;
};

}  // namespace dk
