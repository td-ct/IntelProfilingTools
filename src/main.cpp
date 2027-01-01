#include "app/options.h"
#include "platform/windows/named_pipe_server.h"
#include "platform/windows/runtime_setup.h"
#include "platform/windows/utl_runtime.h"
#include "platform/windows/windows_system.h"
#include "telemetry/aggregator.h"
#include "telemetry/json.h"
#include "telemetry/metric_mapper.h"

#include <windows.h>
#include <conio.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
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

std::string displayValue(const std::optional<double>& value, bool supported,
                         bool& starUsed, int precision = 1) {
    if (!value) {
        if (supported) {
            starUsed = true;
            return "0.0*";
        }
        return "n/a";
    }
    std::ostringstream output;
    output << std::fixed << std::setprecision(precision) << *value;
    return output.str();
}

std::string displayFrequency(const std::optional<double>& mean,
                             const std::optional<double>& maximum, bool supported,
                             bool& starUsed) {
    if (!mean || !maximum) {
        if (supported) {
            starUsed = true;
            return "0.0*";
        }
        return "n/a";
    }
    std::ostringstream output;
    output << std::fixed << std::setprecision(0) << *mean << '/' << *maximum;
    return output.str();
}

void appendRow(std::ostringstream& output, const std::string& name,
               const ipt::DomainSummary& summary, bool& starUsed) {
    output << std::left << std::setw(12) << name
           << std::right << std::setw(9)
           << displayValue(summary.temperatureC, summary.supported.temperature, starUsed)
           << std::setw(8)
           << displayValue(summary.powerW, summary.supported.power, starUsed)
           << std::setw(12)
           << displayValue(summary.energyWh, summary.supported.power, starUsed, 3)
           << std::setw(8)
           << displayValue(summary.utilizationPercent, summary.supported.utilization, starUsed)
           << std::setw(15)
           << displayValue(summary.utilizationSinceStartPercent,
                           summary.supported.utilization, starUsed)
           << std::setw(11)
           << displayFrequency(summary.frequencyMHzMean, summary.frequencyMHzMax,
                               summary.supported.frequency, starUsed)
           << '\n';
}

