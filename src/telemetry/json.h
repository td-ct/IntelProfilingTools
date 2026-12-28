#pragma once

#include "telemetry/types.h"

#include <string>

namespace ipt {

std::string escapeJson(const std::string& value);
std::string snapshotToJson(const Snapshot& snapshot);

}
