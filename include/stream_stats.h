#pragma once

#include <array>
#include <span>
#include <cstdint>
#include "config.h"

/// Welford's online algorithm for streaming mean/variance plus a histogram.
struct StreamStats {
    size_t count = 0;
    double mean = 0.0;
    double m2 = 0.0;
    std::array<uint32_t, HISTOGRAM_BINS> histogram{};

    void update(std::span<const uint16_t> data) {
        for (uint16_t val : data) {
            count++;
            double delta = val - mean;
            mean += delta / count;
            double delta2 = val - mean;
            m2 += delta * delta2;
            histogram[val / 256]++;
        }
    }

    [[nodiscard]] double variance() const {
        return (count > 1) ? m2 / count : 0.0;
    }

    void reset() { *this = StreamStats{}; }
};
