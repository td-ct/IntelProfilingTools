#include "app/options.h"
#include "platform/windows/named_pipe_server.h"
#include "platform/windows/utl_runtime.h"
#include "platform/windows/windows_system.h"
#include "telemetry/aggregator.h"
#include "telemetry/json.h"

#include <windows.h>
#include <shellapi.h>

#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#ifndef IPTO_VERSION
#define IPTO_VERSION "0.1.0"
#endif

namespace {

struct GuiState {
    ipt::Options options;
    std::filesystem::path runtimeDir;
    std::filesystem::path configPath;
    ipt::TelemetryAggregator aggregator;
    ipt::win::CpuUtilizationMonitor cpuMonitor;
    std::unique_ptr<ipt::UtlRuntime> runtime;
    std::unique_ptr<ipt::NamedPipeServer> pipe;
    std::ofstream outputFile;
    std::uint64_t sequence = 0;
    std::string runtimeVersion;
    std::vector<std::string> additionalWarnings;
    std::string previousPipeError;
    bool missingWarningAdded = false;
    std::chrono::steady_clock::time_point started;
    HWND heading = nullptr;
    HWND warnings = nullptr;
    std::array<HWND, 12> values{};
    HFONT font = nullptr;

    ~GuiState() {
        if (runtime) {
            runtime->stop();
        }
        pipe.reset();
        if (font != nullptr) {
            DeleteObject(font);
        }
    }
};

std::string readTextFile(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("Cannot open config file: " +
                                 ipt::win::wideToUtf8(path.wstring()));
    }
    std::ostringstream contents;
    contents << input.rdbuf();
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

void setText(HWND window, const std::string& value) {
    const std::wstring wide = ipt::win::utf8ToWide(value);
    SetWindowTextW(window, wide.c_str());
}

HWND createStatic(HWND parent, HFONT font, const std::wstring& text,
                  int x, int y, int width, int height) {
    HWND control = CreateWindowExW(0, L"STATIC", text.c_str(),
                                   WS_CHILD | WS_VISIBLE | SS_LEFT,
                                   x, y, width, height, parent, nullptr,
                                   GetModuleHandleW(nullptr), nullptr);
    if (control != nullptr && font != nullptr) {
        SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    }
    return control;
}

void updateSnapshot(HWND window, GuiState& state) {
    const auto now = std::chrono::steady_clock::now();
    if (!state.missingWarningAdded && state.aggregator.size() == 0 &&
        now - state.started >= std::chrono::seconds(15)) {
        state.additionalWarnings.push_back(
            "No telemetry samples received; check drivers and run capabilities");
        state.missingWarningAdded = true;
    }

    state.aggregator.setCpuUtilization(state.cpuMonitor.sample());
    auto snapshot = state.aggregator.snapshot(++state.sequence,
                                              ipt::win::utcNow(), state.runtimeVersion);
    auto warnings = state.runtime->drainWarnings();
    snapshot.warnings = std::move(warnings);
    snapshot.warnings.insert(snapshot.warnings.end(), state.additionalWarnings.begin(),
                             state.additionalWarnings.end());
    state.additionalWarnings.clear();
    if (state.pipe) {
        if (const auto error = state.pipe->lastError();
            error && *error != state.previousPipeError) {
            state.previousPipeError = *error;
            snapshot.warnings.push_back("Named pipe: " + *error);
        }
    }

    const std::string json = ipt::snapshotToJson(snapshot);
    if (state.pipe) {
        state.pipe->publish(json);
    }
    if (state.outputFile) {
        state.outputFile << json << '\n';
        state.outputFile.flush();
    }

    std::ostringstream heading;
    heading << "Intel Profiling Tools | " << snapshot.timestampUtc << " | sequence "
            << snapshot.sequence;
    setText(state.heading, heading.str());

    const std::array<ipt::DomainSummary, 4> domains = {
        snapshot.platform, snapshot.cpu, snapshot.gpu, snapshot.npu
    };
    for (std::size_t row = 0; row < domains.size(); ++row) {
        setText(state.values[row * 3], displayValue(domains[row].temperatureC));
        setText(state.values[row * 3 + 1], displayValue(domains[row].powerW));
        setText(state.values[row * 3 + 2], displayValue(domains[row].utilizationPercent));
    }

    std::ostringstream warningText;
    bool firstWarning = true;
    for (const auto& warning : snapshot.warnings) {
        if (!firstWarning) {
            warningText << '\n';
        }
        firstWarning = false;
        warningText << warning;
    }
    setText(state.warnings, warningText.str());

    if (state.options.durationSec != 0 &&
        now - state.started >= std::chrono::seconds(state.options.durationSec)) {
        PostMessageW(window, WM_CLOSE, 0, 0);
    }
}

LRESULT CALLBACK windowProcImpl(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_CREATE) {
        const auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        auto* state = static_cast<GuiState*>(create->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));

