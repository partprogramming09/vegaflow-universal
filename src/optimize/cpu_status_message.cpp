#include "optimize/cpu_status_message.hpp"

namespace vegaflow {

std::string DescribeBackgroundIsolation(uint32_t eco_qos_processes, uint32_t moved_to_secondary_cores) {
    const std::string head = "Aislamiento de procesos de fondo ejecutado: ";
    const uint32_t eco = eco_qos_processes;
    const uint32_t moved = moved_to_secondary_cores;
    if (eco == 0 && moved == 0) return head + "ningún proceso de fondo cambió";
    return head + std::to_string(eco) + (eco == 1 ? " proceso" : " procesos") + " en modo ahorro (EcoQoS), " +
           std::to_string(moved) + (moved == 1 ? " movido" : " movidos") + " a núcleos secundarios";
}

} // namespace vegaflow
