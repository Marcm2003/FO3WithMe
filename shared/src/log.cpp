#include "fo3coop/log.h"

#include <windows.h>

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
  gFile = _wfsopen(file.c_str(), L"a", _SH_DENYWR);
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

  SYSTEMTIME t;
  GetLocalTime(&t);
  char line[2200];
  std::snprintf(line, sizeof line, "%04u-%02u-%02u %02u:%02u:%02u.%03u [%s] [%5lu] %s\n", t.wYear, t.wMonth, t.wDay, t.wHour,
                t.wMinute, t.wSecond, t.wMilliseconds, tag(level), GetCurrentThreadId(), msg);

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
