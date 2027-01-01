#include "app/options.h"
#include "telemetry/aggregator.h"
#include "telemetry/json.h"
#include "telemetry/metric_mapper.h"

#include <cmath>
#include <functional>
#include <iostream>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace {

int failures = 0;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            std::cerr << __FILE__ << ':' << __LINE__ << ": check failed: " #condition "\n"; \
            ++failures; \
        } \
    } while (false)

bool near(double left, double right) {
    return std::abs(left - right) < 0.0001;
}

ipt::MetricSample makeSample(std::string name, std::string device, double value,
                         std::optional<std::uint32_t> pid = std::nullopt,
                         std::string descriptor = {}) {
    ipt::MetricSample result;
    result.name = std::move(name);
    result.device = std::move(device);
    result.descriptor = std::move(descriptor);
    result.value = value;
    result.pid = pid;
    if (pid) {
        result.processName = "process-" + std::to_string(*pid) + ".exe";
    }
    return result;
}

void testClassification() {
    using ipt::Domain;
    using ipt::MetricKind;

    const auto package = ipt::classifyMetric(makeSample("pkg-pwr", "Package 0", 12.0));
    CHECK(package.domain == Domain::platform);
    CHECK(package.kind == MetricKind::power);

    const auto core = ipt::classifyMetric(makeSample("core-temp", "Core 3", 70.0));
    CHECK(core.domain == Domain::cpu);
    CHECK(core.kind == MetricKind::temperature);

    const auto npu = ipt::classifyMetric(
        makeSample("xpu_neural_utilization", "Intel NPU", 20.0, 42));
    CHECK(npu.domain == Domain::npu);
    CHECK(npu.kind == MetricKind::utilization);

    const auto gpu = ipt::classifyMetric(
        makeSample("xpu_neural_utilization", "Intel Arc GPU", 20.0, 42));
    CHECK(gpu.domain == Domain::gpu);

    const auto unknown = ipt::classifyMetric(
        makeSample("xpu_neural_utilization", "Unknown accelerator", 20.0, 42));
    CHECK(unknown.domain == Domain::other);

    const auto threeD = ipt::classifyMetric(
        makeSample("xpu_3d_utilization", "Unknown accelerator", 20.0, 42));
    CHECK(threeD.domain == Domain::gpu);

    const auto cpuFreq = ipt::classifyMetric(
        makeSample("cpu-frequency-continuous", "Core 0", 2400.0));
    CHECK(cpuFreq.domain == Domain::cpu);
    CHECK(cpuFreq.kind == MetricKind::frequency);

    const auto npuFreq = ipt::classifyMetric(makeSample("NPU-FREQ", "Intel NPU", 1400.0));
    CHECK(npuFreq.domain == Domain::npu);
    CHECK(npuFreq.kind == MetricKind::frequency);
}

