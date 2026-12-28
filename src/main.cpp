#include "app/options.h"
#include "platform/windows/named_pipe_server.h"
#include "platform/windows/runtime_setup.h"
#include "platform/windows/utl_runtime.h"
#include "platform/windows/windows_system.h"
#include "telemetry/aggregator.h"
#include "telemetry/json.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#ifndef IPTO_VERSION
#define IPTO_VERSION "0.1.0"
#endif

namespace {

std::atomic<bool> stopRequested{false};

BOOL WINAPI consoleControlHandler(DWORD event) {
    switch (event) {
        case CTRL_C_EVENT:
        case CTRL_BREAK_EVENT:
        case CTRL_CLOSE_EVENT:
        case CTRL_SHUTDOWN_EVENT:
            stopRequested = true;
            return TRUE;
        default:
            return FALSE;
    }
}

std::string readTextFile(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("Cannot open config file: " +
                                 ipt::win::wideToUtf8(path.wstring()));
    }
    std::ostringstream contents;
    contents << input.rdbuf();
    if (!input.good() && !input.eof()) {
        throw std::runtime_error("Cannot read config file: " +
                                 ipt::win::wideToUtf8(path.wstring()));
    }
    return contents.str();
}

std::string displayValue(const std::optional<double>& value) {
    if (!value) {
        return "n/a";
    }
    std::ostringstream output;
    output << std::fixed << std::setprecision(1) << *value;
    return output.str();
}

void appendRow(std::ostringstream& output, const std::string& name,
               const ipt::DomainSummary& summary) {
    output << std::left << std::setw(12) << name << std::right << std::setw(18)
           << displayValue(summary.temperatureC) << std::setw(14)
           << displayValue(summary.powerW) << std::setw(18)
           << displayValue(summary.utilizationPercent) << '\n';
}

std::string renderTable(const ipt::Snapshot& snapshot) {
    std::ostringstream output;
    output << "Intel Profiling Tools | " << snapshot.timestampUtc << " | sequence "
           << snapshot.sequence << "\n\n";
    output << std::left << std::setw(12) << "Domain" << std::right << std::setw(18)
           << "Temp [C]" << std::setw(14) << "Power [W]" << std::setw(18)
           << "Utilization [%]" << '\n';
    output << std::string(62, '-') << '\n';
    appendRow(output, "platform", snapshot.platform);
    appendRow(output, "cpu", snapshot.cpu);
    appendRow(output, "gpu", snapshot.gpu);
    appendRow(output, "npu", snapshot.npu);
    for (const auto& warning : snapshot.warnings) {
        output << "Warning: " << warning << '\n';
    }
    return output.str();
}

void clearConsole() {
    const HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
    CONSOLE_SCREEN_BUFFER_INFO info{};
    if (output == INVALID_HANDLE_VALUE || !GetConsoleScreenBufferInfo(output, &info)) {
        return;
    }
    const DWORD cells = static_cast<DWORD>(info.dwSize.X) *
                        static_cast<DWORD>(info.dwSize.Y);
    const COORD origin{0, 0};
    DWORD written = 0;
    FillConsoleOutputCharacterW(output, L' ', cells, origin, &written);
    FillConsoleOutputAttribute(output, info.wAttributes, cells, origin, &written);
    SetConsoleCursorPosition(output, origin);
}

void requireRuntime(const std::filesystem::path& runtimeDir) {
    if (!ipt::win::isRuntimeRoot(runtimeDir)) {
        throw std::runtime_error(
            "Intel Unified Telemetry was not found at " +
            ipt::win::wideToUtf8(runtimeDir.wstring()) +
            "; run intel-profiling-tools setup --accept-terms first");
    }
}

void requireAdministrator() {
    if (!ipt::win::isElevated()) {
        throw std::runtime_error(
            "Telemetry collection requires an elevated terminal; restart this command as Administrator");
    }
}

int runSetup(const ipt::Options& options) {
    const auto runtimeDir = ipt::win::resolveRuntimeDir(options);
    std::uint64_t nextProgress = 5ULL * 1024ULL * 1024ULL;
    const auto progress = [&](std::uint64_t total) {
        if (options.format == "table" && total >= nextProgress) {
            std::cout << "Downloaded " << (total / (1024.0 * 1024.0)) << " MiB\n";
            nextProgress = total + 5ULL * 1024ULL * 1024ULL;
        }
    };
    const auto result = ipt::installRuntime(runtimeDir, options.force,
                                            options.acceptTerms, progress);
    if (options.format == "json") {
        std::cout << "{\"runtimeDir\":\""
                  << ipt::escapeJson(ipt::win::wideToUtf8(result.runtimeDir.wstring()))
                  << "\",\"version\":\"" << ipt::escapeJson(result.version)
                  << "\",\"sha256\":\"" << result.sha256 << "\",\"downloaded\":"
                  << (result.downloaded ? "true" : "false") << "}\n";
    } else {
        std::cout << "Runtime ready: "
                  << ipt::win::wideToUtf8(result.runtimeDir.wstring()) << '\n'
                  << "Package version: " << result.version << '\n'
                  << "SHA-256: " << result.sha256 << '\n'
                  << "Downloaded: " << (result.downloaded ? "yes" : "no, existing installation used")
                  << '\n';
    }
    return 0;
}