std::string renderTable(const ipt::Snapshot& snapshot) {
    std::ostringstream output;
    output << "Intel Profiling Tools | " << snapshot.timestampUtc << " | sequence "
           << snapshot.sequence << "\n\n";
    output << std::left << std::setw(12) << "Domain"
           << std::right << std::setw(9) << "Temp [C]"
           << std::setw(8) << "Pwr [W]"
           << std::setw(12) << "Energy [Wh]"
           << std::setw(8) << "Util [%]"
           << std::setw(15) << "Util start [%]"
           << std::setw(11) << "Freq [MHz]" << '\n';
    output << std::string(75, '-') << '\n';
    bool starUsed = false;
    appendRow(output, "platform", snapshot.platform, starUsed);
    appendRow(output, "cpu", snapshot.cpu, starUsed);
    appendRow(output, "gpu", snapshot.gpu, starUsed);
    appendRow(output, "npu", snapshot.npu, starUsed);
    if (starUsed) {
        output << "* supported, currently no sample\n";
    }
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

bool consoleInputAvailable() {
    const HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    if (input == INVALID_HANDLE_VALUE) {
        return false;
    }
    DWORD mode = 0;
    return GetConsoleMode(input, &mode) != 0;
}

// Returns the pressed key as lowercase character, 27 for ESC, or 'q' on EOF.
// Falls back to line-based reading when stdin is redirected.
int readKey() {
    if (!consoleInputAvailable()) {
        std::string line;
        if (!std::getline(std::cin, line)) {
            return 'q';
        }
        for (const char c : line) {
            if (!std::isspace(static_cast<unsigned char>(c))) {
                return std::tolower(static_cast<unsigned char>(c));
            }
        }
        return 0;
    }
    const int key = _getch();
    if (key == 0 || key == 0xE0) {
        if (_kbhit()) {
            _getch(); // discard the extended code of special keys
        }
        return 0;
    }
    if (key == 27) {
        return 27;
    }
    return std::tolower(key);
}

// Non-blocking check for Q/ESC while the live display is running.
bool quitKeyPressed() {
    if (!consoleInputAvailable()) {
        return false;
    }
    while (_kbhit()) {
        const int key = _getch();
        if (key == 0 || key == 0xE0) {
            if (_kbhit()) {
                _getch();
            }
            continue;
        }
        if (key == 27 || key == 'q' || key == 'Q' || key == '0') {
            return true;
        }
    }
    return false;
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
    aggregator.setAverageWindow(std::chrono::seconds(options.avgWindowSec));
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
    ipt::SupportMap support;
    try {
        support = ipt::supportFromCapabilities(runtime.capabilities());
    } catch (const std::exception& error) {
        additionalWarnings.push_back(std::string("Capabilities query failed: ") + error.what());
    }
    const auto publish = [&] {
        auto snapshot = aggregator.snapshot(++sequence, ipt::win::utcNow(), runtimeVersion);
        // Supported-flags (and thus the 0.0* display) only once data is actually flowing.
        if (!snapshot.metrics.empty()) {
            snapshot.platform.supported = support.platform;
            snapshot.cpu.supported = support.cpu;
            snapshot.gpu.supported = support.gpu;
            snapshot.npu.supported = support.npu;
        }
        auto warnings = runtime.drainWarnings();
        snapshot.warnings.insert(snapshot.warnings.end(), warnings.begin(), warnings.end());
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
            bool quitByKey = false;
            while (!stopRequested && std::chrono::steady_clock::now() < deadline) {
                if (quitKeyPressed()) {
                    quitByKey = true;
                    break;
                }
                std::unique_lock lock(sampleMutex);
                received = sampleCv.wait_for(lock, std::chrono::milliseconds(100), [&] {
                    return hasSamples;
                });
                if (received) {
                    break;
                }
            }
            if (!received && !quitByKey) {
                additionalWarnings.push_back(
                    "No telemetry samples received within 15 seconds; check drivers and capabilities");
                result = 4;
            }
            aggregator.setCpuUtilization(cpuMonitor.sample());
            publish();
        } else {
            // Warm-up: wait for the first samples before rendering the first table.
            if (options.format == "table") {
                std::cout << "Waiting for first telemetry samples (max 15 s, Q/ESC/0 to cancel)...\n"
                          << std::flush;
            }
            const auto warmupDeadline = started + std::chrono::seconds(15);
            while (!stopRequested && std::chrono::steady_clock::now() < warmupDeadline) {
                if (quitKeyPressed()) {
                    stopRequested = true;
                    break;
                }
                std::unique_lock lock(sampleMutex);
                if (sampleCv.wait_for(lock, std::chrono::milliseconds(100),
                                      [&] { return hasSamples; })) {
                    break;
                }
            }
            auto nextPublish = std::chrono::steady_clock::now();
            bool missingWarningAdded = false;
            while (!stopRequested) {
                if (quitKeyPressed()) {
                    break;
                }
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
            if (sequence == 0 && !stopRequested) {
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

void runEnablerMenu() {
    for (;;) {
        std::cout << "\nEnabler\n\n"
                  << "[I] Install Intel Unified Telemetry runtime\n"
                  << "[S] System check (doctor)\n"
                  << "[C] Capabilities (available metrics)\n"
                  << "[B]/[Esc]/[0] Back\n\n"
                  << "Selection: " << std::flush;
        switch (readKey()) {
            case 'i': {
                std::cout << "The download requires accepting Intel's privacy notice and terms.\n"
                          << "Continue? [y/n] " << std::flush;
                if (readKey() != 'y') {
                    std::cout << "Installation cancelled.\n";
                    break;
                }
                ipt::Options options;
                options.command = ipt::Command::setup;
                options.acceptTerms = true;
                std::cout << '\n';
                runSetup(options);
                break;
            }
            case 's': {
                ipt::Options options;
                options.command = ipt::Command::doctor;
                std::cout << '\n';
                runDoctor(options);
                break;
            }
            case 'c': {
                ipt::Options options;
                options.command = ipt::Command::capabilities;
                std::cout << '\n';
                runCapabilities(options);
                break;
            }
            case 'b':
            case 'q':
            case '0':
            case 27:
                return;
            default:
                std::cout << "Unknown selection.\n";
                break;
        }
    }
}

int runMenu() {
    if (!ipt::win::isElevated()) {
        std::cout << "Note: this terminal is not elevated; Display and Capabilities "
                     "require an Administrator terminal.\n";
    }
    std::uint32_t avgWindowSec = 5;
    static constexpr std::array<std::uint32_t, 5> windowPresets{1, 5, 15, 60, 300};
    for (;;) {
        std::cout << "\nIntel Profiling Tools " << IPTO_VERSION << "\n\n"
                  << "[E] Enabler  - install or check the Intel Unified Telemetry runtime\n"
                  << "[D] Display  - show live telemetry\n"
                  << "[A] Avg window: " << avgWindowSec << "s (cycle 1/5/15/60/300)\n"
                  << "[Q]/[Esc]/[0] Quit\n\n"
                  << "Selection: " << std::flush;
        try {
            switch (readKey()) {
                case 'e':
                    runEnablerMenu();
                    break;
                case 'a': {
                    std::size_t index = 0;
                    for (std::size_t i = 0; i < windowPresets.size(); ++i) {
                        if (windowPresets[i] == avgWindowSec) {
                            index = i;
                            break;
                        }
                    }
                    avgWindowSec = windowPresets[(index + 1) % windowPresets.size()];
                    break;
                }
                case 'd': {
                    ipt::Options options;
                    options.command = ipt::Command::monitor;
                    options.avgWindowSec = avgWindowSec;
                    std::cout << "\nLive telemetry - press Q, ESC or 0 to return to the menu.\n\n";
                    runMonitor(options);
                    break;
                }
                case 'q':
                case '0':
                case 27:
                    return 0;
                default:
                    std::cout << "Unknown selection.\n";
                    break;
            }
        } catch (const std::exception& error) {
            std::cerr << "Error: " << error.what() << '\n';
        }
    }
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
            case ipt::Command::menu:
                return runMenu();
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
