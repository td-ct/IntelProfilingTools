#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace ipt {

enum class Command {
    menu,
    monitor,
    setup,
    doctor,
    capabilities,
    help,
    version
};

struct Options {
    Command command = Command::menu;
    std::filesystem::path runtimeDir;
    std::filesystem::path configPath;
    std::filesystem::path outputPath;
    std::string format = "table";
    std::string pipeName = R"(\\.\pipe\IntelProfilingTools\telemetry)";
    std::uint32_t intervalMs = 1000;
    std::uint32_t durationSec = 0;
    std::uint32_t avgWindowSec = 5;
    bool once = false;
    bool acceptTerms = false;
    bool force = false;
    bool noPipe = false;
};

struct ParseResult {
    std::optional<Options> options;
    std::string error;
};

ParseResult parseOptions(const std::vector<std::string>& arguments);
std::string usage();

}
