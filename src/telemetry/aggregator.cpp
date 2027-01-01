#include "telemetry/aggregator.h"

#include "telemetry/metric_mapper.h"

#include <algorithm>
#include <cctype>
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

std::size_t domainIndex(Domain domain) {
    switch (domain) {
        case Domain::platform: return 0;
        case Domain::cpu: return 1;
        case Domain::gpu: return 2;
        case Domain::npu: return 3;
        case Domain::other: return 0;
    }
    return 0;
}

struct UnitConversion {
    double factor = 1.0;
    double offset = 0.0;
    bool recognized = true;
};

std::string lowerUnit(std::string unit) {
    std::transform(unit.begin(), unit.end(), unit.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return unit;
}

UnitConversion unitConversionFor(MetricKind kind, const std::string& unit) {
    const std::string normalized = lowerUnit(unit);
    if (normalized.empty()) {
        return {};
    }
    if (kind == MetricKind::power) {
        if (normalized == "w" || normalized == "watt" || normalized == "watts") {
            return {};
        }
        if (normalized == "mw" || normalized == "milliwatt" || normalized == "milliwatts") {
            return {0.001, 0.0, true};
        }
        if (normalized == "uw" || normalized == "microwatt" || normalized == "microwatts") {
            return {1e-6, 0.0, true};
        }
    } else if (kind == MetricKind::temperature) {
        // "oc" is Intel's ASCII spelling of "°C".
        if (normalized == "c" || normalized == "celsius" || normalized == "degc" ||
            normalized == "oc") {
            return {};
        }
        if (normalized == "f" || normalized == "fahrenheit") {
            return {5.0 / 9.0, -32.0, true};
        }
        if (normalized == "k" || normalized == "kelvin") {
            return {1.0, -273.15, true};
        }
    } else if (kind == MetricKind::utilization) {
        if (normalized == "%" || normalized == "percent") {
            return {};
        }
        if (normalized == "ratio" || normalized == "fraction") {
            return {100.0, 0.0, true};
        }
    } else if (kind == MetricKind::frequency) {
        if (normalized == "mhz") {
            return {};
        }
        if (normalized == "ghz") {
            return {1000.0, 0.0, true};
        }
        if (normalized == "khz") {
            return {0.001, 0.0, true};
        }
        if (normalized == "hz") {
            return {1e-6, 0.0, true};
        }
    }
    return {1.0, 0.0, false};
}

double canonicalValue(const MetricSample& sample) {
    const auto conversion = unitConversionFor(sample.kind, sample.unit);
    return (sample.value + conversion.offset) * conversion.factor;
}

double averagedValue(
    const std::deque<std::pair<TelemetryAggregator::TimePoint, double>>& history,
    double fallback, TelemetryAggregator::TimePoint now, std::chrono::seconds window) {
    double sum = 0.0;
    std::size_t count = 0;
    for (const auto& [at, value] : history) {
        if (now >= at && now - at <= window) {
            sum += value;
            ++count;
        }
    }
    return count == 0 ? fallback : sum / static_cast<double>(count);
}

void pruneHistory(std::deque<std::pair<TelemetryAggregator::TimePoint, double>>& history,
                  TelemetryAggregator::TimePoint now, std::chrono::seconds window) {
    while (!history.empty() && now >= history.front().first &&
           now - history.front().first > window) {
        history.pop_front();
    }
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
        auto& entry = iterator->second;
        pruneHistory(entry.history, now, window_);
        if (isExpired(entry.receivedAt, now)) {
            iterator = samples_.erase(iterator);
        } else {
            ++iterator;
        }
    }
    for (auto& sample : classified) {
        auto key = seriesKey(sample);
        auto [iterator, inserted] = samples_.try_emplace(std::move(key));
        static_cast<void>(inserted);
        auto& entry = iterator->second;
        entry.sample = std::move(sample);
        entry.receivedAt = now;
        entry.history.emplace_back(now, entry.sample.value);
        pruneHistory(entry.history, now, window_);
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

void TelemetryAggregator::setAverageWindow(std::chrono::seconds window) {
    std::lock_guard lock(mutex_);
    window_ = std::max(window, std::chrono::seconds(1));
    const auto now = Clock::now();
    for (auto& [key, entry] : samples_) {
        static_cast<void>(key);
        pruneHistory(entry.history, now, window_);
    }
}

std::optional<double> TelemetryAggregator::temperatureFor(Domain domain,
                                                          TimePoint now) const {
    std::optional<double> result;
    for (const auto& [key, timed] : samples_) {
        static_cast<void>(key);
        const auto& sample = timed.sample;
        if (sample.domain != domain || sample.kind != MetricKind::temperature ||
            isExpired(timed.receivedAt, now) || !std::isfinite(sample.value)) {
            continue;
        }
        MetricSample averaged = sample;
        averaged.value = averagedValue(timed.history, sample.value, now, window_);
        const double value = canonicalValue(averaged);
        if (!result || value > *result) {
            result = value;
        }
    }
    return result;
}

std::optional<double> TelemetryAggregator::powerFor(Domain domain, TimePoint now) const {
    struct Group {
        bool hasAggregate = false;
        bool hasProcessValues = false;
        double aggregate = 0.0;
        double processSum = 0.0;
    };

    const auto sumGroups = [&](const std::string& name) -> std::optional<double> {
        std::map<std::string, Group> groups;
        for (const auto& [key, timed] : samples_) {
            static_cast<void>(key);
            const auto& sample = timed.sample;
            if (sample.domain != domain || sample.kind != MetricKind::power ||
                isExpired(timed.receivedAt, now) || !std::isfinite(sample.value) ||
                (!name.empty() && sample.name != name)) {
                continue;
            }
            MetricSample keySample = sample;
            keySample.pid.reset();
            auto& group = groups[seriesKey(keySample)];
            MetricSample averaged = sample;
            averaged.value = averagedValue(timed.history, sample.value, now, window_);
            const double value = canonicalValue(averaged);
            if (sample.pid) {
                group.hasProcessValues = true;
                group.processSum += value;
            } else {
                group.hasAggregate = true;
                group.aggregate = value;
            }
        }

        std::optional<double> result;
        for (const auto& [key, group] : groups) {
            static_cast<void>(key);
            if (!group.hasAggregate && !group.hasProcessValues) {
                continue;
            }
            const double value = group.hasAggregate ? group.aggregate : group.processSum;
            result = result.value_or(0.0) + value;
        }
        return result;
    };

    if (domain == Domain::platform) {
        if (auto package = sumGroups("pkg-pwr")) {
            return package;
        }
        return sumGroups("soc-pwr");
    }
    return sumGroups("");
}

std::optional<double> TelemetryAggregator::utilizationFor(Domain domain,
                                                          TimePoint now) const {
    struct Group {
        bool hasAggregate = false;
        bool hasProcessValues = false;
        double aggregate = 0.0;
        double processSum = 0.0;
    };

    std::map<std::string, Group> groups;
    for (const auto& [key, timed] : samples_) {
        static_cast<void>(key);
        const auto& sample = timed.sample;
        if (sample.domain != domain || sample.kind != MetricKind::utilization ||
            isExpired(timed.receivedAt, now) || !std::isfinite(sample.value)) {
            continue;
        }
        MetricSample keySample = sample;
        keySample.pid.reset();
        auto& group = groups[seriesKey(keySample)];
        MetricSample averaged = sample;
        averaged.value = averagedValue(timed.history, sample.value, now, window_);
        const double value = canonicalValue(averaged);
        if (sample.pid) {
            group.hasProcessValues = true;
            group.processSum += value;
        } else {
            group.hasAggregate = true;
            group.aggregate = value;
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

std::pair<std::optional<double>, std::optional<double>>
TelemetryAggregator::frequencyFor(Domain domain, TimePoint now) const {
    double sum = 0.0;
    std::size_t count = 0;
    double maximum = 0.0;
    bool hasMaximum = false;
    for (const auto& [key, timed] : samples_) {
        static_cast<void>(key);
        const auto& sample = timed.sample;
        if (sample.domain != domain || sample.kind != MetricKind::frequency ||
            isExpired(timed.receivedAt, now) || !std::isfinite(sample.value)) {
            continue;
        }
        MetricSample averaged = sample;
        averaged.value = averagedValue(timed.history, sample.value, now, window_);
        const double value = canonicalValue(averaged);
        sum += value;
        ++count;
        if (!hasMaximum || value > maximum) {
            maximum = value;
            hasMaximum = true;
        }
    }
    if (count == 0) {
        return {std::nullopt, std::nullopt};
    }
    return {sum / static_cast<double>(count), maximum};
}

DomainSummary TelemetryAggregator::summarize(
    Domain domain, TimePoint now, const std::optional<double>& cpuUtilization) const {
    DomainSummary summary;
    summary.temperatureC = temperatureFor(domain, now);
    summary.powerW = powerFor(domain, now);
    summary.utilizationPercent = utilizationFor(domain, now);
    const auto [frequencyMean, frequencyMax] = frequencyFor(domain, now);
    summary.frequencyMHzMean = frequencyMean;
    summary.frequencyMHzMax = frequencyMax;
    if (domain == Domain::cpu && !summary.utilizationPercent && cpuUtilization) {
        summary.utilizationPercent = clampPercent(*cpuUtilization);
    }
    return summary;
}

void TelemetryAggregator::advanceAccumulator(Domain domain, DomainSummary& summary,
                                             TimePoint now) const {
    auto& accumulator = accumulators_[domainIndex(domain)];
    if (accumulator.hasPrevious) {
        const double dt = std::chrono::duration<double>(now - accumulator.previousAt).count();
        if (dt > 0) {
            if (summary.powerW && accumulator.previousPowerValid) {
                accumulator.energyWh +=
                    0.5 * (accumulator.previousPowerW + *summary.powerW) * dt / 3600.0;
            }
            if (summary.utilizationPercent) {
                accumulator.utilizationWeightedSum += *summary.utilizationPercent * dt;
                accumulator.utilizationSeconds += dt;
            }
        }
    }
    accumulator.hasPrevious = true;
    accumulator.previousAt = now;
    accumulator.previousPowerValid = summary.powerW.has_value();
    if (summary.powerW) {
        accumulator.previousPowerW = *summary.powerW;
        accumulator.powerSeen = true;
    }
    if (accumulator.powerSeen) {
        summary.energyWh = accumulator.energyWh;
    }
    if (accumulator.utilizationSeconds > 0) {
        summary.utilizationSinceStartPercent =
            accumulator.utilizationWeightedSum / accumulator.utilizationSeconds;
    }
}

Snapshot TelemetryAggregator::snapshot(std::uint64_t sequence, std::string timestampUtc,
                                       std::string runtimeVersion, TimePoint now) const {
    std::vector<MetricSample> current;
    std::optional<double> cpuUtilization;
    std::vector<std::string> unitWarnings;
    DomainSummary platform;
    DomainSummary cpu;
    DomainSummary gpu;
    DomainSummary npu;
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
        for (const auto& sample : current) {
            if (sample.kind == MetricKind::other || sample.unit.empty() ||
                unitConversionFor(sample.kind, sample.unit).recognized) {
                continue;
            }
            const std::string key = std::string(toString(sample.kind)) + '|' + sample.name +
                                    '|' + sample.unit;
            if (unitWarnings_.insert(key).second) {
                unitWarnings.push_back("Unrecognized unit '" + sample.unit + "' for " +
                                       toString(sample.kind) + " metric '" + sample.name +
                                       "'; value used as-is");
            }
        }

        platform = summarize(Domain::platform, now, std::nullopt);
        cpu = summarize(Domain::cpu, now, cpuUtilization);
        gpu = summarize(Domain::gpu, now, std::nullopt);
        npu = summarize(Domain::npu, now, std::nullopt);
        advanceAccumulator(Domain::platform, platform, now);
        advanceAccumulator(Domain::cpu, cpu, now);
        advanceAccumulator(Domain::gpu, gpu, now);
        advanceAccumulator(Domain::npu, npu, now);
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
    result.warnings = std::move(unitWarnings);
    result.platform = std::move(platform);
    result.cpu = std::move(cpu);
    result.gpu = std::move(gpu);
    result.npu = std::move(npu);
    result.metrics = std::move(current);
    return result;
}

std::size_t TelemetryAggregator::size() const {
    std::lock_guard lock(mutex_);
    return samples_.size();
}

}