void testAggregation() {
    using ipt::Domain;
    using ipt::TelemetryAggregator;

    const TelemetryAggregator::TimePoint start{};
    TelemetryAggregator aggregator;
    aggregator.ingest({
        makeSample("pkg-pwr", "Package 0", 10.0),
        makeSample("pkg-pwr", "Package 1", 5.0),
        makeSample("soc-pwr", "SoC", 99.0),
        makeSample("vccia-pwr", "Package 0", 7.0),
        makeSample("vccgt-pwr", "Intel Arc GPU", 3.0),
        makeSample("dgfx-pwr", "Intel Arc GPU", 4.0),
        makeSample("npu-pwr", "Intel NPU", 2.0),
        makeSample("soc-temp", "SoC", 50.0),
        makeSample("core-temp", "Core 0", 60.0),
        makeSample("core-temp", "Core 1", 72.0),
        makeSample("xpu_compute_utilization", "Intel Arc GPU", 20.0, 1, "Compute"),
        makeSample("xpu_compute_utilization", "Intel Arc GPU", 30.0, 2, "Compute"),
        makeSample("xpu_3d_utilization", "Intel Arc GPU", 40.0, 1, "3D"),
        makeSample("xpu_copy_utilization", "Intel Arc GPU", 70.0, 1, "Copy"),
        makeSample("xpu_neural_utilization", "Intel NPU", 25.0, 3, "Neural"),
        makeSample("xpu_neural_utilization", "Intel NPU", 35.0, 4, "Neural"),
        makeSample("xpu_neural_utilization", "Unknown accelerator", 90.0, 5, "Neural"),
        makeSample("cpu-frequency-continuous", "Core 0", 2400.0),
        makeSample("cpu-frequency-continuous", "Core 1", 4800.0),
        makeSample("NPU-FREQ", "Intel NPU", 1400.0)
    }, start);
    aggregator.setCpuUtilization(33.0, start);

    const auto snapshot = aggregator.snapshot(7, "2026-01-02T03:04:05Z", "0.4.0", start);
    CHECK(snapshot.sequence == 7);
    CHECK(snapshot.platform.powerW && near(*snapshot.platform.powerW, 15.0));
    CHECK(snapshot.platform.temperatureC && near(*snapshot.platform.temperatureC, 50.0));
    CHECK(snapshot.cpu.powerW && near(*snapshot.cpu.powerW, 7.0));
    CHECK(snapshot.cpu.temperatureC && near(*snapshot.cpu.temperatureC, 72.0));
    CHECK(snapshot.cpu.utilizationPercent && near(*snapshot.cpu.utilizationPercent, 33.0));
    CHECK(snapshot.gpu.powerW && near(*snapshot.gpu.powerW, 7.0));
    CHECK(snapshot.gpu.utilizationPercent && near(*snapshot.gpu.utilizationPercent, 70.0));
    CHECK(snapshot.npu.powerW && near(*snapshot.npu.powerW, 2.0));
    CHECK(snapshot.npu.utilizationPercent && near(*snapshot.npu.utilizationPercent, 60.0));
    CHECK(!snapshot.npu.temperatureC);
    CHECK(snapshot.cpu.frequencyMHzMean && near(*snapshot.cpu.frequencyMHzMean, 3600.0));
    CHECK(snapshot.cpu.frequencyMHzMax && near(*snapshot.cpu.frequencyMHzMax, 4800.0));
    CHECK(snapshot.npu.frequencyMHzMean && near(*snapshot.npu.frequencyMHzMean, 1400.0));
    CHECK(snapshot.npu.frequencyMHzMax && near(*snapshot.npu.frequencyMHzMax, 1400.0));
    CHECK(snapshot.metrics.size() == 20);

    const auto expired = aggregator.snapshot(8, "later", "0.4.0",
                                              start + TelemetryAggregator::sampleTtl +
                                                  std::chrono::seconds(1));
    CHECK(expired.metrics.empty());
    CHECK(!expired.platform.powerW);
    CHECK(!expired.cpu.utilizationPercent);
}

void testPlatformPowerFallbackAndAggregatePreference() {
    using ipt::TelemetryAggregator;
    const TelemetryAggregator::TimePoint start{};
    TelemetryAggregator aggregator;
    aggregator.ingest({
        makeSample("soc-pwr", "SoC", 8.0),
        makeSample("xpu_compute_utilization", "Intel Arc GPU", 80.0, std::nullopt, "Compute"),
        makeSample("xpu_compute_utilization", "Intel Arc GPU", 20.0, 1, "Compute"),
        makeSample("xpu_compute_utilization", "Intel Arc GPU", 30.0, 2, "Compute")
    }, start);

    const auto snapshot = aggregator.snapshot(1, "now", "test", start);
    CHECK(snapshot.platform.powerW && near(*snapshot.platform.powerW, 8.0));
    CHECK(snapshot.gpu.utilizationPercent && near(*snapshot.gpu.utilizationPercent, 80.0));
}

void testPowerPrefersAggregateOverProcessSum() {
    using ipt::TelemetryAggregator;
    const TelemetryAggregator::TimePoint start{};
    TelemetryAggregator aggregator;
    aggregator.ingest({
        makeSample("pkg-pwr", "Package 0", 10.0),
        makeSample("pkg-pwr", "Package 0", 4.0, 1),
        makeSample("pkg-pwr", "Package 0", 6.0, 2),
        makeSample("vccgt-pwr", "Intel Arc GPU", 3.0, 1),
        makeSample("vccgt-pwr", "Intel Arc GPU", 4.0, 2)
    }, start);

    const auto snapshot = aggregator.snapshot(1, "now", "test", start);
    CHECK(snapshot.platform.powerW && near(*snapshot.platform.powerW, 10.0));
    CHECK(snapshot.gpu.powerW && near(*snapshot.gpu.powerW, 7.0));
}

