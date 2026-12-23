#include "export_writer.hpp"
#include "qt_path_utils.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <vector>

#include <QCoreApplication>
#include <QFile>
#include <opencv2/imgproc.hpp>

#include <tiffio.h>

#include "softloaf_trichrome/color_management.hpp"
#include "softloaf_trichrome/dng_writer.hpp"
#include "softloaf_trichrome/trichrome_color_pipeline.hpp"

namespace softloaf::trichrome::desktop {

namespace {
QByteArray labSoftware() {
    return (QStringLiteral("Trichrome Lab ") + QCoreApplication::applicationVersion()).trimmed().toUtf8();
}

void AddDngPreviews(const cv::Mat& linear_rgb, const color::Mat3& to_srgb,
                    dng::DngWriteOptions& opt) {
    const double scale = std::min(1.0, 1600.0 / std::max(linear_rgb.cols, linear_rgb.rows));
    cv::Mat reduced;
    cv::resize(linear_rgb, reduced,
               cv::Size(std::max(1, int(std::lround(linear_rgb.cols * scale))),
                        std::max(1, int(std::lround(linear_rgb.rows * scale)))),
               0, 0, cv::INTER_AREA);
    opt.preview_rgb8.create(reduced.rows, reduced.cols, CV_8UC3);
    for (int y = 0; y < reduced.rows; ++y)
        for (int x = 0; x < reduced.cols; ++x) {
            const auto p = reduced.at<cv::Vec3f>(y,x);
            const auto encoded = color::ConvertLinearRgbToEncoded(
                color::kSrgb, to_srgb, {p[0],p[1],p[2]});
            auto& dst = opt.preview_rgb8.at<cv::Vec3b>(y,x);
            for (int c = 0; c < 3; ++c)
                dst[c] = uint8_t(std::lround(std::clamp(encoded[c], 0.0, 1.0) * 255));
        }
    const double ts = std::min(1.0, 256.0 / std::max(reduced.cols, reduced.rows));
    cv::resize(opt.preview_rgb8, opt.thumbnail_rgb8,
               cv::Size(std::max(1, int(std::lround(reduced.cols * ts))),
                        std::max(1, int(std::lround(reduced.rows * ts)))),
               0, 0, cv::INTER_AREA);
    opt.preview_icc = color::CreateIccProfile(color::kSrgb);
}
}

bool WriteNativeLinearExport(const ImageBuf& image, bool as_dng,
                             const QString& path, QString* reason,
                             const CompositeMetadata& metadata) {
    if (image.empty() || image.data.type() != CV_32FC3 ||
        image.state != ColorState::kTrichromeNativeLinear ||
        image.color_space != kTrichromeNativeSpace) {
        if (reason) *reason = QStringLiteral("Expected pre-CCM Trichrome Native Linear image");
        return false;
    }
    if (!cv::checkRange(image.data, true, nullptr,
                        -std::numeric_limits<double>::max(),
                        std::numeric_limits<double>::max())) {
        if (reason) *reason = QStringLiteral("Non-finite native sample");
        return false;
    }
    const char* description =
        "Trichrome Native Linear; RGB channel merge before CCM; gamma=1.0; "
        "scale=1.0; no per-channel normalization; no ICC; "
        "uint16=round(clamp(sample,0,1)*65535); orientation=top-left; "
        "source RAW black/white-level decoding and demosaicing retained.";
    if (as_dng) {
        dng::DngWriteOptions options;
        options.primaries = dng::DngPrimaries::kNativeLinear;
        options.storage_gamma = 1.0;
        options.scale = 1.0;
        options.baseline_exposure = 0.0;
        options.unique_camera_model = "Trichrome Lab Native Linear";
        options.source_metadata = metadata;
        if (!metadata.system_identity.empty()) options.unique_camera_model = metadata.system_identity;
        options.software = labSoftware().toStdString();
        options.has_custom_color_matrix = true;
        // Required DNG metadata only; NEVER multiply the stored samples by it.
        options.color_matrix_xyz_to_cam = color::Invert(
            LegacySrgbAssumptionCalibration().native_to_xyz_d65);
        options.image_description = "Trichrome Lab - Native Linear RGB";
        options.processing_description = std::string(description) +
            " DNG ColorMatrix1=legacy_srgb_assumption_v1 (unmeasured fallback; "
            "metadata only, not applied to stored pixels); not an untagged DNG.";
        AddDngPreviews(image.data, color::Mul(
            color::Invert(color::RgbToXyzMatrix(color::kSrgb)),
            LegacySrgbAssumptionCalibration().native_to_xyz_d65), options);
        std::string error;
        const bool ok = dng::WriteLinearDng(image.data,
            std::filesystem::path(path.toStdU16String()), options, &error);
        if (!ok) QFile::remove(path);
        if (reason) *reason = ok ? QStringLiteral("ok") : QString::fromStdString(error);
        return ok;
    }
#ifdef _WIN32
    const std::filesystem::path native_path(TiffWidePath(path));
    TIFF* tif = TIFFOpenW(native_path.c_str(), "w");
#else
    const QByteArray encoded = QFile::encodeName(path);
    TIFF* tif = TIFFOpen(encoded.constData(), "w");
#endif
    if (!tif) {
        if (reason) *reason = QStringLiteral("TIFFOpen failed");
        return false;
    }
    // No ICC / primaries / whitepoint tags: these are native channel values,
    // not Rec.2020 or sRGB values with the profile merely stripped off.
    std::vector<uint16_t> transfer(65536);
    for (size_t i = 0; i < transfer.size(); ++i) transfer[i] = static_cast<uint16_t>(i);
    bool ok = TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, uint32_t(image.width())) &&
        TIFFSetField(tif, TIFFTAG_IMAGELENGTH, uint32_t(image.height())) &&
        TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3) &&
        TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 16) &&
        TIFFSetField(tif, TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_UINT) &&
        TIFFSetField(tif, TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT) &&
        TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG) &&
        TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB) &&
        TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_NONE) &&
        TIFFSetField(tif, TIFFTAG_SOFTWARE, labSoftware().constData()) &&
        TIFFSetField(tif, TIFFTAG_IMAGEDESCRIPTION, description) &&
        TIFFSetField(tif, TIFFTAG_TRANSFERFUNCTION,
                     transfer.data(), transfer.data(), transfer.data()) &&
        TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, TIFFDefaultStripSize(tif, 0));
    std::vector<uint16_t> row(size_t(image.width()) * 3);
    for (int y = 0; y < image.height() && ok; ++y) {
        const auto* src = image.data.ptr<cv::Vec3f>(y);
        for (int x = 0; x < image.width(); ++x)
            for (int c = 0; c < 3; ++c)
                row[size_t(x) * 3 + c] = uint16_t(std::lround(
                    std::clamp(double(src[x][c]), 0.0, 1.0) * 65535.0));
        ok = TIFFWriteScanline(tif, row.data(), uint32_t(y), 0) >= 0;
    }
    TIFFClose(tif);
    if (!ok) QFile::remove(path);
    if (reason) *reason = ok ? QStringLiteral("ok") : QStringLiteral("Native TIFF write failed");
    return ok;
}

