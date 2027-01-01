#include "app/options.h"

#include <charconv>
#include <set>
#include <string_view>

namespace ipt {
namespace {

ParseResult failure(std::string message) {
    return ParseResult{std::nullopt, std::move(message)};
}

std::string commandName(Command command) {
    switch (command) {
        case Command::menu: return "menu";
        case Command::monitor: return "monitor";
        case Command::setup: return "setup";
        case Command::doctor: return "doctor";
        case Command::capabilities: return "capabilities";
        case Command::help: return "help";
        case Command::version: return "version";
    }
    return "monitor";
}

std::optional<Command> parseCommand(const std::string& value) {
    if (value == "menu") return Command::menu;
    if (value == "monitor") return Command::monitor;
    if (value == "setup") return Command::setup;
    if (value == "doctor") return Command::doctor;
    if (value == "capabilities") return Command::capabilities;
    if (value == "help") return Command::help;
    if (value == "version") return Command::version;
    return std::nullopt;
}

std::optional<std::uint32_t> parseUint(const std::string& value) {
    std::uint32_t result = 0;
    const auto* begin = value.data();
    const auto* end = value.data() + value.size();
    const auto parsed = std::from_chars(begin, end, result);
    if (parsed.ec != std::errc() || parsed.ptr != end) {
        return std::nullopt;
    }
    return result;
}

}

ParseResult parseOptions(const std::vector<std::string>& arguments) {
    Options options;
    std::size_t index = 0;
    if (!arguments.empty() && !arguments.front().empty() && arguments.front().front() != '-') {
        const auto command = parseCommand(arguments.front());
        if (!command) {
            return failure("Unknown command: " + arguments.front());
        }
        options.command = *command;
        index = 1;
    } else if (!arguments.empty()) {
        // Options without an explicit command keep the monitor default.
        options.command = Command::monitor;
    }

    std::set<std::string> seen;
    while (index < arguments.size()) {
        const std::string argument = arguments[index++];
        if (argument == "--help" || argument == "-h") {
            options.command = Command::help;
            return ParseResult{options, {}};
        }
        if (argument == "--version") {
            options.command = Command::version;
            return ParseResult{options, {}};
        }

        auto valueFor = [&](const std::string&) -> std::optional<std::string> {
            if (index >= arguments.size()) {
                return std::nullopt;
            }
            return arguments[index++];
        };

        if (argument == "--accept-terms") {
            options.acceptTerms = true;
            seen.insert(argument);
        } else if (argument == "--force") {
            options.force = true;
            seen.insert(argument);
        } else if (argument == "--once") {
            options.once = true;
            seen.insert(argument);
        } else if (argument == "--no-pipe") {
            options.noPipe = true;
            seen.insert(argument);
        } else if (argument == "--runtime-dir" || argument == "--config" ||
                   argument == "--interval-ms" || argument == "--duration-sec" ||
                   argument == "--avg-window-sec" || argument == "--format" ||
                   argument == "--output" || argument == "--pipe") {
            const auto value = valueFor(argument);
            if (!value) {
                return failure("Missing value for " + argument);
            }
            seen.insert(argument);
            if (argument == "--runtime-dir") {
                options.runtimeDir = *value;
            } else if (argument == "--config") {
                options.configPath = *value;
            } else if (argument == "--output") {
                options.outputPath = *value;
            } else if (argument == "--format") {
                options.format = *value;
            } else if (argument == "--pipe") {
                options.pipeName = *value;
            } else if (argument == "--interval-ms") {
                const auto parsed = parseUint(*value);
                if (!parsed || *parsed < 100 || *parsed > 60000) {
                    return failure("--interval-ms must be between 100 and 60000");
                }
                options.intervalMs = *parsed;
            } else if (argument == "--duration-sec") {
                const auto parsed = parseUint(*value);
                if (!parsed || *parsed > 86400) {
                    return failure("--duration-sec must be between 0 and 86400");
                }
                options.durationSec = *parsed;
            } else if (argument == "--avg-window-sec") {
                const auto parsed = parseUint(*value);
                if (!parsed || *parsed < 1 || *parsed > 3600) {
                    return failure("--avg-window-sec must be between 1 and 3600");
                }
                options.avgWindowSec = *parsed;
            }
        } else {
            return failure("Unknown option: " + argument);
        }
    }

    std::set<std::string> allowed;
    switch (options.command) {
        case Command::menu:
            break;
        case Command::monitor:
            allowed = {"--runtime-dir", "--config", "--interval-ms", "--duration-sec",
                       "--avg-window-sec", "--format", "--output", "--pipe", "--once",
                       "--no-pipe"};
            break;
        case Command::setup:
            allowed = {"--runtime-dir", "--accept-terms", "--force", "--format"};
            break;
        case Command::doctor:
            allowed = {"--runtime-dir", "--format"};
            break;
        case Command::capabilities:
            allowed = {"--runtime-dir"};
            break;
        case Command::help:
        case Command::version:
            break;
    }

    for (const auto& option : seen) {
        if (!allowed.contains(option)) {
            return failure(option + " is not valid for " + commandName(options.command));
        }
    }
    if (options.format != "table" && options.format != "json") {
        return failure("--format must be table or json");
    }
    if (options.once && seen.contains("--duration-sec")) {
        return failure("--once and --duration-sec cannot be combined");
    }
    if (options.noPipe && seen.contains("--pipe")) {
        return failure("--no-pipe and --pipe cannot be combined");
    }
    if (options.pipeName.empty() || options.pipeName.find_first_of("\r\n") != std::string::npos) {
        return failure("--pipe requires a valid non-empty pipe name");
    }

    return ParseResult{options, {}};
}

std::string usage() {
    return R"(Intel Profiling Tools for Windows 11 x64

Usage:
  intel-profiling-tools            Interactive menu (Enabler, Display)
  intel-profiling-tools [monitor] [options]
  intel-profiling-tools setup --accept-terms [--runtime-dir PATH] [--force]
  intel-profiling-tools doctor [--runtime-dir PATH] [--format table|json]
  intel-profiling-tools capabilities [--runtime-dir PATH]

Monitor options:
  --runtime-dir PATH     Intel Unified Telemetry package root
  --config PATH          Custom UTL JSON configuration
  --interval-ms N        Display/export interval, 100..60000 (default: 1000)
  --duration-sec N       Stop after N seconds; 0 runs until Ctrl+C
  --avg-window-sec N     Averaging window for displayed values, 1..3600 (default: 5)
  --once                 Publish one snapshot after the first samples
  --format table|json    Live table or JSON Lines on stdout (default: table)
  --output PATH          Also append JSON Lines to PATH
  --pipe NAME            Local pipe name (default: \\.\pipe\IntelProfilingTools\telemetry)
  --no-pipe              Disable the named-pipe server

Live display: press Q, ESC, 0 or Ctrl+C to stop.

Setup options:
  --accept-terms         Accept Intel's download privacy notice and terms
  --force                Replace an existing validated runtime installation
  --format table|json    Setup result format

Environment:
  INTEL_UTL_ROOT         Runtime package root when --runtime-dir is omitted
  IPTO_CONFIG            Config path when --config is omitted

GUI:
  intel-profiling-tools-gui.exe accepts monitor options except --once and --format json.
)";
}

}
