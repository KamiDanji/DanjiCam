#include <danji/core/log.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <sstream>

namespace danji {
namespace {

TEST(Log, WritesToFileSinkAndRespectsLevel) {
    const auto dir = std::filesystem::temp_directory_path() / "danji_log_test";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const auto file = dir / "danji.log";

    log::init({.level = log::Level::Info, .console = false, .debugger = false, .file = file});
    log::debug("hidden {}", 1);
    log::info("visible {}", 2);
    log::shutdown();

    std::ifstream in(file);
    std::stringstream contents;
    contents << in.rdbuf();
    in.close();
    EXPECT_NE(contents.str().find("visible 2"), std::string::npos) << contents.str();
    EXPECT_EQ(contents.str().find("hidden 1"), std::string::npos) << contents.str();

    std::filesystem::remove_all(dir);
}

}  // namespace
}  // namespace danji