bool WriteConfiguredExport(const ImageBuf& image, const QString& format,
                           const QString& output_color_space, int bit_depth,
                           const QString& path, QString* reason,
                           const CompositeMetadata& metadata, const DcpSettings& dcp,
                           QImage* preview_out) {
    if (preview_out) *preview_out = QImage();
    if (format == "dng_dcp") return WriteDcpDng(image, path, metadata, dcp, reason, preview_out);
    if (IsNativeLinearExportFormat(format))
        return WriteNativeLinearExport(image, IsDngExportFormat(format), path, reason, metadata);
    if (format == "dng") return WriteExportDng(image, path, reason, metadata);
    if (format == "tiff") return WriteExport(image, output_color_space, bit_depth, path, reason);
    if (reason) *reason = QStringLiteral("Unknown export format");
    return false;
}

bool WriteExport(const ImageBuf& image, const QString& output_color_space,
                 int bit_depth, const QString& path, QString* reason, const QString& curve,
                 const CompositeMetadata& metadata, bool zip) {
    if (image.empty() || image.data.type() != CV_32FC3) {
        if (reason) *reason = QStringLiteral("Expected non-empty linear RGB image");
        return false;
    }
    const color::RgbColorSpace* src_space =
        color::LookupColorSpace(image.color_space);
    if (!src_space) {
        if (reason) *reason = QStringLiteral("Unknown source color space");
        return false;
    }
    const color::RgbColorSpace* dst_space =
        color::LookupColorSpace(output_color_space.toStdString());
    if (!dst_space) {
        if (reason) *reason = QStringLiteral("Unknown output color space");
        return false;
    }
    auto encoding=*dst_space;
    std::string title;
    if(!curve.isEmpty()){
        bool valid=false;
        double g=curve.toDouble(&valid);
        if(curve=="sRGB") encoding.transfer=color::TransferCurve::kSrgb;
        else if(valid && g>=1 && g<=3){
            encoding.transfer=g==1?color::TransferCurve::kLinear:color::TransferCurve::kGamma;
            encoding.gamma=g;
        }else { if(reason)*reason="Unsupported gamma";return false; }
        title=output_color_space.section("_linear",0,0).toStdString()+" / TRC "+curve.toStdString();
        encoding.label=title;
        dst_space=&encoding;
    }

#ifdef _WIN32
    const std::filesystem::path native_path(TiffWidePath(path));
    TIFF* tif = TIFFOpenW(native_path.c_str(), "w");
#else
    const QByteArray encoded_path = QFile::encodeName(path);
    TIFF* tif = TIFFOpen(encoded_path.constData(), "w");
#endif
    if (!tif) {
        if (reason) *reason = QStringLiteral("TIFFOpen failed");
        return false;
    }

    const uint16_t bits = bit_depth >= 16 ? 16 : 8;
    bool ok = TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, static_cast<uint32_t>(image.width())) &&
              TIFFSetField(tif, TIFFTAG_IMAGELENGTH, static_cast<uint32_t>(image.height())) &&
              TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3) &&
              TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, bits) &&
              TIFFSetField(tif, TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT) &&
              TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG) &&
              TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB) &&
              TIFFSetField(tif, TIFFTAG_SOFTWARE, labSoftware().constData()) &&
              TIFFSetField(tif, TIFFTAG_COMPRESSION, zip?COMPRESSION_ADOBE_DEFLATE:COMPRESSION_NONE);
    if(zip)ok=ok&&TIFFSetField(tif,TIFFTAG_PREDICTOR,PREDICTOR_HORIZONTAL);
    const auto& ex=metadata.representative;
    if(ex.available){
        TIFFSetField(tif,TIFFTAG_MAKE,ex.make.c_str());
        TIFFSetField(tif,TIFFTAG_MODEL,ex.model.c_str());
        if(ex.date_time_original.size()==19)TIFFSetField(tif,TIFFTAG_DATETIME,ex.date_time_original.c_str());
    }
    const std::vector<unsigned char> icc = color::CreateIccProfile(*dst_space);
    ok=ok&&!icc.empty();
    if (ok) {
        ok = TIFFSetField(tif, TIFFTAG_ICCPROFILE,
                          static_cast<uint32_t>(icc.size()), icc.data());
    }
    if (ok) TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, TIFFDefaultStripSize(tif, 0));

    const color::Mat3 matrix =
        color::ColorSpaceToColorSpaceMatrix(*src_space, *dst_space);
    if (bits == 16) {
        std::vector<uint16_t> row(static_cast<size_t>(image.width()) * 3);
        for (int y = 0; y < image.height() && ok; ++y) {
            const auto* src = image.data.ptr<cv::Vec3f>(y);
            for (int x = 0; x < image.width(); ++x) {
                const color::Vec3 rgb = color::ConvertLinearRgbToEncoded(
                    *dst_space, matrix, {src[x][0], src[x][1], src[x][2]});
                for (int c = 0; c < 3; ++c) row[3 * x + c] = static_cast<uint16_t>(
                    std::lround(std::clamp(rgb[c], 0.0, 1.0) * 65535.0));
            }
            ok = TIFFWriteScanline(tif, row.data(), static_cast<uint32_t>(y), 0) >= 0;
        }
    } else {
        std::vector<uint8_t> row(static_cast<size_t>(image.width()) * 3);
        for (int y = 0; y < image.height() && ok; ++y) {
            const auto* src = image.data.ptr<cv::Vec3f>(y);
            for (int x = 0; x < image.width(); ++x) {
                const color::Vec3 rgb = color::ConvertLinearRgbToEncoded(
                    *dst_space, matrix, {src[x][0], src[x][1], src[x][2]});
                for (int c = 0; c < 3; ++c) row[3 * x + c] = static_cast<uint8_t>(
                    std::lround(std::clamp(rgb[c], 0.0, 1.0) * 255.0));
            }
            ok = TIFFWriteScanline(tif, row.data(), static_cast<uint32_t>(y), 0) >= 0;
        }
    }
    const char* failure = "TIFF scanline write failed";
    if (ok) {
        failure = "TIFF directory write failed";
        ok = TIFFWriteDirectory(tif);
    }
    // Make/model belong to the main IFD. A LinearRaw file may identify its
    // camera without carrying any of the fields for an EXIF subdirectory.
    // libtiff cannot serialize an empty custom directory.
    const bool hasExif = ex.shutter > 0 || ex.aperture > 0 || ex.focal_length > 0 ||
                         ex.iso || !ex.lens_model.empty() || ex.date_time_original.size() == 19;
    if (ok && ex.available && hasExif) {
        failure = "TIFF EXIF write failed";
        TIFFCreateEXIFDirectory(tif);
        if(ex.shutter>0)TIFFSetField(tif,EXIFTAG_EXPOSURETIME,ex.shutter);
        if(ex.aperture>0)TIFFSetField(tif,EXIFTAG_FNUMBER,ex.aperture);
        if(ex.focal_length>0)TIFFSetField(tif,EXIFTAG_FOCALLENGTH,ex.focal_length);
        if(!ex.lens_model.empty())TIFFSetField(tif,EXIFTAG_LENSMODEL,ex.lens_model.c_str());
        if(ex.date_time_original.size()==19)TIFFSetField(tif,EXIFTAG_DATETIMEORIGINAL,ex.date_time_original.c_str());
        uint16_t iso=std::min(ex.iso,65535u);
        if(iso)TIFFSetField(tif,EXIFTAG_ISOSPEEDRATINGS,1,&iso);
        uint64_t offset=0;
        ok=TIFFWriteCustomDirectory(tif,&offset)&&TIFFSetDirectory(tif,0)&&
           TIFFSetField(tif,TIFFTAG_EXIFIFD,offset)&&TIFFRewriteDirectory(tif);
    }
    TIFFClose(tif);
    if (!ok) {
        QFile::remove(path);
        if (reason) *reason = QString::fromLatin1(failure);
        return false;
    }
    if (reason) *reason = QStringLiteral("ok");
    return true;
}


