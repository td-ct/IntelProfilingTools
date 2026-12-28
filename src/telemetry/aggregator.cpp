#include "telemetry/aggregator.h"

#include "telemetry/metric_mapper.h"

#include <algorithm>
#include <cmath>
#include <tuple>
#include <utility>

namespace ipt {
namespace {

bool isExpired(TelemetryAggregator::TimePoint receivedAt,
               TelemetryAggregator::TimePoint now) {
    return now >= receivedAt && now - receivedAt > TelemetryAggregator::sampleTtl;
}

double clampPercent(double value) {
    return std::clamp(value, 0.0, 100.0);
}

std::optional<double> temperatureFor(Domain domain,
                                     const std::vector<MetricSample>& samples) {
    std::optional<double> result;
    for (const auto& sample : samples) {
        if (sample.domain != domain || sample.kind != MetricKind::temperature ||
            !std::isfinite(sample.value)) {
            continue;
        }
        if (!result || sample.value > *result) {
            result = sample.value;
        }
    }
    return result;
}

std::optional<double> sumPower(const std::vector<MetricSample>& samples,
                               Domain domain, const std::string& name = {}) {
    std::optional<double> result;
    for (const auto& sample : samples) {
        if (sample.domain != domain || sample.kind != MetricKind::power ||
            !std::isfinite(sample.value) || (!name.empty() && sample.name != name)) {
            continue;
        }
        result = result.value_or(0.0) + sample.value;
    }
    return result;
}

std::optional<double> powerFor(Domain domain,
                               const std::vector<MetricSample>& samples) {
    if (domain == Domain::platform) {
        if (auto package = sumPower(samples, domain, "pkg-pwr")) {
            return package;
        }
        return sumPower(samples, domain, "soc-pwr");
    }
    return sumPower(samples, domain);
}

std::optional<double> utilizationFor(Domain domain,
                                     const std::vector<MetricSample>& samples) {
    struct Group {
        bool hasAggregate = false;
        bool hasProcessValues = false;
        double aggregate = 0.0;
        double processSum = 0.0;
    };

    std::map<std::string, Group> groups;
    for (const auto& sample : samples) {
        if (sample.domain != domain || sample.kind != MetricKind::utilization ||
            !std::isfinite(sample.value)) {
            continue;
        }
        MetricSample keySample = sample;
        keySample.pid.reset();
        auto& group = groups[seriesKey(keySample)];
        if (sample.pid) {
            group.hasProcessValues = true;
            group.processSum += sample.value;
        } else {
            group.hasAggregate = true;
            group.aggregate = sample.value;
        }
    }

    std::optional<double> result;
    for (const auto& [key, group] : groups) {
        static_cast<void>(key);
        if (!group.hasAggregate && !group.hasProcessValues) {
            continue;
        }
        const double value = group.hasAggregate ? group.aggregate : group.processSum;
        if (!result || value > *result) {
            result = value;
        }
    }
    if (result) {
        result = clampPercent(*result);
    }
    return result;
}

DomainSummary summarize(Domain domain, const std::vector<MetricSample>& samples,
                        const std::optional<double>& cpuUtilization) {
    DomainSummary summary;
    summary.temperatureC = temperatureFor(domain, samples);
    summary.powerW = powerFor(domain, samples);
    summary.utilizationPercent = utilizationFor(domain, samples);
    if (domain == Domain::cpu && !summary.utilizationPercent && cpuUtilization) {
        summary.utilizationPercent = clampPercent(*cpuUtilization);
    }
    return summary;
}

}

void TelemetryAggregator::ingest(const std::vector<MetricSample>& samples, TimePoint now) {
    std::vector<MetricSample> classified;
    classified.reserve(samples.size());
    for (auto sample : samples) {
        classified.push_back(classifyMetric(std::move(sample)));
    }

    std::lock_guard lock(mutex_);
    for (auto iterator = samples_.begin(); iterator != samples_.end();) {
        if (isExpired(iterator->second.receivedAt, now)) {
            iterator = samples_.erase(iterator);
        } else {
            ++iterator;
        }
    }
    for (auto& sample : classified) {
        auto key = seriesKey(sample);
        samples_[std::move(key)] = TimedSample{std::move(sample), now};
    }
}

void TelemetryAggregator::setCpuUtilization(std::optional<double> value, TimePoint now) {
    std::lock_guard lock(mutex_);
    if (value && std::isfinite(*value)) {
        cpuUtilization_ = TimedValue{*value, now};
    } else {
        cpuUtilization_.reset();
    }
}

Snapshot TelemetryAggregator::snapshot(std::uint64_t sequence, std::string timestampUtc,
                                       std::string runtimeVersion, TimePoint now) const {
    std::vector<MetricSample> current;
    std::optional<double> cpuUtilization;
    {
        std::lock_guard lock(mutex_);
        for (const auto& [key, timed] : samples_) {
            static_cast<void>(key);
            if (!isExpired(timed.receivedAt, now)) {
                current.push_back(timed.sample);
            }
        }
        if (cpuUtilization_ && !isExpired(cpuUtilization_->receivedAt, now)) {
            cpuUtilization = cpuUtilization_->value;
        }
    }

    std::sort(current.begin(), current.end(), [](const MetricSample& left,
                                                 const MetricSample& right) {
        return std::tie(left.domain, left.kind, left.name, left.device, left.descriptor,
                        left.pid, left.processName) <
               std::tie(right.domain, right.kind, right.name, right.device, right.descriptor,
                        right.pid, right.processName);
    });

    Snapshot result;
    result.sequence = sequence;
    result.timestampUtc = std::move(timestampUtc);
    result.runtimeVersion = std::move(runtimeVersion);
    result.platform = summarize(Domain::platform, current, std::nullopt);
    result.cpu = summarize(Domain::cpu, current, cpuUtilization);
    result.gpu = summarize(Domain::gpu, current, std::nullopt);
    result.npu = summarize(Domain::npu, current, std::nullopt);
    result.metrics = std::move(current);
    return result;
}

std::size_t TelemetryAggregator::size() const {
    std::lock_guard lock(mutex_);
    return samples_.size();
}

}
