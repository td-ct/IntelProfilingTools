#pragma once

#include "telemetry/types.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace ipt {

class UtlRuntime {
public:
    using SamplesCallback = std::function<void(const std::vector<MetricSample>&)>;

    explicit UtlRuntime(const std::filesystem::path& runtimeRoot);
    ~UtlRuntime();

    UtlRuntime(const UtlRuntime&) = delete;
    UtlRuntime& operator=(const UtlRuntime&) = delete;

    std::string version() const;
    std::string capabilities();
    void start(const std::string& configJson, SamplesCallback callback);
    void stop() noexcept;
    std::vector<std::string> drainWarnings();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
