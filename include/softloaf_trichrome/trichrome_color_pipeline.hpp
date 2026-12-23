#pragma once

#include <array>
#include <string_view>

#include <opencv2/core.hpp>

#include "softloaf_trichrome/color_management.hpp"
#include "softloaf_trichrome/image_buf.hpp"

namespace softloaf::trichrome {

inline constexpr const char* kTrichromeNativeSpace = "trichrome_native_linear";
inline constexpr const char* kTrichromeWorkingSpace = "rec_2020_linear";

// A measured calibration can replace this compatibility fallback without
// changing the downstream working/display/export topology. The matrix always
// maps filter-normalized Trichrome Native Linear values to XYZ D65.
struct TrichromeCalibration {
    std::array<double, 3> filter_response_scale{1.0, 1.0, 1.0};
    color::Mat3 native_to_xyz_d65{};
    std::string_view id;
    bool measured = false;
};

inline TrichromeCalibration LegacySrgbAssumptionCalibration() {
    return {
        {1.0, 1.0, 1.0},
        color::RgbToXyzMatrix(color::kSrgb),
        "legacy_srgb_assumption_v1",
        false,
    };
}

inline ImageBuf ConvertTrichromeNativeToLinearRec2020(
    const ImageBuf& native,
    const TrichromeCalibration& calibration) {
    ImageBuf out;
    if (native.empty() || native.data.type() != CV_32FC3 ||
        native.state != ColorState::kTrichromeNativeLinear ||
        native.color_space != kTrichromeNativeSpace) {
        return out;
    }

    out = native;
    // ImageBuf copies share cv::Mat storage: create() would reuse it and
    // overwrite native samples when making a display copy for native export.
    out.data = cv::Mat(native.height(), native.width(), CV_32FC3);
    const color::Mat3 xyz_d65_to_rec2020 =
        color::XyzToColorSpaceMatrix(color::kD65, color::kRec2020Linear);
    const color::Mat3 native_to_rec2020 =
        color::Mul(xyz_d65_to_rec2020, calibration.native_to_xyz_d65);
    for (int y = 0; y < native.height(); ++y) {
        const auto* src = native.data.ptr<cv::Vec3f>(y);
        auto* dst = out.data.ptr<cv::Vec3f>(y);
        for (int x = 0; x < native.width(); ++x) {
            const color::Vec3 normalized = {
                static_cast<double>(src[x][0]) * calibration.filter_response_scale[0],
                static_cast<double>(src[x][1]) * calibration.filter_response_scale[1],
                static_cast<double>(src[x][2]) * calibration.filter_response_scale[2],
            };
            const color::Vec3 rec2020 = color::Mul(native_to_rec2020, normalized);
            dst[x] = {
                static_cast<float>(rec2020[0]),
                static_cast<float>(rec2020[1]),
                static_cast<float>(rec2020[2]),
            };
        }
    }
    out.state = ColorState::kWorkingLinear;
    out.color_space = kTrichromeWorkingSpace;
    return out;
}

// Native analysis export branches BEFORE calibration and working-space mapping.
inline ImageBuf PrepareTrichromeLinearOutput(
    const ImageBuf& native, const TrichromeCalibration& calibration,
    bool preserve_native) {
    if (native.empty() || native.data.type() != CV_32FC3 ||
        native.state != ColorState::kTrichromeNativeLinear ||
        native.color_space != kTrichromeNativeSpace) return {};
    return preserve_native ? native : ConvertTrichromeNativeToLinearRec2020(native, calibration);
}

}  // namespace softloaf::trichrome