        state->heading = createStatic(window, state->font, L"Waiting for telemetry...",
                                      16, 12, 608, 26);
        createStatic(window, state->font, L"Domain", 16, 50, 140, 24);
        createStatic(window, state->font, L"Temp [C]", 170, 50, 140, 24);
        createStatic(window, state->font, L"Power [W]", 330, 50, 120, 24);
        createStatic(window, state->font, L"Utilization [%]", 470, 50, 150, 24);

        const std::array<std::wstring, 4> names = {L"platform", L"cpu", L"gpu", L"npu"};
        for (std::size_t row = 0; row < names.size(); ++row) {
            const int y = 85 + static_cast<int>(row) * 35;
            createStatic(window, state->font, names[row], 16, y, 140, 25);
            for (std::size_t column = 0; column < 3; ++column) {
                const int x = column == 0 ? 170 : (column == 1 ? 330 : 470);
                state->values[row * 3 + column] = createStatic(
                    window, state->font, L"n/a", x, y, column == 2 ? 150 : 120, 25);
            }
        }
        state->warnings = createStatic(window, state->font, L"", 16, 235, 608, 70);
        return 0;
    }

    auto* state = reinterpret_cast<GuiState*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (state == nullptr) {
        return DefWindowProcW(window, message, wParam, lParam);
    }

    switch (message) {
        case WM_TIMER:
            updateSnapshot(window, *state);
            return 0;
        case WM_CLOSE:
            KillTimer(window, 1);
            state->runtime->stop();
            DestroyWindow(window);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(window, message, wParam, lParam);
    }
}

LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    try {
        return windowProcImpl(window, message, wParam, lParam);
    } catch (const std::exception& error) {
        MessageBoxA(window, error.what(), "Intel Profiling Tools", MB_OK | MB_ICONERROR);
        PostQuitMessage(1);
        return 0;
    } catch (...) {
        MessageBoxA(window, "Unknown GUI error", "Intel Profiling Tools",
                    MB_OK | MB_ICONERROR);
        PostQuitMessage(1);
        return 0;
    }
}

std::vector<std::string> commandLineArguments() {
    int count = 0;
    LPWSTR* arguments = CommandLineToArgvW(GetCommandLineW(), &count);
    if (arguments == nullptr) {
        throw std::runtime_error("CommandLineToArgvW failed: " +
                                 ipt::win::errorMessage(GetLastError()));
    }
    std::vector<std::string> result;
    try {
        for (int index = 1; index < count; ++index) {
            result.push_back(ipt::win::wideToUtf8(arguments[index]));
        }
    } catch (...) {
        LocalFree(arguments);
        throw;
    }
    LocalFree(arguments);
    return result;
}

