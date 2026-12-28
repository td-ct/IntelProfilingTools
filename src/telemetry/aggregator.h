#pragma once

#include "telemetry/types.h"

#include <chrono>
#include <cstddef>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace ipt {

class TelemetryAggregator {
public:
    using Clock = std::chrono::steady_clock;
    using TimePoint = Clock::time_point;

    static constexpr std::chrono::seconds sampleTtl{15};

    void ingest(const std::vector<MetricSample>& samples, TimePoint now = Clock::now());
    void setCpuUtilization(std::optional<double> value, TimePoint now = Clock::now());
    Snapshot snapshot(std::uint64_t sequence, std::string timestampUtc,
                      std::string runtimeVersion, TimePoint now = Clock::now()) const;
    std::size_t size() const;

private:
    struct TimedSample {
        MetricSample sample;
        TimePoint receivedAt;
    };

    struct TimedValue {
        double value = 0.0;
        TimePoint receivedAt;
    };

    mutable std::mutex mutex_;
    std::map<std::string, TimedSample> samples_;
    std::optional<TimedValue> cpuUtilization_;
};

}
