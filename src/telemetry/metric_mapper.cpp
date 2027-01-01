#include "telemetry/metric_mapper.h"

#include <algorithm>
#include <cctype>
#include <initializer_list>

namespace ipt {
namespace {

std::string lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return value;
}

bool contains(const std::string& value, const std::string& needle) {
    return value.find(needle) != std::string::npos;
}

Domain classifyXpu(const std::string& name, const std::string& device) {
    if (contains(device, "npu") || contains(device, "ai boost") ||
        contains(device, "neural processing")) {
        return Domain::npu;
    }

    const bool explicitGpu = contains(device, "gpu") || contains(device, "graphics") ||
        contains(device, "arc") || contains(device, "iris") || contains(device, "uhd") ||
        contains(device, "xe graphics");
    if (explicitGpu || contains(name, "_3d_") || contains(name, "_copy_") ||
        contains(name, "_video_")) {
        return Domain::gpu;
    }

    return Domain::other;
}

void appendKeyPart(std::string& key, const std::string& value) {
    key += std::to_string(value.size());
    key += ':';
    key += value;
    key += '|';
}

}

MetricSample classifyMetric(MetricSample sample) {
    const std::string name = lower(sample.name);
    const std::string device = lower(sample.device);

    if (name == "pkg-pwr" || name == "soc-pwr") {
        sample.domain = Domain::platform;
        sample.kind = MetricKind::power;
    } else if (name == "vccia-pwr") {
        sample.domain = Domain::cpu;
        sample.kind = MetricKind::power;
    } else if (name == "vccgt-pwr" || name == "dgfx-pwr") {
        sample.domain = Domain::gpu;
        sample.kind = MetricKind::power;
    } else if (name == "npu-pwr") {
        sample.domain = Domain::npu;
        sample.kind = MetricKind::power;
    } else if (name == "soc-temp") {
        sample.domain = Domain::platform;
        sample.kind = MetricKind::temperature;
    } else if (name == "core-temp") {
        sample.domain = Domain::cpu;
        sample.kind = MetricKind::temperature;
    } else if (name == "dgfx-temp" || name == "igfx-temp" || name == "gpu-temp") {
        sample.domain = Domain::gpu;
        sample.kind = MetricKind::temperature;
    } else if (contains(name, "npu") && contains(name, "temp")) {
        sample.domain = Domain::npu;
        sample.kind = MetricKind::temperature;
    } else if (name == "cpu-frequency-continuous") {
        sample.domain = Domain::cpu;
        sample.kind = MetricKind::frequency;
    } else if (name == "npu-freq") {
        sample.domain = Domain::npu;
        sample.kind = MetricKind::frequency;
    } else if (contains(name, "freq")) {
        sample.kind = MetricKind::frequency;
    } else if (name == "cpu_utilization_%") {
        sample.domain = Domain::cpu;
        sample.kind = MetricKind::utilization;
    } else if (name.rfind("xpu_", 0) == 0 && contains(name, "_utilization")) {
        sample.domain = classifyXpu(name, device);
        sample.kind = MetricKind::utilization;
    } else if (contains(name, "pwr") || contains(name, "power")) {
        sample.kind = MetricKind::power;
    } else if (contains(name, "temp")) {
        sample.kind = MetricKind::temperature;
    } else if (contains(name, "utilization")) {
        sample.kind = MetricKind::utilization;
    }

    return sample;
}

std::string seriesKey(const MetricSample& sample) {
    std::string key;
    appendKeyPart(key, sample.name);
    appendKeyPart(key, sample.device);
    appendKeyPart(key, sample.descriptor);
    appendKeyPart(key, sample.pid ? std::to_string(*sample.pid) : "-");
    return key;
}

namespace {

bool mentions(const std::string& json, const std::string& name) {
    return json.find('"' + name + '"') != std::string::npos;
}

bool anyOf(const std::string& json, std::initializer_list<const char*> names) {
    for (const char* name : names) {
        if (mentions(json, name)) {
            return true;
        }
    }
    return false;
}

}

SupportMap supportFromCapabilities(const std::string& capabilitiesJson) {
    SupportMap support;
    support.platform.temperature = mentions(capabilitiesJson, "soc-temp");
    support.platform.power = anyOf(capabilitiesJson, {"pkg-pwr", "soc-pwr"});
    support.cpu.temperature = mentions(capabilitiesJson, "core-temp");
    support.cpu.power = mentions(capabilitiesJson, "vccia-pwr");
    // CPU utilization always has the GetSystemTimes fallback.
    support.cpu.utilization = true;
    support.gpu.temperature = anyOf(capabilitiesJson, {"dgfx-temp", "igfx-temp", "gpu-temp"});
    support.gpu.power = anyOf(capabilitiesJson, {"vccgt-pwr", "dgfx-pwr"});
    support.gpu.utilization = anyOf(capabilitiesJson, {"xpu_3d_utilization",
                                                       "xpu_compute_utilization",
                                                       "xpu_copy_utilization",
                                                       "xpu_video_utilization"});
    support.npu.power = mentions(capabilitiesJson, "npu-pwr");
    support.npu.utilization = anyOf(capabilitiesJson, {"xpu_neural_utilization",
                                                       "xpu_compute_utilization"});
    support.cpu.frequency = mentions(capabilitiesJson, "cpu-frequency-continuous");
    support.npu.frequency = mentions(capabilitiesJson, "NPU-FREQ");
    // NPU temperature stays false: no known capability name exists for it.
    return support;
}

}
