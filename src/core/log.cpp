#include <danji/core/log.h>

#include <spdlog/sinks/msvc_sink.h>
#include <spdlog/sinks/rotating_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>

#include <chrono>
#include <memory>
#include <vector>

namespace danji::log {
namespace {

constexpr std::size_t kMaxFileBytes = 5 * 1024 * 1024;
constexpr std::size_t kMaxFiles = 3;

spdlog::level::level_enum toSpdlog(Level level) noexcept {
    switch (level) {
        case Level::Trace: return spdlog::level::trace;
        case Level::Debug: return spdlog::level::debug;
        case Level::Info: return spdlog::level::info;
        case Level::Warn: return spdlog::level::warn;
        case Level::Error: return spdlog::level::err;
        case Level::Critical: return spdlog::level::critical;
        case Level::Off: return spdlog::level::off;
    }
    return spdlog::level::info;
}

}  // namespace

void init(const Options& options) {
    std::vector<spdlog::sink_ptr> sinks;
    if (options.debugger) {
        sinks.push_back(std::make_shared<spdlog::sinks::msvc_sink_mt>(/*check_debugger_present=*/true));
    }
    if (options.console) {
        sinks.push_back(std::make_shared<spdlog::sinks::stdout_color_sink_mt>());
    }
    if (!options.file.empty()) {
        sinks.push_back(std::make_shared<spdlog::sinks::rotating_file_sink_mt>(
            options.file.string(), kMaxFileBytes, kMaxFiles));
    }

    auto logger = std::make_shared<spdlog::logger>("danji", sinks.begin(), sinks.end());
    logger->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%t] [%l] %v");
    logger->set_level(toSpdlog(options.level));
    logger->flush_on(spdlog::level::warn);
    spdlog::set_default_logger(std::move(logger));
    // Bounded loss on a crash or forced kill: at most ~1 s of info-level lines.
    spdlog::flush_every(std::chrono::seconds(1));
}

void shutdown() noexcept {
    try {
        spdlog::default_logger()->flush();
        spdlog::shutdown();
    } catch (...) {  // NOLINT(bugprone-empty-catch): shutdown must not throw
    }
}

void setLevel(Level level) noexcept {
    spdlog::set_level(toSpdlog(level));
}

}  // namespace danji::log
