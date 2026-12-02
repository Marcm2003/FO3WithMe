#pragma once
#include <filesystem>

// One log per process, line-buffered and flushed per line: if the game crashes, the last line
// written is on disk.
namespace fo3coop::log {

enum class Level { Debug, Info, Warn, Error };

void open(const std::filesystem::path& file);
void echoToStdout(bool on);
void write(Level level, const char* fmt, ...);

}  // namespace fo3coop::log

#define LOG_DEBUG(...) ::fo3coop::log::write(::fo3coop::log::Level::Debug, __VA_ARGS__)
#define LOG_INFO(...) ::fo3coop::log::write(::fo3coop::log::Level::Info, __VA_ARGS__)
#define LOG_WARN(...) ::fo3coop::log::write(::fo3coop::log::Level::Warn, __VA_ARGS__)
#define LOG_ERROR(...) ::fo3coop::log::write(::fo3coop::log::Level::Error, __VA_ARGS__)
