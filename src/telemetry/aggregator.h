#pragma once

#include "telemetry/types.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace ipt {

class TelemetryAggregator {
public:
    using Clock = std::chrono::steady_clock;
    using TimePoint = Clock::time_point;

    static constexpr std::chrono::seconds sampleTtl{15};
    static constexpr std::chrono::seconds defaultAverageWindow{5};

    void ingest(const std::vector<MetricSample>& samples, TimePoint now = Clock::now());
    void setCpuUtilization(std::optional<double> value, TimePoint now = Clock::now());
    void setAverageWindow(std::chrono::seconds window);
    // Advances the cumulative energy/utilization integrators; call once per display interval.
    Snapshot snapshot(std::uint64_t sequence, std::string timestampUtc,
                      std::string runtimeVersion, TimePoint now = Clock::now()) const;
    std::size_t size() const;

private:
    struct TimedSample {
        MetricSample sample;
        TimePoint receivedAt;
        std::deque<std::pair<TimePoint, double>> history;
    };

    struct TimedValue {
        double value = 0.0;
        TimePoint receivedAt;
    };

    struct DomainAccumulator {
        bool hasPrevious = false;
        TimePoint previousAt{};
        bool previousPowerValid = false;
        double previousPowerW = 0.0;
        bool powerSeen = false;
        double energyWh = 0.0;
        double utilizationWeightedSum = 0.0;
        double utilizationSeconds = 0.0;
    };

    // The summarize* helpers require mutex_ to be held by the caller.
    DomainSummary summarize(Domain domain, TimePoint now,
                            const std::optional<double>& cpuUtilization) const;
    std::optional<double> temperatureFor(Domain domain, TimePoint now) const;
    std::optional<double> powerFor(Domain domain, TimePoint now) const;
    std::optional<double> utilizationFor(Domain domain, TimePoint now) const;
    std::pair<std::optional<double>, std::optional<double>> frequencyFor(Domain domain,
                                                                         TimePoint now) const;
    void advanceAccumulator(Domain domain, DomainSummary& summary, TimePoint now) const;

    mutable std::mutex mutex_;
    std::map<std::string, TimedSample> samples_;
    std::optional<TimedValue> cpuUtilization_;
    mutable std::set<std::string> unitWarnings_;
    std::chrono::seconds window_ = defaultAverageWindow;
    mutable std::array<DomainAccumulator, 4> accumulators_;
};

}
