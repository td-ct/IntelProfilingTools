#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace ipt {

inline constexpr const char* unifiedTelemetryPage =
    "https://www.intel.com/content/www/us/en/developer/tools/intel-unified-telemetry.html";

struct SetupResult {
    std::filesystem::path runtimeDir;
    std::string version;
    std::string sha256;
    bool downloaded = false;
};

struct ComponentStatus {
    std::string name;
    std::optional<bool> installed;
    std::string details;
    std::string downloadUrl;
};

using DownloadProgress = std::function<void(std::uint64_t)>;

SetupResult installRuntime(const std::filesystem::path& runtimeDir, bool force,
                           bool acceptTerms, const DownloadProgress& progress = {});
std::vector<ComponentStatus> componentStatuses(const std::filesystem::path& runtimeDir);

}