int runDoctor(const ipt::Options& options) {
    const auto runtimeDir = ipt::win::resolveRuntimeDir(options);
    const auto configPath = options.configPath.empty() ? ipt::win::defaultConfigPath()
                                                       : options.configPath;
    const auto components = ipt::componentStatuses(runtimeDir);
    const bool elevated = ipt::win::isElevated();
    const bool runtimeValid = ipt::win::isRuntimeRoot(runtimeDir);
    const bool configExists = std::filesystem::is_regular_file(configPath);
    const std::string windowsVersion = ipt::win::windowsVersion();

    if (options.format == "json") {
        std::cout << "{\"windowsVersion\":\"" << ipt::escapeJson(windowsVersion)
                  << "\",\"elevated\":" << (elevated ? "true" : "false")
                  << ",\"runtimeDir\":\""
                  << ipt::escapeJson(ipt::win::wideToUtf8(runtimeDir.wstring()))
                  << "\",\"runtimeValid\":" << (runtimeValid ? "true" : "false")
                  << ",\"configPath\":\""
                  << ipt::escapeJson(ipt::win::wideToUtf8(configPath.wstring()))
                  << "\",\"configExists\":" << (configExists ? "true" : "false")
                  << ",\"components\":[";
        for (std::size_t index = 0; index < components.size(); ++index) {
            const auto& component = components[index];
            if (index != 0) {
                std::cout << ',';
            }
            std::cout << "{\"name\":\"" << ipt::escapeJson(component.name)
                      << "\",\"installed\":";
            if (component.installed) {
                std::cout << (*component.installed ? "true" : "false");
            } else {
                std::cout << "null";
            }
            std::cout << ",\"details\":\"" << ipt::escapeJson(component.details)
                      << "\",\"downloadUrl\":\"" << ipt::escapeJson(component.downloadUrl)
                      << "\"}";
        }
        std::cout << "]}\n";
        return elevated && runtimeValid && configExists ? 0 : 5;
    }

    std::cout << "Windows version: " << windowsVersion << '\n'
              << "Elevated: " << (elevated ? "yes" : "no") << '\n'
              << "Runtime directory: " << ipt::win::wideToUtf8(runtimeDir.wstring()) << '\n'
              << "Runtime valid: " << (runtimeValid ? "yes" : "no") << '\n'
              << "Config: " << ipt::win::wideToUtf8(configPath.wstring()) << '\n'
              << "Config exists: " << (configExists ? "yes" : "no") << "\n\nComponents:\n";
    for (const auto& component : components) {
        std::cout << "- " << component.name << ": ";
        if (!component.installed) {
            std::cout << "not checked";
        } else {
            std::cout << (*component.installed ? "found" : "missing");
        }
        std::cout << "\n  " << component.details << "\n  " << component.downloadUrl << '\n';
    }
    if (!elevated) {
        std::cout << "\nRun the terminal as Administrator before monitor or capabilities.\n";
    }
    return elevated && runtimeValid && configExists ? 0 : 5;
}

int runCapabilities(const ipt::Options& options) {
    requireAdministrator();
    const auto runtimeDir = ipt::win::resolveRuntimeDir(options);
    requireRuntime(runtimeDir);
    ipt::UtlRuntime runtime(runtimeDir);
    std::cout << runtime.capabilities() << '\n';
    return 0;
}

