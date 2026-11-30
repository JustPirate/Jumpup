#include "jumpup/bw_meter/types.hpp"

#include <algorithm>

namespace jumpup::bw_meter {

uint64_t compute_counter_delta(uint64_t prev,
                               uint64_t curr,
                               double dt_sec) noexcept {
    if (curr >= prev) {
        return curr - prev;
    }
    // Check for genuine 32-bit kernel counter wraparound vs counter reset.
    if (prev <= 0xFFFFFFFFULL) {
        const uint64_t wrapped = (0x100000000ULL - prev) + curr;
        // Cap plausible single-interval wraparound at 10 Gbps to prevent
        // sub-4 GiB driver/interface resets from inflating deltas.
        const double safe_dt = std::max(dt_sec, 0.001);
        const double max_plausible = 1.25e9 * safe_dt + 1.0e6;
        if (static_cast<double>(wrapped) <= max_plausible) {
            return wrapped;
        }
    }
    return 0ULL;
}

}  // namespace jumpup::bw_meter
