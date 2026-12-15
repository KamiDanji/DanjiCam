// Danji Cam — logging facade over spdlog.
// Contract: see docs/api/core.md. Safe to call from any thread.
#pragma once

#include <spdlog/spdlog.h>

#include <cstdint>
#include <filesystem>
#include <utility>

namespace danji::log {

enum class Level : std::uint8_t { Trace, Debug, Info, Warn, Error, Critical, Off };

struct Options {
    Level                 level = Level::Info;
    bool                  console = false;     // stdout (tests, tools)
    bool                  debugger = true;     // OutputDebugString
    std::filesystem::path file;                // rotating log file; empty = none
};

// Installs the default logger. Call once at startup, before worker threads exist.
// Logging before init() goes to spdlog's default console logger.
void init(const Options& options);

// Flushes and drops all sinks. Call once at shutdown, after worker threads joined.
void shutdown() noexcept;

void setLevel(Level level) noexcept;

template <class... Args>
void trace(spdlog::format_string_t<Args...> fmt, Args&&... args) {
    spdlog::trace(fmt, std::forward<Args>(args)...);
}
template <class... Args>
void debug(spdlog::format_string_t<Args...> fmt, Args&&... args) {
    spdlog::debug(fmt, std::forward<Args>(args)...);
}
template <class... Args>
void info(spdlog::format_string_t<Args...> fmt, Args&&... args) {
    spdlog::info(fmt, std::forward<Args>(args)...);
}
template <class... Args>
void warn(spdlog::format_string_t<Args...> fmt, Args&&... args) {
    spdlog::warn(fmt, std::forward<Args>(args)...);
}
template <class... Args>
void error(spdlog::format_string_t<Args...> fmt, Args&&... args) {
    spdlog::error(fmt, std::forward<Args>(args)...);
}
template <class... Args>
void critical(spdlog::format_string_t<Args...> fmt, Args&&... args) {
    spdlog::critical(fmt, std::forward<Args>(args)...);
}

}  // namespace danji::log