void initialize(GuiState& state, const ipt::Options& options) {
    if (!ipt::win::isElevated()) {
        throw std::runtime_error("Restart the GUI as Administrator to collect telemetry");
    }
    state.options = options;
    state.runtimeDir = ipt::win::resolveRuntimeDir(options);
    if (!ipt::win::isRuntimeRoot(state.runtimeDir)) {
        throw std::runtime_error(
            "Intel Unified Telemetry is missing; run intel-profiling-tools.exe setup --accept-terms first");
    }
    state.configPath = options.configPath.empty() ? ipt::win::defaultConfigPath()
                                                  : options.configPath;
    const std::string config = readTextFile(state.configPath);

    state.runtime = std::make_unique<ipt::UtlRuntime>(state.runtimeDir);
    state.runtimeVersion = state.runtime->version();
    state.cpuMonitor.sample();
    if (!options.outputPath.empty()) {
        state.outputFile.open(options.outputPath, std::ios::binary | std::ios::app);
        if (!state.outputFile) {
            throw std::runtime_error("Cannot open JSON Lines output file");
        }
    }
    if (!options.noPipe) {
        state.pipe = std::make_unique<ipt::NamedPipeServer>(options.pipeName);
        state.pipe->start();
    }

    state.runtime->start(config, [&state](const std::vector<ipt::MetricSample>& samples) {
        state.aggregator.ingest(samples);
    });
    state.started = std::chrono::steady_clock::now();
}

int showMessage(const std::string& text, UINT type) {
    const std::wstring wide = ipt::win::utf8ToWide(text);
    return MessageBoxW(nullptr, wide.c_str(), L"Intel Profiling Tools", type);
}

}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCommand) {
    try {
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        const auto parsed = ipt::parseOptions(commandLineArguments());
        if (!parsed.options) {
            showMessage(parsed.error + "\n\n" + ipt::usage(), MB_OK | MB_ICONERROR);
            return 2;
        }
        const auto& options = *parsed.options;
        if (options.command == ipt::Command::help) {
            showMessage(ipt::usage(), MB_OK | MB_ICONINFORMATION);
            return 0;
        }
        if (options.command == ipt::Command::version) {
            showMessage(std::string("IntelProfilingTools GUI ") + IPTO_VERSION,
                        MB_OK | MB_ICONINFORMATION);
            return 0;
        }
        if (options.command != ipt::Command::monitor || options.once ||
            options.format != "table") {
            showMessage("The GUI accepts monitor options with table format and without --once.",
                        MB_OK | MB_ICONERROR);
            return 2;
        }

        GuiState state;
        initialize(state, options);
        state.font = CreateFontW(18, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                 DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                 CLEARTYPE_QUALITY, FF_DONTCARE, L"Segoe UI");

        const wchar_t className[] = L"IntelProfilingToolsLiveWindow";
        WNDCLASSW windowClass{};
        windowClass.lpfnWndProc = windowProc;
        windowClass.hInstance = instance;
        windowClass.lpszClassName = className;
        windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        windowClass.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
        if (!RegisterClassW(&windowClass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            throw std::runtime_error("RegisterClassW failed: " +
                                     ipt::win::errorMessage(GetLastError()));
        }

        const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
        RECT rectangle{0, 0, 640, 325};
        AdjustWindowRect(&rectangle, style, FALSE);
        HWND window = CreateWindowExW(0, className, L"Intel Profiling Tools - Live", style,
                                      CW_USEDEFAULT, CW_USEDEFAULT,
                                      rectangle.right - rectangle.left,
                                      rectangle.bottom - rectangle.top,
                                      nullptr, nullptr, instance, &state);
        if (window == nullptr) {
            throw std::runtime_error("CreateWindowExW failed: " +
                                     ipt::win::errorMessage(GetLastError()));
        }
        ShowWindow(window, showCommand);
        UpdateWindow(window);
        if (!SetTimer(window, 1, options.intervalMs, nullptr)) {
            DestroyWindow(window);
            throw std::runtime_error("SetTimer failed: " +
                                     ipt::win::errorMessage(GetLastError()));
        }

        MSG message{};
        BOOL result = 0;
        while ((result = GetMessageW(&message, nullptr, 0, 0)) > 0) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        if (IsWindow(window)) {
            DestroyWindow(window);
        }
        state.runtime->stop();
        if (result < 0) {
            throw std::runtime_error("GetMessageW failed: " +
                                     ipt::win::errorMessage(GetLastError()));
        }
        return static_cast<int>(message.wParam);
    } catch (const std::exception& error) {
        try {
            showMessage(error.what(), MB_OK | MB_ICONERROR);
        } catch (...) {
            MessageBoxA(nullptr, error.what(), "Intel Profiling Tools", MB_OK | MB_ICONERROR);
        }
        return 1;
    }
}
