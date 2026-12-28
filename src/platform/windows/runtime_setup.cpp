#include "platform/windows/runtime_setup.h"

#include "platform/windows/utl_runtime.h"
#include "platform/windows/windows_system.h"
#include "telemetry/json.h"

#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>

#include <array>
#include <chrono>
#include <fstream>
#include <iomanip>
#include <memory>
#include <sstream>
#include <stdexcept>

namespace ipt {
namespace {

constexpr const char* runtimeUrl =
    "https://registrationcenter-download.intel.com/akdlm/IRC_NAS/"
    "9e66ecfd-5fee-44c8-b0ed-e8f9e0b90026/ut-tool-ext-v0.4.0.zip";
constexpr const char* runtimeVersion = "0.4.0";
constexpr const char* runtimeSha256 =
    "c9fa6f3da5b44cbd8fd69ed060a8eb8db5ebcd4a062eba6ebe403282818b5f3f";
constexpr std::uint64_t maximumDownloadBytes = 128ULL * 1024ULL * 1024ULL;

struct InternetCloser {
    void operator()(void* handle) const {
        if (handle != nullptr) {
            WinHttpCloseHandle(handle);
        }
    }
};

struct HandleCloser {
    void operator()(void* handle) const {
        if (handle != nullptr && handle != INVALID_HANDLE_VALUE) {
            CloseHandle(handle);
        }
    }
};

struct AlgorithmCloser {
    void operator()(void* handle) const {
        if (handle != nullptr) {
            BCryptCloseAlgorithmProvider(handle, 0);
        }
    }
};

struct HashCloser {
    void operator()(void* handle) const {
        if (handle != nullptr) {
            BCryptDestroyHash(handle);
        }
    }
};

using InternetHandle = std::unique_ptr<void, InternetCloser>;
using ScopedHandle = std::unique_ptr<void, HandleCloser>;
using AlgorithmHandle = std::unique_ptr<void, AlgorithmCloser>;
using HashHandle = std::unique_ptr<void, HashCloser>;

void checkStatus(NTSTATUS status, const char* operation) {
    if (!BCRYPT_SUCCESS(status)) {
        std::ostringstream message;
        message << operation << " failed with NTSTATUS 0x" << std::hex
                << static_cast<unsigned long>(status);
        throw std::runtime_error(message.str());
    }
}

std::string sha256File(const std::filesystem::path& path) {
    BCRYPT_ALG_HANDLE rawAlgorithm = nullptr;
    checkStatus(BCryptOpenAlgorithmProvider(&rawAlgorithm, BCRYPT_SHA256_ALGORITHM,
                                            nullptr, 0),
                "BCryptOpenAlgorithmProvider");
    AlgorithmHandle algorithm(rawAlgorithm);

    DWORD objectLength = 0;
    DWORD resultLength = 0;
    checkStatus(BCryptGetProperty(algorithm.get(), BCRYPT_OBJECT_LENGTH,
                                  reinterpret_cast<PUCHAR>(&objectLength),
                                  sizeof(objectLength), &resultLength, 0),
                "BCryptGetProperty");
    std::vector<UCHAR> object(objectLength);

    BCRYPT_HASH_HANDLE rawHash = nullptr;
    checkStatus(BCryptCreateHash(algorithm.get(), &rawHash, object.data(), objectLength,
                                 nullptr, 0, 0),
                "BCryptCreateHash");
    HashHandle hash(rawHash);

    ScopedHandle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                  OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    if (file.get() == INVALID_HANDLE_VALUE) {
        throw std::runtime_error("Cannot open downloaded package: " +
                                 win::errorMessage(GetLastError()));
    }

    std::array<UCHAR, 65536> buffer{};
    while (true) {
        DWORD read = 0;
        if (!ReadFile(file.get(), buffer.data(), static_cast<DWORD>(buffer.size()),
                      &read, nullptr)) {
            throw std::runtime_error("Cannot read downloaded package: " +
                                     win::errorMessage(GetLastError()));
        }
        if (read == 0) {
            break;
        }
        checkStatus(BCryptHashData(hash.get(), buffer.data(), read, 0), "BCryptHashData");
    }

    std::array<UCHAR, 32> digest{};
    checkStatus(BCryptFinishHash(hash.get(), digest.data(),
                                 static_cast<ULONG>(digest.size()), 0),
                "BCryptFinishHash");
    std::ostringstream output;
    output << std::hex << std::setfill('0');
    for (const auto byte : digest) {
        output << std::setw(2) << static_cast<unsigned int>(byte);
    }
    return output.str();
}

void downloadFile(const std::string& url, const std::filesystem::path& destination,
                  const DownloadProgress& progress) {
    const std::wstring wideUrl = win::utf8ToWide(url);
    std::array<wchar_t, 256> hostBuffer{};
    std::array<wchar_t, 4096> pathBuffer{};
    std::array<wchar_t, 2048> extraBuffer{};
    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof(parts);
    parts.lpszHostName = hostBuffer.data();
    parts.dwHostNameLength = static_cast<DWORD>(hostBuffer.size());
    parts.lpszUrlPath = pathBuffer.data();
    parts.dwUrlPathLength = static_cast<DWORD>(pathBuffer.size());
    parts.lpszExtraInfo = extraBuffer.data();
    parts.dwExtraInfoLength = static_cast<DWORD>(extraBuffer.size());
    if (!WinHttpCrackUrl(wideUrl.c_str(), static_cast<DWORD>(wideUrl.size()), 0, &parts) ||
        parts.nScheme != INTERNET_SCHEME_HTTPS || parts.nPort != 443) {
        throw std::runtime_error("The runtime URL must use HTTPS on port 443");
    }

    InternetHandle session(WinHttpOpen(L"IntelProfilingTools/0.1",
                                       WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                       WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session) {
        throw std::runtime_error("WinHttpOpen failed: " +
                                 win::errorMessage(GetLastError()));
    }
    WinHttpSetTimeouts(session.get(), 30000, 30000, 120000, 120000);

    const std::wstring host(hostBuffer.data(), parts.dwHostNameLength);
    InternetHandle connection(WinHttpConnect(session.get(), host.c_str(),
                                             parts.nPort, 0));
    if (!connection) {
        throw std::runtime_error("WinHttpConnect failed: " +
                                 win::errorMessage(GetLastError()));
    }

    const std::wstring path(pathBuffer.data(), parts.dwUrlPathLength);
    const std::wstring extra(extraBuffer.data(), parts.dwExtraInfoLength);
    const std::wstring resource = path + extra;
    InternetHandle request(WinHttpOpenRequest(connection.get(), L"GET", resource.c_str(),
                                              nullptr, WINHTTP_NO_REFERER,
                                              WINHTTP_DEFAULT_ACCEPT_TYPES,
                                              WINHTTP_FLAG_SECURE));
    if (!request) {
        throw std::runtime_error("WinHttpOpenRequest failed: " +
                                 win::errorMessage(GetLastError()));
    }
    if (!WinHttpSendRequest(request.get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                            WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.get(), nullptr)) {
        throw std::runtime_error("HTTP request failed: " +
                                 win::errorMessage(GetLastError()));
    }

    DWORD statusCode = 0;
    DWORD statusSize = sizeof(statusCode);
    if (!WinHttpQueryHeaders(request.get(),
                             WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             nullptr, &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX)) {
        throw std::runtime_error("WinHttpQueryHeaders failed: " +
                                 win::errorMessage(GetLastError()));
    }
    if (statusCode != 200) {
        throw std::runtime_error("Runtime download returned HTTP " +
                                 std::to_string(statusCode));
    }

    ScopedHandle file(CreateFileW(destination.c_str(), GENERIC_WRITE, 0, nullptr,
                                  CREATE_ALWAYS, FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    if (file.get() == INVALID_HANDLE_VALUE) {
        throw std::runtime_error("Cannot create download file: " +
                                 win::errorMessage(GetLastError()));
    }

    std::uint64_t total = 0;
    std::array<UCHAR, 65536> buffer{};
    while (true) {
        DWORD read = 0;
        if (!WinHttpReadData(request.get(), buffer.data(),
                             static_cast<DWORD>(buffer.size()), &read)) {
            throw std::runtime_error("WinHttpReadData failed: " +
                                     win::errorMessage(GetLastError()));
        }
        if (read == 0) {
            break;
        }
        total += read;
        if (total > maximumDownloadBytes) {
            throw std::runtime_error("Runtime download exceeds the 128 MiB safety limit");
        }
        DWORD written = 0;
        if (!WriteFile(file.get(), buffer.data(), read, &written, nullptr) ||
            written != read) {
            throw std::runtime_error("Cannot write download file: " +
                                     win::errorMessage(GetLastError()));
        }
        if (progress) {
            progress(total);
        }
    }
}

std::filesystem::path findRuntimeRoot(const std::filesystem::path& staging) {
    for (const auto& entry : std::filesystem::recursive_directory_iterator(staging)) {
        if (entry.is_directory() && win::isRuntimeRoot(entry.path())) {
            return entry.path();
        }
    }
    throw std::runtime_error("The downloaded archive does not contain a valid UTL runtime");
}

void extractArchive(const std::filesystem::path& archive,
                    const std::filesystem::path& staging) {
    std::array<wchar_t, 32768> systemDirectory{};
    const UINT length = GetSystemDirectoryW(systemDirectory.data(),
                                            static_cast<UINT>(systemDirectory.size()));
    if (length == 0 || length >= systemDirectory.size()) {
        throw std::runtime_error("GetSystemDirectoryW failed: " +
                                 win::errorMessage(GetLastError()));
    }
    const std::filesystem::path tar = std::filesystem::path(
        std::wstring(systemDirectory.data(), length)) / L"tar.exe";
    if (!std::filesystem::is_regular_file(tar)) {
        throw std::runtime_error("Windows tar.exe is required to extract the runtime");
    }
    std::filesystem::create_directories(staging);
    const auto exitCode = win::runProcess(tar, {L"-xf", archive.wstring(), L"-C",
                                                staging.wstring()});
    if (exitCode != 0) {
        throw std::runtime_error("tar.exe failed with exit code " +
                                 std::to_string(exitCode));
    }
}

void writeManifest(const std::filesystem::path& runtimeDir) {
    std::ofstream output(runtimeDir / L"runtime-info.json", std::ios::binary | std::ios::trunc);
    if (!output) {
        throw std::runtime_error("Cannot write runtime-info.json");
    }
    output << "{\"component\":\"intel-unified-telemetry\",\"version\":\""
           << runtimeVersion << "\",\"url\":\"" << escapeJson(runtimeUrl)
           << "\",\"sha256\":\"" << runtimeSha256 << "\",\"installedUtc\":\""
           << win::utcNow() << "\"}\n";
    if (!output) {
        throw std::runtime_error("Cannot finish runtime-info.json");
    }
}

void removePath(const std::filesystem::path& path) noexcept {
    std::error_code error;
    std::filesystem::remove_all(path, error);
}

}

SetupResult installRuntime(const std::filesystem::path& runtimeDir, bool force,
                           bool acceptTerms, const DownloadProgress& progress) {
    if (win::isRuntimeRoot(runtimeDir) && !force) {
        return SetupResult{runtimeDir, runtimeVersion, runtimeSha256, false};
    }
    if (std::filesystem::exists(runtimeDir) && !win::isRuntimeRoot(runtimeDir)) {
        throw std::runtime_error("Runtime target exists but is not a validated UTL runtime: " +
                                 win::wideToUtf8(runtimeDir.wstring()));
    }
    if (!acceptTerms) {
        throw std::runtime_error(std::string("Download requires explicit acceptance of Intel's ") +
                                 "privacy notice and terms; rerun with --accept-terms after reading " +
                                 unifiedTelemetryPage);
    }

    const auto parent = runtimeDir.parent_path();
    std::filesystem::create_directories(parent);
    const auto suffix = L"-" + std::to_wstring(GetCurrentProcessId());
    const auto download = parent / (runtimeDir.filename().wstring() + suffix + L".zip");
    const auto staging = parent / (runtimeDir.filename().wstring() + suffix + L"-extracting");
    const auto backup = parent / (runtimeDir.filename().wstring() + suffix + L"-backup");
    removePath(download);
    removePath(staging);
    removePath(backup);

    bool hasBackup = false;
    bool installed = false;
    try {
        downloadFile(runtimeUrl, download, progress);
        const auto actualHash = sha256File(download);
        if (actualHash != runtimeSha256) {
            throw std::runtime_error("SHA-256 mismatch for the Intel runtime package; expected " +
                                     std::string(runtimeSha256) + ", got " + actualHash);
        }
        extractArchive(download, staging);
        const auto extractedRoot = findRuntimeRoot(staging);

        if (std::filesystem::exists(runtimeDir)) {
            if (!force || !win::isRuntimeRoot(runtimeDir)) {
                throw std::runtime_error("Refusing to replace an invalid runtime target");
            }
            std::filesystem::rename(runtimeDir, backup);
            hasBackup = true;
        }
        std::filesystem::rename(extractedRoot, runtimeDir);
        installed = true;
        writeManifest(runtimeDir);
    } catch (...) {
        removePath(download);
        removePath(staging);
        if (installed) {
            removePath(runtimeDir);
        }
        if (hasBackup && std::filesystem::exists(backup) &&
            !std::filesystem::exists(runtimeDir)) {
            std::error_code error;
            std::filesystem::rename(backup, runtimeDir, error);
        }
        throw;
    }

    removePath(download);
    removePath(staging);
    if (hasBackup) {
        removePath(backup);
    }
    return SetupResult{runtimeDir, runtimeVersion, runtimeSha256, true};
}

std::vector<ComponentStatus> componentStatuses(const std::filesystem::path& runtimeDir) {
    std::vector<ComponentStatus> result;
    const bool runtimePresent = win::isRuntimeRoot(runtimeDir);
    std::string runtimeDetails = runtimePresent
        ? win::wideToUtf8(runtimeDir.wstring())
        : "Not installed; run intel-profiling-tools setup --accept-terms";
    if (runtimePresent) {
        try {
            UtlRuntime runtime(runtimeDir);
            runtimeDetails += "; DLL version " + runtime.version();
        } catch (const std::exception& error) {
            runtimeDetails += "; load error: " + std::string(error.what());
        }
    }
    result.push_back({"Intel Unified Telemetry", runtimePresent, runtimeDetails,
                      unifiedTelemetryPage});

    std::array<wchar_t, 32768> systemDirectory{};
    const UINT length = GetSystemDirectoryW(systemDirectory.data(),
                                            static_cast<UINT>(systemDirectory.size()));
    if (length == 0 || length >= systemDirectory.size()) {
        throw std::runtime_error("GetSystemDirectoryW failed: " +
                                 win::errorMessage(GetLastError()));
    }
    const std::filesystem::path system(std::wstring(systemDirectory.data(), length));
    const bool vcruntime = std::filesystem::is_regular_file(system / L"vcruntime140.dll");
    const bool msvcp = std::filesystem::is_regular_file(system / L"msvcp140.dll");
    result.push_back({"Microsoft Visual C++ Runtime x64", vcruntime && msvcp,
                      vcruntime && msvcp
                          ? "vcruntime140.dll and msvcp140.dll found"
                          : "The Intel runtime requires the current x64 redistributable",
                      "https://learn.microsoft.com/cpp/windows/latest-supported-vc-redist"});

    result.push_back({"Intel NPU Driver", std::nullopt,
                      "Not changed automatically; verify NPU metrics with the capabilities command",
                      "https://www.intel.com/content/www/us/en/download/794734/intel-npu-driver-windows.html"});
    result.push_back({"Intel Arc / Iris Xe Graphics Driver", std::nullopt,
                      "Not changed automatically; OEM graphics drivers can be required",
                      "https://www.intel.com/content/www/us/en/download/785597/intel-arc-graphics-windows.html"});
    return result;
}

}
