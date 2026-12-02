#include "fo3coop/log.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <chrono>
#include <ctime>
#include <thread>
#endif

#include <cstdarg>
#include <cstdio>
#include <mutex>

namespace fo3coop::log {
namespace {

std::mutex gMutex;
FILE* gFile = nullptr;
bool gEcho = false;

const char* tag(Level l) {
  switch (l) {
    case Level::Debug: return "D";
    case Level::Info: return "I";
    case Level::Warn: return "W";
    case Level::Error: return "E";
  }
  return "?";
}

}  // namespace

void open(const std::filesystem::path& file) {
  std::lock_guard lock(gMutex);
  if (gFile) std::fclose(gFile);
  std::error_code ec;
  std::filesystem::create_directories(file.parent_path(), ec);
#ifdef _WIN32
  gFile = _wfsopen(file.c_str(), L"a", _SH_DENYWR);
#else
  gFile = std::fopen(file.c_str(), "a");
#endif
}

void echoToStdout(bool on) {
  std::lock_guard lock(gMutex);
  gEcho = on;
}

void write(Level level, const char* fmt, ...) {
  char msg[2048];
  va_list args;
  va_start(args, fmt);
  std::vsnprintf(msg, sizeof msg, fmt, args);
  va_end(args);

  char line[2200];
#ifdef _WIN32
  SYSTEMTIME t;
  GetLocalTime(&t);
  std::snprintf(line, sizeof line, "%04u-%02u-%02u %02u:%02u:%02u.%03u [%s] [%5lu] %s\n", t.wYear, t.wMonth, t.wDay, t.wHour,
                t.wMinute, t.wSecond, t.wMilliseconds, tag(level), GetCurrentThreadId(), msg);
#else
  const auto now = std::chrono::system_clock::now();
  const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;
  const std::time_t sec = std::chrono::system_clock::to_time_t(now);
  std::tm t{};
  localtime_r(&sec, &t);
  const auto tid = static_cast<unsigned long>(std::hash<std::thread::id>{}(std::this_thread::get_id()) % 100000u);
  std::snprintf(line, sizeof line, "%04d-%02d-%02d %02d:%02d:%02d.%03lld [%s] [%5lu] %s\n", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday,
                t.tm_hour, t.tm_min, t.tm_sec, static_cast<long long>(ms.count()), tag(level), tid, msg);
#endif

  std::lock_guard lock(gMutex);
  if (gFile) {
    std::fputs(line, gFile);
    std::fflush(gFile);
  }
  if (gEcho) {
    std::fputs(line, stdout);
    std::fflush(stdout);
  }
}

}  // namespace fo3coop::log
