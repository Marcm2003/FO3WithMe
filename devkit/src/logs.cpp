#include "logs.h"

#include <windows.h>

#include <fstream>

namespace dk {
namespace {

constexpr size_t kMaxLines = 20000;

// "2027-01-02 12:34:56.789 [I] [ 1234] text" -> level
char levelOf(const std::string& line) {
  const size_t at = line.find(" [");
  return at != std::string::npos && at < 30 && at + 3 < line.size() && line[at + 3] == ']' ? line[at + 2] : ' ';
}

// The plugin keeps its log open for writing.
HANDLE openShared(const std::filesystem::path& file) {
  return CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
}

std::string readFrom(const std::filesystem::path& file, uint64_t& offset, size_t most) {
  std::string out;
  HANDLE h = openShared(file);
  if (h == INVALID_HANDLE_VALUE) return out;
  LARGE_INTEGER size{}, at{};
  GetFileSizeEx(h, &size);
  if (static_cast<uint64_t>(size.QuadPart) < offset) offset = 0;  // rewritten
  const uint64_t left = size.QuadPart - offset;
  out.resize(static_cast<size_t>(left < most ? left : most));
  at.QuadPart = static_cast<LONGLONG>(offset);
  DWORD got = 0;
  if (out.empty() || !SetFilePointerEx(h, at, nullptr, FILE_BEGIN) || !ReadFile(h, out.data(), static_cast<DWORD>(out.size()), &got, nullptr)) got = 0;
  CloseHandle(h);
  out.resize(got);
  offset += got;
  return out;
}

}  // namespace

void Logs::follow(const std::string& source, const std::filesystem::path& file) {
  unfollow(source);
  LogTail t{source, file, 0, 0, {}};
  std::error_code ec;
  const auto size = std::filesystem::file_size(file, ec);
  t.start = t.offset = ec ? 0 : size;
  tails_.push_back(std::move(t));
}

void Logs::unfollow(const std::string& source) {
  std::erase_if(tails_, [&](const LogTail& t) { return t.source == source; });
}

void Logs::push(const std::string& source, std::string text, char level) {
  lines.push_back({source, std::move(text), level, ++total});
  if (lines.size() > kMaxLines) lines.pop_front();
}

void Logs::poll() {
  {
    std::lock_guard lock(mutex_);
    for (auto& l : incoming_) push(l.source, std::move(l.text), l.level);
    incoming_.clear();
  }
  const uint64_t now = GetTickCount64();
  if (now - lastPoll_ < 150) return;
  lastPoll_ = now;
  for (auto& t : tails_) {
    t.pending += readFrom(t.file, t.offset, 256 * 1024);
    size_t from = 0;
    for (size_t nl; (nl = t.pending.find('\n', from)) != std::string::npos; from = nl + 1) {
      std::string line = t.pending.substr(from, nl - from);
      if (!line.empty() && line.back() == '\r') line.pop_back();
      const char level = levelOf(line);
      push(t.source, std::move(line), level);
    }
    t.pending.erase(0, from);
  }
}

void Logs::add(const std::string& source, const std::string& text, char level) {
  std::lock_guard lock(mutex_);
  incoming_.push_back({source, text, level, 0});
}

void Logs::clear() { lines.clear(); }

bool Logs::save(const std::filesystem::path& dir) {
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  for (auto& t : tails_) {
    std::ofstream out(dir / t.file.filename(), std::ios::binary);
    uint64_t at = t.start;
    for (std::string chunk; !(chunk = readFrom(t.file, at, 1 << 20)).empty();) out << chunk;
  }
  std::ofstream all(dir / "devkit.log", std::ios::binary);
  for (const auto& l : lines) all << l.source << " | " << l.text << "\n";
  return static_cast<bool>(all);
}

}  // namespace dk
