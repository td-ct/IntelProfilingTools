#include "platform/windows/windows_system.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace ipt::win {
namespace {

std::filesystem::path environmentPath(const wchar_t* name) {
    const DWORD size = GetEnvironmentVariableW(name, nullptr, 0);
    if (size == 0) {
        return {};
    }
    std::wstring value(size, L'\0');
    const DWORD written = GetEnvironmentVariableW(name, value.data(), size);
    if (written == 0 || written >= size) {
        return {};
    }
    value.resize(written);
    return std::filesystem::path(value);
}

std::uint64_t fileTimeValue(const FILETIME& value) {
    ULARGE_INTEGER integer{};
    integer.LowPart = value.dwLowDateTime;
    integer.HighPart = value.dwHighDateTime;
    return integer.QuadPart;
}

std::filesystem::path executablePath() {
    std::wstring value(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, value.data(),
                                            static_cast<DWORD>(value.size()));
    if (length == 0 || length >= value.size()) {
        throw std::runtime_error("GetModuleFileNameW failed: " +
                                 errorMessage(GetLastError()));
    }
    value.resize(length);
    return std::filesystem::path(value);
}

}

std::string wideToUtf8(const std::wstring& value) {
    if (value.empty()) {
        return {};
    }
    const int size = WideCharToMultiByte(CP_UTF8, 0, value.data(),
                                         static_cast<int>(value.size()), nullptr, 0,
                                         nullptr, nullptr);
    if (size <= 0) {
        throw std::runtime_error("WideCharToMultiByte failed: " +
                                 errorMessage(GetLastError()));
    }
    std::string result(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()),
                        result.data(), size, nullptr, nullptr);
    return result;
}

std::wstring utf8ToWide(const std::string& value) {
    if (value.empty()) {
        return {};
    }
    const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
                                         static_cast<int>(value.size()), nullptr, 0);
    if (size <= 0) {
        throw std::runtime_error("MultiByteToWideChar failed: " +
                                 errorMessage(GetLastError()));
    }
    std::wstring result(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
                        static_cast<int>(value.size()), result.data(), size);
    return result;
}

std::string errorMessage(std::uint32_t error) {
    wchar_t* buffer = nullptr;
    const DWORD length = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
            FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, error, 0, reinterpret_cast<wchar_t*>(&buffer), 0, nullptr);
    std::wstring message;
    if (length != 0 && buffer != nullptr) {
        message.assign(buffer, length);
        LocalFree(buffer);
    }
    while (!message.empty() && (message.back() == L'\r' || message.back() == L'\n' ||
                                message.back() == L' ')) {
        message.pop_back();
    }
    if (message.empty()) {
        return "Windows error " + std::to_string(error);
    }
    return wideToUtf8(message);
}

std::filesystem::path resolveRuntimeDir(const Options& options) {
    if (!options.runtimeDir.empty()) {
        return std::filesystem::absolute(options.runtimeDir);
    }
    const auto environment = environmentPath(L"INTEL_UTL_ROOT");
    if (!environment.empty()) {
        return std::filesystem::absolute(environment);
    }
    auto localAppData = environmentPath(L"LOCALAPPDATA");
    if (localAppData.empty()) {
        localAppData = environmentPath(L"USERPROFILE") / L"AppData" / L"Local";
    }
    if (localAppData.empty()) {
        localAppData = std::filesystem::current_path();
    }
    return localAppData / L"IntelProfilingTools" / L"unified-telemetry-0.4.0";
}

std::filesystem::path defaultConfigPath() {
    const auto environment = environmentPath(L"IPTO_CONFIG");
    if (!environment.empty()) {
        return environment;
    }
    const auto besideExecutable = executablePath().parent_path() / L"config" /
                                  L"utmon-panther-lake.json";
    if (std::filesystem::exists(besideExecutable)) {
        return besideExecutable;
    }
    return std::filesystem::current_path() / L"config" / L"utmon-panther-lake.json";
}

bool isRuntimeRoot(const std::filesystem::path& path) {
    std::error_code error;
    const auto bin = path / L"bin";
    return std::filesystem::is_regular_file(bin / L"unified-telemetry.dll", error) &&
           std::filesystem::is_regular_file(bin / L"utmon.exe", error) &&
           std::filesystem::is_regular_file(bin / L"ut.exe", error) &&
           std::filesystem::is_directory(bin / L"configs", error);
}

bool isElevated() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return false;
    }
    TOKEN_ELEVATION elevation{};
    DWORD size = 0;
    const BOOL result = GetTokenInformation(token, TokenElevation, &elevation,
                                            sizeof(elevation), &size);
    CloseHandle(token);
    return result && elevation.TokenIsElevated != 0;
}