int runMonitor(const ipt::Options& options) {
    requireAdministrator();
    const auto runtimeDir = ipt::win::resolveRuntimeDir(options);
    requireRuntime(runtimeDir);
    const auto configPath = options.configPath.empty() ? ipt::win::defaultConfigPath()
                                                       : options.configPath;
    const std::string configJson = readTextFile(configPath);

    ipt::UtlRuntime runtime(runtimeDir);
    const std::string runtimeVersion = runtime.version();
    ipt::TelemetryAggregator aggregator;
    ipt::win::CpuUtilizationMonitor cpuMonitor;
    cpuMonitor.sample();

    std::mutex sampleMutex;
    std::condition_variable sampleCv;
    bool hasSamples = false;
    const auto callback = [&](const std::vector<ipt::MetricSample>& samples) {
        aggregator.ingest(samples);
        {
            std::lock_guard lock(sampleMutex);
            hasSamples = true;
        }
        sampleCv.notify_all();
    };

    std::ofstream outputFile;
    if (!options.outputPath.empty()) {
        outputFile.open(options.outputPath, std::ios::binary | std::ios::app);
        if (!outputFile) {
            throw std::runtime_error("Cannot open JSON Lines output file: " +
                                     ipt::win::wideToUtf8(options.outputPath.wstring()));
        }
    }

    std::unique_ptr<ipt::NamedPipeServer> pipe;
    if (!options.noPipe) {
        pipe = std::make_unique<ipt::NamedPipeServer>(options.pipeName);
        pipe->start();
    }

    stopRequested = false;
    if (!SetConsoleCtrlHandler(consoleControlHandler, TRUE)) {
        throw std::runtime_error("SetConsoleCtrlHandler failed: " +
                                 ipt::win::errorMessage(GetLastError()));
    }

    std::uint64_t sequence = 0;
    std::vector<std::string> additionalWarnings;
    std::string previousPipeError;
    const auto publish = [&] {
        auto snapshot = aggregator.snapshot(++sequence, ipt::win::utcNow(), runtimeVersion);
        auto warnings = runtime.drainWarnings();
        snapshot.warnings = std::move(warnings);
        snapshot.warnings.insert(snapshot.warnings.end(), additionalWarnings.begin(),
                                 additionalWarnings.end());
        additionalWarnings.clear();
        if (pipe) {
            if (const auto error = pipe->lastError(); error && *error != previousPipeError) {
                previousPipeError = *error;
                snapshot.warnings.push_back("Named pipe: " + *error);
            }
        }
        const std::string json = ipt::snapshotToJson(snapshot);
        if (pipe) {
            pipe->publish(json);
        }
        if (outputFile) {
            outputFile << json << '\n';
            outputFile.flush();
        }
        if (options.format == "json") {
            std::cout << json << '\n';
        } else {
            if (!options.once) {
                clearConsole();
            }
            std::cout << renderTable(snapshot) << '\n';
        }
        std::cout.flush();
    };

    int result = 0;
    try {
        runtime.start(configJson, callback);
        const auto started = std::chrono::steady_clock::now();
        if (options.once) {
            const auto deadline = started + std::chrono::seconds(15);
            bool received = false;
            while (!stopRequested && std::chrono::steady_clock::now() < deadline) {
                std::unique_lock lock(sampleMutex);
                received = sampleCv.wait_for(lock, std::chrono::milliseconds(100), [&] {
                    return hasSamples;
                });
                if (received) {
                    break;
                }
            }
            if (!received) {
                additionalWarnings.push_back(
                    "No telemetry samples received within 15 seconds; check drivers and capabilities");
                result = 4;
            }
            aggregator.setCpuUtilization(cpuMonitor.sample());
            publish();
        } else {
            auto nextPublish = started + std::chrono::milliseconds(options.intervalMs);
            bool missingWarningAdded = false;
            while (!stopRequested) {
                const auto now = std::chrono::steady_clock::now();
                if (options.durationSec != 0 &&
                    now - started >= std::chrono::seconds(options.durationSec)) {
                    break;
                }
                if (!missingWarningAdded && aggregator.size() == 0 &&
                    now - started >= std::chrono::seconds(15)) {
                    additionalWarnings.push_back(
                        "No telemetry samples received; check drivers and run capabilities");
                    missingWarningAdded = true;
                }
                if (now >= nextPublish) {
                    aggregator.setCpuUtilization(cpuMonitor.sample());
                    publish();
                    nextPublish = now + std::chrono::milliseconds(options.intervalMs);
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
            if (sequence == 0) {
                aggregator.setCpuUtilization(cpuMonitor.sample());
                publish();
            }
        }
    } catch (...) {
        runtime.stop();
        SetConsoleCtrlHandler(consoleControlHandler, FALSE);
        throw;
    }

    runtime.stop();
    SetConsoleCtrlHandler(consoleControlHandler, FALSE);
    return result;
}

}

int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    try {
        std::vector<std::string> arguments;
        arguments.reserve(argc > 0 ? static_cast<std::size_t>(argc - 1) : 0);
        for (int index = 1; index < argc; ++index) {
            arguments.push_back(ipt::win::wideToUtf8(argv[index]));
        }
        const auto parsed = ipt::parseOptions(arguments);
        if (!parsed.options) {
            std::cerr << "Error: " << parsed.error << "\n\n" << ipt::usage();
            return 2;
        }
        const auto& options = *parsed.options;
        switch (options.command) {
            case ipt::Command::help:
                std::cout << ipt::usage();
                return 0;
            case ipt::Command::version:
                std::cout << "IntelProfilingTools " << IPTO_VERSION << '\n';
                return 0;
            case ipt::Command::setup:
                return runSetup(options);
            case ipt::Command::doctor:
                return runDoctor(options);
            case ipt::Command::capabilities:
                return runCapabilities(options);
            case ipt::Command::monitor:
                return runMonitor(options);
        }
        return 2;
    } catch (const std::exception& error) {
        std::cerr << "Error: " << error.what() << '\n';
        return 1;
    }
}
