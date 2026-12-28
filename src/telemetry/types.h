#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ipt {

enum class Domain {
    platform,
    cpu,
    gpu,
    npu,
    other
};

enum class MetricKind {
    power,
    temperature,
    utilization,
    other
};

constexpr const char* toString(Domain domain) {
    switch (domain) {
        case Domain::platform: return "platform";
        case Domain::cpu: return "cpu";
        case Domain::gpu: return "gpu";
        case Domain::npu: return "npu";
        case Domain::other: return "other";
    }
    return "other";
}

constexpr const char* toString(MetricKind kind) {
    switch (kind) {
        case MetricKind::power: return "power";
        case MetricKind::temperature: return "temperature";
        case MetricKind::utilization: return "utilization";
        case MetricKind::other: return "other";
    }
    return "other";
}

struct MetricSample {
    std::string name;
    std::string device;
    std::string descriptor;
    std::string unit;
    std::string processName;
    std::optional<std::uint32_t> pid;
    std::optional<std::uint64_t> timestampNs;
    std::optional<std::uint64_t> durationNs;
    double value = 0.0;
    Domain domain = Domain::other;
    MetricKind kind = MetricKind::other;
};

struct DomainSummary {
    std::optional<double> temperatureC;
    std::optional<double> powerW;
    std::optional<double> utilizationPercent;
};

struct Snapshot {
    std::uint64_t sequence = 0;
    std::string timestampUtc;
    std::string runtimeVersion;
    DomainSummary platform;
    DomainSummary cpu;
    DomainSummary gpu;
    DomainSummary npu;
    std::vector<MetricSample> metrics;
    std::vector<std::string> warnings;
};

}