std::string windowsVersion() {
    struct OsVersionInfoW {
        DWORD dwOSVersionInfoSize;
        DWORD dwMajorVersion;
        DWORD dwMinorVersion;
        DWORD dwBuildNumber;
        DWORD dwPlatformId;
        wchar_t szCSDVersion[128];
    };
    using RtlGetVersionFunction = LONG(WINAPI*)(OsVersionInfoW*);
    const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (ntdll == nullptr) {
        return "unknown";
    }
    const auto function = reinterpret_cast<RtlGetVersionFunction>(
        GetProcAddress(ntdll, "RtlGetVersion"));
    if (function == nullptr) {
        return "unknown";
    }
    OsVersionInfoW version{};
    version.dwOSVersionInfoSize = sizeof(version);
    if (function(&version) != 0) {
        return "unknown";
    }
    std::ostringstream output;
    output << version.dwMajorVersion << '.' << version.dwMinorVersion << '.'
           << version.dwBuildNumber;
    return output.str();
}

std::string utcNow() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t time = std::chrono::system_clock::to_time_t(now);
    std::tm utc{};
    gmtime_s(&utc, &time);
    std::ostringstream output;
    output << std::put_time(&utc, "%Y-%m-%dT%H:%M:%SZ");
    return output.str();
}

std::wstring quoteWindowsArgument(const std::wstring& argument) {
    if (!argument.empty() &&
        argument.find_first_of(L" \t\"") == std::wstring::npos) {
        return argument;
    }

    std::wstring result = L"\"";
    std::size_t backslashes = 0;
    for (const wchar_t character : argument) {
        if (character == L'\\') {
            ++backslashes;
            continue;
        }
        if (character == L'\"') {
            result.append(backslashes * 2 + 1, L'\\');
            result += L'\"';
        } else {
            result.append(backslashes, L'\\');
            result += character;
        }
        backslashes = 0;
    }
    result.append(backslashes * 2, L'\\');
    result += L'\"';
    return result;
}

std::uint32_t runProcess(const std::filesystem::path& executable,
                         const std::vector<std::wstring>& arguments) {
    std::wstring commandLine = quoteWindowsArgument(executable.wstring());
    for (const auto& argument : arguments) {
        commandLine += L' ';
        commandLine += quoteWindowsArgument(argument);
    }
    std::vector<wchar_t> mutableCommand(commandLine.begin(), commandLine.end());
    mutableCommand.push_back(L'\0');

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    const BOOL created = CreateProcessW(
        executable.c_str(), mutableCommand.data(), nullptr, nullptr, FALSE,
        CREATE_NO_WINDOW, nullptr, executable.parent_path().c_str(), &startup, &process);
    if (!created) {
        throw std::runtime_error("CreateProcessW failed for " +
                                 wideToUtf8(executable.wstring()) + ": " +
                                 errorMessage(GetLastError()));
    }
    CloseHandle(process.hThread);
    const DWORD waitResult = WaitForSingleObject(process.hProcess, INFINITE);
    if (waitResult != WAIT_OBJECT_0) {
        const DWORD error = GetLastError();
        CloseHandle(process.hProcess);
        throw std::runtime_error("Waiting for a child process failed: " +
                                 errorMessage(error));
    }
    DWORD exitCode = 1;
    const BOOL queried = GetExitCodeProcess(process.hProcess, &exitCode);
    CloseHandle(process.hProcess);
    if (!queried) {
        throw std::runtime_error("GetExitCodeProcess failed: " +
                                 errorMessage(GetLastError()));
    }
    return exitCode;
}

std::optional<double> CpuUtilizationMonitor::sample() {
    FILETIME idle{};
    FILETIME kernel{};
    FILETIME user{};
    if (!GetSystemTimes(&idle, &kernel, &user)) {
        return std::nullopt;
    }

    const std::uint64_t idleValue = fileTimeValue(idle);
    const std::uint64_t kernelValue = fileTimeValue(kernel);
    const std::uint64_t userValue = fileTimeValue(user);
    if (!hasPrevious_) {
        hasPrevious_ = true;
        previousIdle_ = idleValue;
        previousKernel_ = kernelValue;
        previousUser_ = userValue;
        return std::nullopt;
    }

    const std::uint64_t totalNow = kernelValue + userValue;
    const std::uint64_t totalPrevious = previousKernel_ + previousUser_;
    const bool totalsValid = totalNow > totalPrevious;
    const bool idleValid = idleValue >= previousIdle_;
    const std::uint64_t totalDelta = totalsValid ? totalNow - totalPrevious : 0;
    const std::uint64_t idleDelta = idleValid ? idleValue - previousIdle_ : 0;
    const bool valid = totalsValid && idleValid && idleDelta <= totalDelta;
    previousIdle_ = idleValue;
    previousKernel_ = kernelValue;
    previousUser_ = userValue;
    if (!valid) {
        return std::nullopt;
    }

    const auto busyDelta = totalDelta - idleDelta;
    const double percent = static_cast<double>(busyDelta) * 100.0 /
                           static_cast<double>(totalDelta);
    return std::clamp(percent, 0.0, 100.0);
}

}