void testUnitNormalization() {
    using ipt::TelemetryAggregator;
    const TelemetryAggregator::TimePoint start{};
    TelemetryAggregator aggregator;

    auto milliwatt = makeSample("pkg-pwr", "Package 0", 15000.0);
    milliwatt.unit = "mW";
    auto celsius = makeSample("core-temp", "Core 0", 65.0);
    celsius.unit = "C";
    auto ratio = makeSample("xpu_compute_utilization", "Intel Arc GPU", 0.5,
                            std::nullopt, "Compute");
    ratio.unit = "ratio";
    auto unknown = makeSample("vccia-pwr", "Package 0", 42.0);
    unknown.unit = "furlongs";
    auto intelCelsius = makeSample("soc-temp", "SoC", 45.0);
    intelCelsius.unit = "oC";
    aggregator.ingest({milliwatt, celsius, ratio, unknown, intelCelsius}, start);

    const auto snapshot = aggregator.snapshot(1, "now", "test", start);
    CHECK(snapshot.platform.powerW && near(*snapshot.platform.powerW, 15.0));
    CHECK(snapshot.platform.temperatureC && near(*snapshot.platform.temperatureC, 45.0));
    CHECK(snapshot.cpu.temperatureC && near(*snapshot.cpu.temperatureC, 65.0));
    CHECK(snapshot.gpu.utilizationPercent && near(*snapshot.gpu.utilizationPercent, 50.0));
    CHECK(snapshot.cpu.powerW && near(*snapshot.cpu.powerW, 42.0));
    bool warned = false;
    for (const auto& warning : snapshot.warnings) {
        if (warning.find("furlongs") != std::string::npos) {
            warned = true;
        }
    }
    CHECK(warned);

    const auto again = aggregator.snapshot(2, "now", "test", start);
    CHECK(again.warnings.empty());
}

void testSupportFromCapabilities() {
    const std::string json = R"({
        "capabilities": [
            {"name": "soc-temp"},
            {"name": "core-temp"},
            {"name": "vccia-pwr"},
            {"name": "npu-pwr"},
            {"name": "xpu_neural_utilization"},
            {"name": "cpu-frequency-continuous"},
            {"name": "NPU-FREQ"}
        ]
    })";
    const auto support = ipt::supportFromCapabilities(json);
    CHECK(support.platform.temperature);
    CHECK(!support.platform.power);
    CHECK(!support.platform.utilization);
    CHECK(!support.platform.frequency);
    CHECK(support.cpu.temperature);
    CHECK(support.cpu.power);
    CHECK(support.cpu.utilization);
    CHECK(support.cpu.frequency);
    CHECK(!support.gpu.temperature);
    CHECK(!support.gpu.power);
    CHECK(!support.gpu.utilization);
    CHECK(!support.gpu.frequency);
    CHECK(!support.npu.temperature);
    CHECK(support.npu.power);
    CHECK(support.npu.utilization);
    CHECK(support.npu.frequency);

    const auto empty = ipt::supportFromCapabilities("{}");
    CHECK(!empty.platform.temperature);
    CHECK(!empty.cpu.power);
    CHECK(!empty.gpu.utilization);
    CHECK(!empty.npu.utilization);
    CHECK(!empty.cpu.frequency);
    CHECK(!empty.npu.frequency);
    CHECK(empty.cpu.utilization);
}

void testAverageWindow() {
    using ipt::TelemetryAggregator;
    const TelemetryAggregator::TimePoint start{};

    TelemetryAggregator wide;
    wide.setAverageWindow(std::chrono::seconds(5));
    wide.ingest({makeSample("pkg-pwr", "Package 0", 10.0)}, start);
    wide.ingest({makeSample("pkg-pwr", "Package 0", 20.0)}, start + std::chrono::seconds(2));
    const auto averaged = wide.snapshot(1, "now", "test", start + std::chrono::seconds(3));
    CHECK(averaged.platform.powerW && near(*averaged.platform.powerW, 15.0));

    TelemetryAggregator narrow;
    narrow.setAverageWindow(std::chrono::seconds(1));
    narrow.ingest({makeSample("pkg-pwr", "Package 0", 10.0)}, start);
    narrow.ingest({makeSample("pkg-pwr", "Package 0", 20.0)}, start + std::chrono::seconds(2));
    const auto latest = narrow.snapshot(1, "now", "test", start + std::chrono::seconds(3));
    CHECK(latest.platform.powerW && near(*latest.platform.powerW, 20.0));
}

