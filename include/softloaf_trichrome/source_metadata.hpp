#pragma once
#include <string>

namespace softloaf::trichrome {
// Descriptive source metadata only. Never copy CFA, orientation, raw levels,
// embedded camera matrices or opaque MakerNote offsets onto merged RGB pixels.
struct SourceCaptureMetadata {
    bool available = false;
    std::string filename, make, model, lens_make, lens_model, body_serial, lens_serial;
    std::string date_time_original;
    double shutter = 0, aperture = 0, focal_length = 0;
    unsigned iso = 0;
};
struct CompositeMetadata {
    SourceCaptureMetadata representative;
    std::string system_identity;
    std::string provenance_json;
};
}
