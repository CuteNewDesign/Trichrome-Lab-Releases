#include "input_icc.hpp"

#include "softloaf_trichrome/color_management.hpp"
#include <QtEndian>
#include <lcms2.h>
#include <cmath>
#include <memory>
#include <utility>

namespace softloaf::trichrome::desktop {
namespace {

using Profile = std::unique_ptr<void, decltype(&cmsCloseProfile)>;
using Transform = std::unique_ptr<void, decltype(&cmsDeleteTransform)>;

bool fail(QString* error, const QString& message) {
    if (error) *error = message;
    return false;
}

bool makeTransform(const QByteArray& data, Transform& transform,
                   QString* description, QString* error) {
    if (error) error->clear();
    if (description) description->clear();
    if (data.size() > kMaxInputIccBytes)
        return fail(error, "ICC exceeds 32 MiB / ICC 文件超过 32 MiB");
    const QString damaged = QStringLiteral("Invalid or truncated ICC / ICC 文件损坏或不完整");
    // LittleCMS can ignore out-of-bounds tags. For a calibration, a truncated
    // authoritative LUT must not silently fall back to a matrix in the file.
    if (data.size() < 132) return fail(error, damaged);
    const auto size = qFromBigEndian<quint32>(data.constData());
    if (size < 132 || size > data.size()) return fail(error, damaged);
    Profile input(cmsOpenProfileFromMem(data.constData(), size), cmsCloseProfile);
    if (!input || cmsGetTagCount(input.get()) != qFromBigEndian<qint32>(data.constData() + 128))
        return fail(error, damaged);

    const auto kind = cmsGetDeviceClass(input.get());
    const auto pcs = cmsGetPCS(input.get());
    if (cmsGetColorSpace(input.get()) != cmsSigRgbData ||
        (kind != cmsSigInputClass && kind != cmsSigDisplayClass && kind != cmsSigColorSpaceClass) ||
        (pcs != cmsSigXYZData && pcs != cmsSigLabData)) {
        return fail(error, "Choose an RGB input, display or color space ICC / 请选择 RGB 输入、显示或色彩空间 ICC");
    }

    // Use the same linear Rec.2020 definition as the export pipeline. Share
    // only immutable bytes across preview and export workers.
    static const auto bytes = color::CreateIccProfile(color::kRec2020Linear);
    Profile output(bytes.empty() ? nullptr : cmsOpenProfileFromMem(
        bytes.data(), static_cast<cmsUInt32Number>(bytes.size())), cmsCloseProfile);
    if (!output)
        return fail(error, "Cannot create linear Rec.2020 profile / 无法创建线性 Rec.2020 配置");

    // Prefer relative colorimetric. Scanner profiles can supply only A2B0
    // or D2B0, where the perceptual table carries the actual calibration.
    const bool onlyDefaultLut = !cmsIsTag(input.get(), cmsSigAToB1Tag) &&
        !cmsIsTag(input.get(), cmsSigDToB1Tag) &&
        (cmsIsTag(input.get(), cmsSigAToB0Tag) || cmsIsTag(input.get(), cmsSigDToB0Tag));
    transform.reset(cmsCreateTransform(input.get(), TYPE_RGB_FLT, output.get(), TYPE_RGB_FLT,
        onlyDefaultLut ? INTENT_PERCEPTUAL : INTENT_RELATIVE_COLORIMETRIC,
        cmsFLAGS_NOOPTIMIZE | cmsFLAGS_NOCACHE));
    if (!transform)
        return fail(error, "No usable ICC input transform / ICC 缺少可用的输入转换");

    const float probe[] = {0, 0, 0, 0.5f, 0.5f, 0.5f, 1, 1, 1};
    float result[9]{};
    cmsDoTransform(transform.get(), probe, result, 3);
    for (float v : result)
        if (!std::isfinite(v))
            return fail(error, "Invalid ICC output / ICC 转换结果无效");
    if (description) {
        wchar_t name[256]{};
        if (cmsGetProfileInfo(input.get(), cmsInfoDescription, "en", "US", name, sizeof(name)))
            *description = QString::fromWCharArray(name).simplified();
    }
    return true;
}

}  // namespace

bool ValidateInputIcc(const QByteArray& data, QString* description, QString* error) {
    Transform transform(nullptr, cmsDeleteTransform);
    return makeTransform(data, transform, description, error);
}

bool ApplyInputIcc(const QByteArray& data, cv::Mat& rgb, QString* error) {
    if (rgb.empty() || rgb.dims != 2 || rgb.type() != CV_32FC3 || !cv::checkRange(rgb))
        return fail(error, "ICC requires finite float RGB input / ICC 需要有效的浮点 RGB 输入");
    Transform transform(nullptr, cmsDeleteTransform);
    if (!makeTransform(data, transform, nullptr, error)) return false;
    // Keep source storage intact for before/after views. Row-wise transforms
    // handle non-contiguous crops without cloning or packing the input.
    cv::Mat dst(rgb.size(), CV_32FC3);
    cv::parallel_for_(cv::Range(0, rgb.rows), [&](const cv::Range& rows) {
        for (int y = rows.start; y < rows.end; ++y)
            cmsDoTransform(transform.get(), rgb.ptr<float>(y), dst.ptr<float>(y), rgb.cols);
    });
    if (!cv::checkRange(dst))
        return fail(error, "Non-finite ICC output / ICC 转换产生了无效数值");
    rgb = std::move(dst);
    return true;
}

}  // namespace softloaf::trichrome::desktop
