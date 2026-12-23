#pragma once
#include <array>
#include <cstdint>
#include <string>

namespace softloaf::trichrome {
// Counts refer to original visible sensels, NEVER interpolated RGB or previews.
struct RawQuality {
    std::string source;
    std::string role;
    std::string status = "unsupported_raw_layout";
    bool checked = false;
    unsigned white = 0;
    int source_channel = -1; // -1: all measured channels (monochrome conversion)
    std::array<uint64_t, 3> samples{};
    std::array<uint64_t, 3> clipped{};
    std::array<unsigned, 3> maxima{};
    uint64_t selectedSamples() const {
        return source_channel >= 0 && source_channel < 3 ? samples[source_channel]
            : samples[0] + samples[1] + samples[2];
    }
    uint64_t selectedClipped() const {
        return source_channel >= 0 && source_channel < 3 ? clipped[source_channel]
            : clipped[0] + clipped[1] + clipped[2];
    }
};
} // namespace softloaf::trichrome
