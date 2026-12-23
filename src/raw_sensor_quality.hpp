#pragma once
#include <algorithm>
#include <libraw/libraw.h>
#include "softloaf_trichrome/raw_quality.hpp"
#include "softloaf_trichrome/raw_levels.hpp"

namespace softloaf::trichrome::desktop {
inline RawQuality InspectRawSaturation(LibRaw& raw) {
    RawQuality q;
    const auto& d = raw.imgdata;
    const auto& s = d.sizes;
    const auto& c = d.color;
    // Observed maxima are not a saturation threshold: a dark exposure is not
    // saturated just because it contains its own brightest sample.
    auto white = SelectTrustedRawWhiteLevel({c.black,
        {c.linear_max[0],c.linear_max[1],c.linear_max[2],c.linear_max[3]},
        c.maximum, 0});
    if (!white || *white > 65535) { q.status = "unknown_white_level"; return q; }
    q.white = *white;
    const bool mono = d.idata.filters == 0 && d.idata.colors == 1;
    if (!d.rawdata.raw_image || (!mono && !d.idata.filters) ||
        d.idata.is_foveon || (!mono && d.idata.colors != 3)) return q;
    const size_t stride = s.raw_pitch / sizeof(ushort);
    if (!s.width || !s.height || s.raw_pitch % sizeof(ushort) ||
        size_t(s.left_margin) + s.width > stride ||
        size_t(s.left_margin) + s.width > s.raw_width ||
        size_t(s.top_margin) + s.height > s.raw_height) {
        q.status = "invalid_raw_geometry"; return q;
    }
    for (int y = 0; y < s.height; ++y) {
        const auto* row = d.rawdata.raw_image + (size_t(y) + s.top_margin) * stride + s.left_margin;
        for (int x = 0; x < s.width; ++x) {
            int ch = mono ? 0 : raw.COLOR(y, x);
            if (ch == 3) ch = 1; // second green in a three-colour Bayer CFA
            if (ch < 0 || ch > 2) { q.status = "unsupported_cfa_channel"; return q; }
            const unsigned value = row[x];
            ++q.samples[ch];
            q.clipped[ch] += value >= q.white;
            q.maxima[ch] = std::max(q.maxima[ch], value);
        }
    }
    q.checked = true;
    q.status = "checked_original_visible_sensels";
    return q;
}
} // namespace softloaf::trichrome::desktop
