#include "input_icc.hpp"
#include "softloaf_trichrome/color_management.hpp"

#include <lcms2.h>
#include <cmath>
#include <iostream>
#include <limits>
#include <memory>
#include <stdexcept>

namespace color = softloaf::trichrome::color;
namespace desktop = softloaf::trichrome::desktop;

namespace {

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

QByteArray profile(const color::RgbColorSpace& space) {
    const auto bytes = color::CreateIccProfile(space);
    require(!bytes.empty(), "build sample profile");
    return {reinterpret_cast<const char*>(bytes.data()), static_cast<qsizetype>(bytes.size())};
}

QByteArray save(cmsHPROFILE h) {
    cmsUInt32Number size = 0;
    require(cmsSaveProfileToMem(h, nullptr, &size) && size, "measure sample profile");
    QByteArray bytes(size, '\0');
    require(cmsSaveProfileToMem(h, bytes.data(), &size), "serialize sample profile");
    return bytes;
}

void checkRgb(const cv::Vec3f& actual, const color::Vec3& expected, const char* message) {
    for (int c = 0; c < 3; ++c)
        require(std::abs(actual[c] - expected[c]) < 0.0004, message);
}

void checkMatrixAndCurves() {
    const auto srgb = profile(color::kSrgb);
    QString label, error = "stale";
    require(desktop::ValidateInputIcc(srgb, &label, &error) && label == "sRGB" && error.isEmpty(),
            "validate RGB display profile and description");
    const auto matrix = color::LinearSrgbToColorSpaceMatrix(color::kRec2020Linear);
    cv::Mat src(8, 12, CV_32FC3, cv::Scalar(.5, .25, .125));
    const auto original = src.clone();
    cv::Mat rgb = src(cv::Rect(2, 1, 7, 5));
    require(!rgb.isContinuous() && desktop::ApplyInputIcc(srgb, rgb, &error), "transform padded ROI");
    require(rgb.type() == CV_32FC3 && rgb.size() == cv::Size(7, 5), "keep dimensions and float type");
    const auto decoded = color::Mul(matrix, color::Vec3{
        color::DecodeSrgb(.5), color::DecodeSrgb(.25), color::DecodeSrgb(.125)});
    checkRgb(rgb.at<cv::Vec3f>(4, 6), decoded, "decode sRGB TRCs once before matrix");
    require(cv::norm(src, original, cv::NORM_INF) == 0, "mutated native samples");

    auto linear = color::kSrgb;
    linear.transfer = color::TransferCurve::kLinear;
    linear.gamma = 1.;
    rgb = src;
    require(desktop::ApplyInputIcc(profile(linear), rgb, &error), "linear matrix transform");
    checkRgb(rgb.at<cv::Vec3f>(0, 0), color::Mul(matrix, color::Vec3{.5, .25, .125}),
             "linear samples should receive only the matrix");

    cv::Mat ramp(256, 256, CV_32FC3);
    for (int i = 0; i < 65536; ++i) ramp.ptr<cv::Vec3f>()[i] = cv::Vec3f::all(i / 65535.f);
    ramp.at<cv::Vec3f>(255, 255)[0] = 1.25f;
    require(desktop::ApplyInputIcc(profile(color::kRec2020Linear), ramp, &error), "linear ramp");
    for (int i = 1; i < 65536; ++i)
        require(ramp.ptr<cv::Vec3f>()[i][1] > ramp.ptr<cv::Vec3f>()[i - 1][1], "lost precision");
    require(ramp.at<cv::Vec3f>(255, 255)[0] > 1.24f, "lost highlight headroom");
}

void checkInputLut() {
    // Synthetic scanner whose A2B0 swaps red and blue before mapping linear
    // sRGB to XYZ D50. The display matrix/TRC fallback would give another hue.
    std::unique_ptr<void, decltype(&cmsCloseProfile)> p(cmsCreate_sRGBProfile(), cmsCloseProfile);
    std::unique_ptr<cmsPipeline, decltype(&cmsPipelineFree)> lut(
        cmsPipelineAlloc(nullptr, 3, 3), cmsPipelineFree);
    require(p && lut, "allocate LUT profile");
    cmsSetDeviceClass(p.get(), cmsSigInputClass);
    cmsSetProfileVersion(p.get(), 4.3);
    cmsUInt16Number grid[24]{};
    for (int i = 0; i < 8; ++i) {
        const auto xyz = color::Mul(color::kXyzD50FromSrgbD50, color::Vec3{
            double(i & 1), double((i >> 1) & 1), double(i >> 2)});
        for (int c = 0; c < 3; ++c)
            grid[i * 3 + c] = static_cast<cmsUInt16Number>(std::lround(xyz[c] * 32768));
    }
    require(cmsPipelineInsertStage(lut.get(), cmsAT_END, cmsStageAllocToneCurves(nullptr, 3, nullptr)) &&
            cmsPipelineInsertStage(lut.get(), cmsAT_END, cmsStageAllocCLut16bit(nullptr, 2, 3, 3, grid)) &&
            cmsPipelineInsertStage(lut.get(), cmsAT_END, cmsStageAllocToneCurves(nullptr, 3, nullptr)) &&
            cmsWriteTag(p.get(), cmsSigAToB0Tag, lut.get()), "create A2B0 table");
    const auto bytes = save(p.get());
    cv::Mat rgb(1, 1, CV_32FC3, cv::Scalar(.125, .25, .75));
    require(desktop::ApplyInputIcc(bytes, rgb, nullptr), "transform using scanner LUT");
    checkRgb(rgb.at<cv::Vec3f>(0, 0),
             color::Mul(color::LinearSrgbToColorSpaceMatrix(color::kRec2020Linear),
                        color::Vec3{.75, .25, .125}), "A2B0 must take precedence over matrix/TRC");
}

void checkErrors() {
    const auto valid = profile(color::kSrgb);
    QString label, error;
    const auto reject = [&](const QByteArray& data) {
        label = "stale";
        error.clear();
        require(!desktop::ValidateInputIcc(data, &label, &error) && label.isEmpty() && !error.isEmpty(),
                "invalid profile accepted or missing error");
    };
    reject({});
    reject(valid.first(valid.size() - 1));
    reject(QByteArray(desktop::kMaxInputIccBytes + 1, '\0'));
    auto damaged = valid;
    damaged.replace(36, 4, "xxxx");
    reject(damaged);
    auto missingCurve = valid;
    missingCurve.replace("rTRC", "test");
    reject(missingCurve);
    auto wrong = valid;
    wrong.replace(16, 4, "GRAY");
    reject(wrong);
    wrong = valid;
    wrong.replace(12, 4, "prtr");
    reject(wrong);
    wrong = valid;
    wrong.replace(12, 4, "spac");
    require(desktop::ValidateInputIcc(wrong, nullptr, &error), "RGB color space profile");
    cv::Mat rgb(1, 1, CV_32FC3, cv::Scalar(.5, .25, .125));
    const auto original = rgb.clone();
    require(!desktop::ApplyInputIcc(damaged, rgb, &error) && cv::norm(original, rgb) == 0,
            "failed transform must leave source unchanged");
    rgb.at<cv::Vec3f>(0, 0)[0] = std::numeric_limits<float>::quiet_NaN();
    require(!desktop::ApplyInputIcc(valid, rgb, &error), "non-finite input");
    cv::Mat gray(1, 1, CV_32F, cv::Scalar(.5));
    require(!desktop::ApplyInputIcc(valid, gray, &error), "single-channel image");
}

}  // namespace

int main() {
    try {
        checkMatrixAndCurves();
        checkInputLut();
        checkErrors();
    } catch (const std::exception& e) {
        std::cerr << "ICC input test failed: " << e.what() << '\n';
        return 1;
    }
    return 0;
}
