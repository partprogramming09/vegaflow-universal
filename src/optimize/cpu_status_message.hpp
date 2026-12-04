#pragma once

#include <cstdint>
#include <string>

namespace vegaflow {

// Status line after isolating background processes: EcoQoS and secondary-core counts are reported apart.
std::string DescribeBackgroundIsolation(uint32_t eco_qos_processes, uint32_t moved_to_secondary_cores);

} // namespace vegaflow