void testCumulativeEnergyAndUtilization() {
    using ipt::TelemetryAggregator;
    const TelemetryAggregator::TimePoint start{};
    TelemetryAggregator aggregator;
    aggregator.setAverageWindow(std::chrono::seconds(1));
    const auto neural = [](double value) {
        return makeSample("xpu_neural_utilization", "Intel NPU", value, std::nullopt, "Neural");
    };

    aggregator.ingest({makeSample("pkg-pwr", "Package 0", 10.0), neural(50.0)}, start);
    const auto first = aggregator.snapshot(1, "t0", "test", start);
    CHECK(first.platform.powerW && near(*first.platform.powerW, 10.0));
    CHECK(first.platform.energyWh && near(*first.platform.energyWh, 0.0));
    CHECK(!first.npu.utilizationSinceStartPercent);

    aggregator.ingest({makeSample("pkg-pwr", "Package 0", 10.0), neural(50.0)},
                      start + std::chrono::seconds(10));
    const auto second = aggregator.snapshot(2, "t10", "test", start + std::chrono::seconds(10));
    CHECK(second.platform.energyWh &&
          near(*second.platform.energyWh, 10.0 * 10.0 / 3600.0));
    CHECK(second.npu.utilizationSinceStartPercent &&
          near(*second.npu.utilizationSinceStartPercent, 50.0));

    aggregator.ingest({makeSample("pkg-pwr", "Package 0", 20.0), neural(100.0)},
                      start + std::chrono::seconds(20));
    const auto third = aggregator.snapshot(3, "t20", "test", start + std::chrono::seconds(20));
    const double expectedEnergy = 10.0 * 10.0 / 3600.0 + 15.0 * 10.0 / 3600.0;
    CHECK(third.platform.energyWh && near(*third.platform.energyWh, expectedEnergy));
    CHECK(third.npu.utilizationSinceStartPercent &&
          near(*third.npu.utilizationSinceStartPercent, 75.0));
}

void testUtilizationIsClamped() {
    using ipt::TelemetryAggregator;
    const TelemetryAggregator::TimePoint start{};
    TelemetryAggregator aggregator;
    aggregator.ingest({
        makeSample("xpu_compute_utilization", "Intel NPU", 80.0, 1, "Compute"),
        makeSample("xpu_compute_utilization", "Intel NPU", 50.0, 2, "Compute")
    }, start);
    aggregator.setCpuUtilization(140.0, start);

    const auto snapshot = aggregator.snapshot(1, "now", "test", start);
    CHECK(snapshot.npu.utilizationPercent && near(*snapshot.npu.utilizationPercent, 100.0));
    CHECK(snapshot.cpu.utilizationPercent && near(*snapshot.cpu.utilizationPercent, 100.0));
}

void testExpiredSeriesArePruned() {
    using ipt::TelemetryAggregator;
    const TelemetryAggregator::TimePoint start{};
    TelemetryAggregator aggregator;
    aggregator.ingest({makeSample("pkg-pwr", "Package 0", 10.0)}, start);
    CHECK(aggregator.size() == 1);

    const auto later = start + TelemetryAggregator::sampleTtl + std::chrono::seconds(1);
    aggregator.ingest({makeSample("npu-pwr", "Intel NPU", 2.0)}, later);
    CHECK(aggregator.size() == 1);
    const auto snapshot = aggregator.snapshot(1, "now", "test", later);
    CHECK(snapshot.metrics.size() == 1);
    CHECK(snapshot.metrics.front().name == "npu-pwr");

    aggregator.ingest({}, later + TelemetryAggregator::sampleTtl + std::chrono::seconds(1));
    CHECK(aggregator.size() == 0);
}

