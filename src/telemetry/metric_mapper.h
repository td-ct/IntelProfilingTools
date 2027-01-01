#pragma once

#include "telemetry/types.h"

#include <string>

namespace ipt {

MetricSample classifyMetric(MetricSample sample);
std::string seriesKey(const MetricSample& sample);
SupportMap supportFromCapabilities(const std::string& capabilitiesJson);

}