bool WriteExportDng(const ImageBuf& image, const QString& path, QString* reason,
                    const CompositeMetadata& metadata) {
    if (image.empty() || image.data.type() != CV_32FC3) {
        if (reason) *reason = QStringLiteral("Expected non-empty linear RGB image");
        return false;
    }
    if (!cv::checkRange(image.data, true, nullptr,
                        -std::numeric_limits<double>::max(),
                        std::numeric_limits<double>::max())) {
        if (reason) *reason = QStringLiteral("Non-finite DNG sample");
        return false;
    }
    const color::RgbColorSpace* src_space =
        color::LookupColorSpace(image.color_space);
    if (!src_space) {
        if (reason) *reason = QStringLiteral("Unknown source color space");
        return false;
    }

    // The custom DNG writer's container boundary is linear sRGB. Convert from
    // the declared working buffer explicitly so Rec.2020 is never interpreted
    // as linear sRGB by accident.
    cv::Mat linear_srgb(image.height(), image.width(), CV_32FC3);
    const color::Mat3 src_to_srgb =
        color::ColorSpaceToColorSpaceMatrix(*src_space, color::kSrgb);
    for (int y = 0; y < image.height(); ++y) {
        const auto* src = image.data.ptr<cv::Vec3f>(y);
        auto* dst = linear_srgb.ptr<cv::Vec3f>(y);
        for (int x = 0; x < image.width(); ++x) {
            const color::Vec3 rgb = color::Mul(
                src_to_srgb,
                color::Vec3{src[x][0], src[x][1], src[x][2]});
            dst[x] = {static_cast<float>(rgb[0]),
                      static_cast<float>(rgb[1]),
                      static_cast<float>(rgb[2])};
        }
    }

    if (!cv::checkRange(linear_srgb, true, nullptr,
                        -std::numeric_limits<double>::max(),
                        std::numeric_limits<double>::max())) {
        if (reason) *reason = QStringLiteral("DNG color conversion overflow");
        return false;
    }
    // toStdU16String → fs::path: Windows 宽字符/中文路径安全, macOS 直接 UTF-8
    const std::filesystem::path native_path(path.toStdU16String());
    dng::DngWriteOptions opt;   // 默认 scale=0.5 / BaselineExposure=+1EV
    opt.source_metadata = metadata;
    opt.software = labSoftware().toStdString();
    // Converted ProPhoto data MUST NOT match a native-camera/system DCP.
    opt.unique_camera_model = "Trichrome Lab Rendered ProPhoto v1";
    opt.image_description = "Trichrome Lab - Rendered Linear DNG";
    opt.processing_description = "Linear sRGB converted to ProPhoto D50; "
        "gamma=1.8 storage with LinearizationTable; scale=0.5; BaselineExposure=1 EV.";
    AddDngPreviews(linear_srgb, color::ColorSpaceToColorSpaceMatrix(
        color::kSrgb, color::kSrgb), opt);
    std::string err;
    if (!dng::WriteLinearDng(linear_srgb, native_path, opt, &err)) {
        QFile::remove(path);
        if (reason) *reason = QString::fromStdString(err);
        return false;
    }
    if (reason) *reason = QStringLiteral("ok");
    return true;
}

}  // namespace softloaf::trichrome::desktop