void testJson() {
    ipt::Snapshot snapshot;
    snapshot.sequence = 3;
    snapshot.timestampUtc = "2026-01-02T03:04:05Z";
    snapshot.runtimeVersion = "0.4.0";
    snapshot.cpu.powerW = 12.5;
    snapshot.cpu.supported.power = true;
    snapshot.cpu.frequencyMHzMean = 3600.0;
    snapshot.cpu.frequencyMHzMax = 4800.0;
    snapshot.gpu.utilizationPercent = std::numeric_limits<double>::quiet_NaN();
    snapshot.warnings.push_back("line\n\"quoted\"");
    auto metric = makeSample("core-temp", "Core \"0\"", 61.0);
    metric = ipt::classifyMetric(std::move(metric));
    metric.unit = "C";
    metric.timestampNs = 123;
    snapshot.metrics.push_back(std::move(metric));

    const std::string json = ipt::snapshotToJson(snapshot);
    CHECK(json.find("\"schemaVersion\":\"1.0\"") != std::string::npos);
    CHECK(json.find("\"powerW\":12.5") != std::string::npos);
    CHECK(json.find("\"powerWSupported\":true") != std::string::npos);
    CHECK(json.find("\"frequencyMHzMean\":3600") != std::string::npos);
    CHECK(json.find("\"frequencyMHzMax\":4800") != std::string::npos);
    CHECK(json.find("\"utilizationPercent\":null") != std::string::npos);
    CHECK(json.find("Core \\\"0\\\"") != std::string::npos);
    CHECK(json.find("line\\n\\\"quoted\\\"") != std::string::npos);
    CHECK(json.find("\"timestampNs\":123") != std::string::npos);
    CHECK(json.find("\"pid\":null") != std::string::npos);
    CHECK(ipt::escapeJson(std::string(1, '\x01')) == "\\u0001");
}

void testOptions() {
    using ipt::Command;

    const auto defaults = ipt::parseOptions({});
    CHECK(defaults.options.has_value());
    CHECK(defaults.options->command == Command::menu);
    CHECK(defaults.options->intervalMs == 1000);

    const auto implicitMonitor = ipt::parseOptions({"--once"});
    CHECK(implicitMonitor.options.has_value());
    CHECK(implicitMonitor.options->command == Command::monitor);

    const auto menu = ipt::parseOptions({"menu"});
    CHECK(menu.options.has_value());
    CHECK(menu.options->command == Command::menu);

    const auto monitor = ipt::parseOptions({
        "monitor", "--interval-ms", "500", "--duration-sec", "10", "--format", "json",
        "--output", "telemetry.jsonl", "--pipe", "CustomPipe", "--runtime-dir", "runtime"
    });
    CHECK(monitor.options.has_value());
    CHECK(monitor.options->intervalMs == 500);
    CHECK(monitor.options->durationSec == 10);
    CHECK(monitor.options->format == "json");
    CHECK(monitor.options->pipeName == "CustomPipe");

    const auto setup = ipt::parseOptions({"setup", "--accept-terms", "--force"});
    CHECK(setup.options.has_value());
    CHECK(setup.options->command == Command::setup);
    CHECK(setup.options->acceptTerms);
    CHECK(setup.options->force);

    CHECK(!ipt::parseOptions({"unknown"}).options);
    CHECK(!ipt::parseOptions({"monitor", "--interval-ms", "99"}).options);
    CHECK(!ipt::parseOptions({"monitor", "--once", "--duration-sec", "2"}).options);
    CHECK(!ipt::parseOptions({"monitor", "--no-pipe", "--pipe", "x"}).options);
    CHECK(!ipt::parseOptions({"setup", "--once"}).options);
    CHECK(!ipt::parseOptions({"monitor", "--format", "xml"}).options);
    CHECK(!ipt::parseOptions({"monitor", "--avg-window-sec", "0"}).options);
    CHECK(!ipt::parseOptions({"monitor", "--avg-window-sec", "3601"}).options);
    const auto windowed = ipt::parseOptions({"monitor", "--avg-window-sec", "30"});
    CHECK(windowed.options.has_value());
    CHECK(windowed.options->avgWindowSec == 30);
    CHECK(ipt::usage().find("capabilities") != std::string::npos);
}

void run(const char* name, const std::function<void()>& test) {
    const int before = failures;
    test();
    std::cout << (failures == before ? "[PASS] " : "[FAIL] ") << name << '\n';
}

}

int main() {
    run("classification", testClassification);
    run("aggregation", testAggregation);
    run("platform fallback and aggregate preference", testPlatformPowerFallbackAndAggregatePreference);
    run("power aggregate preference", testPowerPrefersAggregateOverProcessSum);
    run("unit normalization", testUnitNormalization);
    run("support from capabilities", testSupportFromCapabilities);
    run("average window", testAverageWindow);
    run("cumulative energy and utilization", testCumulativeEnergyAndUtilization);
    run("utilization clamp", testUtilizationIsClamped);
    run("expired series pruning", testExpiredSeriesArePruned);
    run("json", testJson);
    run("options", testOptions);

    if (failures != 0) {
        std::cerr << failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "All core tests passed\n";
    return 0;
}
