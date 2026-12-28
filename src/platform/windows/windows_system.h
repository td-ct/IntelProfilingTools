#pragma once

#include "app/options.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace ipt::win {

std::string wideToUtf8(const std::wstring& value);
std::wstring utf8ToWide(const std::string& value);
std::string errorMessage(std::uint32_t error);
std::filesystem::path resolveRuntimeDir(const Options& options);
std::filesystem::path defaultConfigPath();
bool isRuntimeRoot(const std::filesystem::path& path);
bool isElevated();
std::string windowsVersion();
std::string utcNow();
std::wstring quoteWindowsArgument(const std::wstring& argument);
std::uint32_t runProcess(const std::filesystem::path& executable,
                         const std::vector<std::wstring>& arguments);

class CpuUtilizationMonitor {
public:
    std::optional<double> sample();

private:
    bool hasPrevious_ = false;
    std::uint64_t previousIdle_ = 0;
    std::uint64_t previousKernel_ = 0;
    std::uint64_t previousUser_ = 0;
};

}
