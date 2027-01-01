#include "telemetry/json.h"

#include <cmath>
#include <iomanip>
#include <locale>
#include <ostream>
#include <sstream>

namespace ipt {
namespace {

void appendString(std::ostringstream& output, const std::string& value) {
    output << '"' << escapeJson(value) << '"';
}

void appendNumber(std::ostringstream& output, double value) {
    if (std::isfinite(value)) {
        output << value;
    } else {
        output << "null";
    }
}

void appendOptionalNumber(std::ostringstream& output, const std::optional<double>& value) {
    if (value) {
        appendNumber(output, *value);
    } else {
        output << "null";
    }
}

void appendOptionalUint(std::ostringstream& output,
                        const std::optional<std::uint64_t>& value) {
    if (value) {
        output << *value;
    } else {
        output << "null";
    }
}

void appendDomain(std::ostringstream& output, const DomainSummary& domain) {
    output << "{\"temperatureC\":";
    appendOptionalNumber(output, domain.temperatureC);
    output << ",\"powerW\":";
    appendOptionalNumber(output, domain.powerW);
    output << ",\"utilizationPercent\":";
    appendOptionalNumber(output, domain.utilizationPercent);
    output << ",\"energyWh\":";
    appendOptionalNumber(output, domain.energyWh);
    output << ",\"utilizationSinceStartPercent\":";
    appendOptionalNumber(output, domain.utilizationSinceStartPercent);
    output << ",\"frequencyMHzMean\":";
    appendOptionalNumber(output, domain.frequencyMHzMean);
    output << ",\"frequencyMHzMax\":";
    appendOptionalNumber(output, domain.frequencyMHzMax);
    output << ",\"temperatureCSupported\":" << (domain.supported.temperature ? "true" : "false");
    output << ",\"powerWSupported\":" << (domain.supported.power ? "true" : "false");
    output << ",\"utilizationPercentSupported\":"
           << (domain.supported.utilization ? "true" : "false");
    output << ",\"frequencyMHzSupported\":" << (domain.supported.frequency ? "true" : "false");
    output << '}';
}

}

std::string escapeJson(const std::string& value) {
    std::ostringstream output;
    for (const unsigned char character : value) {
        switch (character) {
            case '"': output << "\\\""; break;
            case '\\': output << "\\\\"; break;
            case '\b': output << "\\b"; break;
            case '\f': output << "\\f"; break;
            case '\n': output << "\\n"; break;
            case '\r': output << "\\r"; break;
            case '\t': output << "\\t"; break;
            default:
                if (character < 0x20) {
                    constexpr char digits[] = "0123456789abcdef";
                    output << "\\u00" << digits[(character >> 4) & 0x0f]
                           << digits[character & 0x0f];
                } else {
                    output << static_cast<char>(character);
                }
        }
    }
    return output.str();
}

std::string snapshotToJson(const Snapshot& snapshot) {
    std::ostringstream output;
    output.imbue(std::locale::classic());
    output << std::setprecision(10);
    output << "{\"schemaVersion\":\"1.0\",\"sequence\":" << snapshot.sequence
           << ",\"timestampUtc\":";
    appendString(output, snapshot.timestampUtc);
    output << ",\"runtime\":{\"name\":\"Intel Unified Telemetry\",\"version\":";
    appendString(output, snapshot.runtimeVersion);
    output << "},\"domains\":{\"platform\":";
    appendDomain(output, snapshot.platform);
    output << ",\"cpu\":";
    appendDomain(output, snapshot.cpu);
    output << ",\"gpu\":";
    appendDomain(output, snapshot.gpu);
    output << ",\"npu\":";
    appendDomain(output, snapshot.npu);
    output << "},\"metrics\":[";

    for (std::size_t index = 0; index < snapshot.metrics.size(); ++index) {
        const auto& metric = snapshot.metrics[index];
        if (index != 0) {
            output << ',';
        }
        output << "{\"name\":";
        appendString(output, metric.name);
        output << ",\"domain\":";
        appendString(output, toString(metric.domain));
        output << ",\"kind\":";
        appendString(output, toString(metric.kind));
        output << ",\"device\":";
        appendString(output, metric.device);
        output << ",\"descriptor\":";
        appendString(output, metric.descriptor);
        output << ",\"unit\":";
        appendString(output, metric.unit);
        output << ",\"value\":";
        appendNumber(output, metric.value);
        output << ",\"pid\":";
        if (metric.pid) {
            output << *metric.pid;
        } else {
            output << "null";
        }
        output << ",\"processName\":";
        if (metric.processName.empty()) {
            output << "null";
        } else {
            appendString(output, metric.processName);
        }
        output << ",\"timestampNs\":";
        appendOptionalUint(output, metric.timestampNs);
        output << ",\"durationNs\":";
        appendOptionalUint(output, metric.durationNs);
        output << '}';
    }

    output << "],\"warnings\":[";
    for (std::size_t index = 0; index < snapshot.warnings.size(); ++index) {
        if (index != 0) {
            output << ',';
        }
        appendString(output, snapshot.warnings[index]);
    }
    output << "]}";
    return output.str();
}

}
