#pragma once

#include "jumpup_steer_probe_types.hpp"

namespace jumpup::steer::probe {

[[nodiscard]] ProbeTelemetry run_probe(const ProbeOptions& opts);

}  // namespace jumpup::steer::probe
