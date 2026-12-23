#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <limits>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include <QCoreApplication>
#include <QDir>
#include "qt_path_utils.hpp"
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QUuid>
#include <QXmlStreamReader>

#include <opencv2/core.hpp>
#include "dcp_profile_test.hpp"  // Include SDK types before libtiff's deprecated integer aliases.
#include <tiffio.h>

#include "export_writer.hpp"
#include "softloaf_trichrome/color_management.hpp"
#include "softloaf_trichrome/composer.hpp"
#include "softloaf_trichrome/dng_writer.hpp"

namespace fs = std::filesystem;
using softloaf::trichrome::ImageBuf;
namespace color = softloaf::trichrome::color;
namespace desktop = softloaf::trichrome::desktop;

namespace {

int failures = 0;

void Check(bool condition, const std::string& message) {
    if (!condition) {
        ++failures;
        std::cerr << "FAIL: " << message << '\n';
    }
}

ImageBuf Pattern(int width, int height) {
    ImageBuf image;
    image.data.create(height, width, CV_32FC3);
    for (int y = 0; y < height; ++y) {
        auto* row = image.data.ptr<cv::Vec3f>(y);
        for (int x = 0; x < width; ++x) {
            const float u = static_cast<float>(x) / std::max(1, width - 1);
            const float v = static_cast<float>(y) / std::max(1, height - 1);
            row[x] = {1.15f * u - 0.05f, 0.9f * v + 0.03f,
                      0.75f * (1.0f - u) + 0.15f * v};
        }
    }
    image.state = softloaf::trichrome::ColorState::kWorkingLinear;
    image.color_space = "rec_2020_linear";
    return image;
}

struct TiffInfo {
    uint32_t width = 0;
    uint32_t height = 0;
    uint16_t bits = 0;
    uint16_t samples = 0;
    uint16_t compression = 0;
    uint32_t icc_size = 0;
    std::vector<uint16_t> first_pixel;
};

TiffInfo ReadTiff(const QString& path) {
    TiffInfo info;
#ifdef _WIN32
    const fs::path native(desktop::TiffWidePath(path));
    TIFF* tif = TIFFOpenW(native.c_str(), "r");
#else
    const QByteArray encoded = QFile::encodeName(path);
    TIFF* tif = TIFFOpen(encoded.constData(), "r");
#endif
    if (!tif) return info;
    TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &info.width);
    TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &info.height);
    TIFFGetField(tif, TIFFTAG_BITSPERSAMPLE, &info.bits);
    TIFFGetField(tif, TIFFTAG_SAMPLESPERPIXEL, &info.samples);
    TIFFGetField(tif, TIFFTAG_COMPRESSION, &info.compression);
    void* icc = nullptr;
    TIFFGetField(tif, TIFFTAG_ICCPROFILE, &info.icc_size, &icc);
    if (info.width && info.samples == 3 && (info.bits == 8 || info.bits == 16)) {
        std::vector<unsigned char> row(static_cast<size_t>(TIFFScanlineSize(tif)));
        if (TIFFReadScanline(tif, row.data(), 0, 0) >= 0) {
            info.first_pixel.resize(3);
            if (info.bits == 16) {
                const auto* p = reinterpret_cast<const uint16_t*>(row.data());
                std::copy_n(p, 3, info.first_pixel.begin());
            } else {
                std::copy_n(row.begin(), 3, info.first_pixel.begin());
            }
        }
    }
    TIFFClose(tif);
    return info;
}

void TestColorSpacesAndDepths(const QString& root) {
    const ImageBuf image = Pattern(37, 23);
    for (const color::RgbColorSpace* space : color::kExportColorSpaces) {
        for (const int depth : {8, 16}) {
            const QString path = QDir(root).filePath(
                QString::fromUtf8(space->id.data()) + QString("_%1.tiff").arg(depth));
            QString reason;
            Check(desktop::WriteExport(image, QString::fromUtf8(space->id.data()),
                                       depth, path, &reason),
                  "write " + std::string(space->id) + " " + std::to_string(depth));
            const TiffInfo info = ReadTiff(path);
            Check(info.width == 37 && info.height == 23, "dimensions " + std::string(space->id));
            Check(info.bits == depth && info.samples == 3, "layout " + std::string(space->id));
            Check(info.compression == COMPRESSION_NONE, "compression " + std::string(space->id));
            Check(info.icc_size > 128, "ICC present " + std::string(space->id));
            Check(info.first_pixel.size() == 3, "pixel readable " + std::string(space->id));
            if (info.first_pixel.size() == 3) {
                const color::Mat3 matrix = color::ColorSpaceToColorSpaceMatrix(
                    color::kRec2020Linear, *space);
                const color::Vec3 encoded = color::ConvertLinearRgbToEncoded(
                    *space, matrix, {-0.05, 0.03, 0.75});
                const double scale = depth == 16 ? 65535.0 : 255.0;
                for (int c = 0; c < 3; ++c) {
                    const auto expected = static_cast<uint16_t>(std::lround(
                        std::clamp(encoded[c], 0.0, 1.0) * scale));
                    Check(std::abs(static_cast<int>(info.first_pixel[c]) - expected) <= 1,
                          "encoded pixel " + std::string(space->id));
                }
            }
        }
    }
}

void TestStudioTiffMetadata(const QString& root) {
    for (bool full : {false, true}) {
        softloaf::trichrome::CompositeMetadata metadata;
        auto& capture = metadata.representative;
        capture.available = true;
        capture.make = "Trichrome Test";
        capture.model = "Synthetic LinearRaw";
        if (full) {
            capture.shutter = 1.0 / 125;
            capture.aperture = 5.6;
            capture.focal_length = 105;
            capture.lens_model = "Macro";
            capture.iso = 100;
            capture.date_time_original = "2026:12:13 01:00:00";
        }
        const QString path = QDir(root).filePath(full ? "full.tif" : "model-only.tif");
        QString reason;
        const bool written = desktop::WriteExport(Pattern(64, 48), "display_p3", 16,
                                                   path, &reason, "sRGB", metadata, true);
        Check(written, "metadata TIFF: " + reason.toStdString());
        if (!written) continue;
        const auto info = ReadTiff(path);
        Check(info.compression == COMPRESSION_ADOBE_DEFLATE && info.icc_size > 128 &&
              info.bits == 16 && info.first_pixel.size() == 3, "Studio ZIP TIFF with ICC");
#ifdef _WIN32
        TIFF* tif = TIFFOpenW(desktop::TiffWidePath(path).c_str(), "r");
#else
        TIFF* tif = TIFFOpen(QFile::encodeName(path).constData(), "r");
#endif
        Check(tif != nullptr, "read TIFF metadata");
        if (!tif) continue;
        char* model = nullptr;
        Check(TIFFGetField(tif, TIFFTAG_MODEL, &model) && model && model == capture.model,
              "preserve camera model");
        uint64_t offset = 0;
        Check(bool(TIFFGetField(tif, TIFFTAG_EXIFIFD, &offset)) == full, "avoid empty EXIF IFD");
        if (full) {
            float exposure = 0;
            char* lens = nullptr;
            Check(offset && TIFFReadEXIFDirectory(tif, offset) &&
                  TIFFGetField(tif, EXIFTAG_EXPOSURETIME, &exposure) &&
                  std::abs(exposure - capture.shutter) < 1e-6 &&
                  TIFFGetField(tif, EXIFTAG_LENSMODEL, &lens) && lens && lens == capture.lens_model,
                  "read exposure and lens from EXIF");
        }
        TIFFClose(tif);
    }
}

void TestNativeLinearExports(const QString& root) {
    namespace tri = softloaf::trichrome;
    // Distinct off-diagonal values catch channel averages, luminance or swaps.
    tri::ProjectTrichromeGroup group;
    group.sensor_type = "bayer";
    for (const auto* role : {"red", "green", "blue"}) {
        tri::ProjectTrichromeSource source;
        source.role = role;
        source.path = role;
        group.sources.push_back(source);
    }
    const auto composed = tri::ComposeGroup(group, [](const fs::path& path) {
        ImageBuf frame = Pattern(5, 3);
        frame.state = tri::ColorState::kCameraLinear;
        frame.data.setTo(path == "red" ? cv::Scalar(0.13, 0.02, 0.01) :
                         path == "green" ? cv::Scalar(0.01, 0.37, 0.03) :
                                           cv::Scalar(0.02, 0.01, 0.61));
        return frame;
    });
    Check(composed.ok, "Bayer composition succeeds");
    if (!composed.ok) return;
    const ImageBuf native = composed.rgb;
    const cv::Mat original = native.data.clone();
    Check(cv::norm(native.data, cv::Mat(3, 5, CV_32FC3, cv::Scalar(0.13, 0.37, 0.61)),
                   cv::NORM_INF) < 1e-7, "merge extracts R/R, G/G, B/B only");
    auto calibration = tri::LegacySrgbAssumptionCalibration();
    calibration.filter_response_scale = {0.5, 0.8, 1.2};
    const auto untouched = tri::PrepareTrichromeLinearOutput(native, calibration, true);
    const auto working = tri::PrepareTrichromeLinearOutput(native, calibration, false);
    Check(untouched.state == tri::ColorState::kTrichromeNativeLinear &&
          untouched.color_space == tri::kTrichromeNativeSpace &&
          cv::norm(untouched.data, original, cv::NORM_INF) == 0,
          "native branch bypasses calibration and preserves exact samples");
    Check(working.color_space == tri::kTrichromeWorkingSpace &&
          cv::norm(working.data, original, cv::NORM_INF) > 0.01,
          "normal branch still maps color");
    Check(cv::norm(native.data, original, cv::NORM_INF) == 0,
          "creating display/working buffer does not mutate native export samples");

    ImageBuf ramp = Pattern(19, 7);
    ramp.state = tri::ColorState::kTrichromeNativeLinear;
    ramp.color_space = tri::kTrichromeNativeSpace;
    // Include exact boundaries, half-values and out-of-range samples.
    ramp.data.at<cv::Vec3f>(0, 0) = {0.0f, 0.5f, 1.0f};
    ramp.data.at<cv::Vec3f>(0, 1) = {-0.1f, 1.1f, 0.25f};
    const QString tif_path = QDir(root).filePath(QStringLiteral("原生 Linear.tiff"));
    const QString dng_path = QDir(root).filePath(QStringLiteral("原生 Linear.dng"));
    QString reason;
    tri::CompositeMetadata metadata;
    metadata.provenance_json = QStringLiteral(
        R"({"filename":"中文 & <色卡> \"测试\".RAW","role":"green"})").toUtf8().toStdString();
    Check(desktop::WriteConfiguredExport(ramp, "tiff_native_linear", "srgb", 8,
                                         tif_path, &reason), "native TIFF: " + reason.toStdString());
    Check(desktop::WriteConfiguredExport(ramp, "dng_native_linear", "acescg_linear", 8,
                                         dng_path, &reason, metadata), "native DNG: " + reason.toStdString());
#ifdef _WIN32
    TIFF* tif = TIFFOpenW(fs::path(tif_path.toStdWString()).c_str(), "r");
#else
    TIFF* tif = TIFFOpen(QFile::encodeName(tif_path).constData(), "r");
#endif
    Check(tif != nullptr, "open native TIFF");
    if (!tif) return;
    uint32_t icc_size = 0;
    void* icc = nullptr;
    float* primaries = nullptr;
    uint16_t bits = 0;
    uint16_t *tr = nullptr, *tg = nullptr, *tb = nullptr;
    char* description = nullptr;
    TIFFGetField(tif, TIFFTAG_BITSPERSAMPLE, &bits);
    Check(bits == 16, "native exports always 16 bit");
    Check(!TIFFGetField(tif, TIFFTAG_ICCPROFILE, &icc_size, &icc), "native TIFF has no ICC");
    Check(!TIFFGetField(tif, TIFFTAG_PRIMARYCHROMATICITIES, &primaries), "no assigned primaries");
    Check(!TIFFGetField(tif, TIFFTAG_WHITEPOINT, &primaries), "no assigned white point");
    Check(TIFFGetField(tif, TIFFTAG_IMAGEDESCRIPTION, &description) &&
          std::string(description).find("gamma=1.0") != std::string::npos,
          "native semantics recorded in metadata");
    Check(TIFFGetField(tif, TIFFTAG_TRANSFERFUNCTION, &tr, &tg, &tb) && tr && tg && tb,
          "explicit TIFF linear transfer function");
    if (tr && tg && tb)
        for (unsigned i = 0; i < 65536; ++i)
            if (tr[i] != i || tg[i] != i || tb[i] != i) {
                Check(false, "all TIFF transfer entries must be identity");
                break;
            }

    // Inspect the DNG container directly, not a raw processor's rendered image.
    QFile dng_file(dng_path);
    Check(dng_file.open(QIODevice::ReadOnly), "open native DNG");
    const QByteArray bytes = dng_file.readAll();
    auto u16 = [&](qsizetype pos) -> uint16_t {
        if (pos < 0 || pos + 2 > bytes.size()) { Check(false, "DNG bounds"); return 0; }
        return uint8_t(bytes[pos]) | (uint16_t(uint8_t(bytes[pos + 1])) << 8);
    };
    auto u32 = [&](qsizetype pos) -> uint32_t { return u16(pos) | (uint32_t(u16(pos + 2)) << 16); };
    Check(u16(0) == 0x4949 && u16(2) == 42, "DNG TIFF header");
    const uint32_t ifd = u32(4);
    std::map<uint16_t, qsizetype> entries;
    for (unsigned i = 0; i < u16(ifd); ++i) {
        const qsizetype pos = ifd + 2 + i * 12;
        entries[u16(pos)] = pos;
    }
    Check(u16(entries[262] + 8) == 2 && u32(entries[254] + 8) == 1,
          "IFD0 is RGB display thumbnail, not RAW");
    Check(entries.count(34675) == 1 && u32(entries[50970] + 8) == 2,
          "thumbnail explicitly identifies sRGB");
    Check(entries.count(50721) == 1 && entries.count(50778) == 1,
          "DNG required color metadata retained");
    const uint32_t exposure = u32(entries[50730] + 8);
    Check(u32(exposure) == 0 && u32(exposure + 4) > 0, "DNG baseline exposure zero");
    const uint32_t matrix = u32(entries[50721] + 8);
    const auto expected_matrix = color::Invert(tri::LegacySrgbAssumptionCalibration().native_to_xyz_d65);
    for (int i = 0; i < 9; ++i) {
        const double value = int32_t(u32(matrix + i * 8)) / double(int32_t(u32(matrix + i * 8 + 4)));
        Check(std::abs(value - expected_matrix[i]) < 1e-5, "DNG fallback metadata matrix");
    }
    const uint32_t desc = u32(entries[270] + 8);
    Check(bytes.mid(desc, u32(entries[270] + 4)) ==
              QByteArray("Trichrome Lab - Native Linear RGB\0", 34),
          "Finder description is short without provenance JSON");
    const auto xmp = bytes.mid(u32(entries[700] + 8), u32(entries[700] + 4));
    Check(xmp.contains("unmeasured fallback"), "XMP discloses metadata fallback");
    QXmlStreamReader xml(xmp);
    QString decoded;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement() && xml.name() == QStringLiteral("ProvenanceJSON"))
            decoded = xml.readElementText();
    }
    Check(!xml.hasError() && decoded.toUtf8().toStdString() == metadata.provenance_json,
          "UTF-8 provenance JSON round trips through escaped XMP");
    Check(u32(entries[330] + 4) == 2, "RAW and preview are separate SubIFDs");
    const uint32_t sub = u32(entries[330] + 8);
    const uint32_t raw_ifd = u32(sub), preview_ifd = u32(sub + 4);
    std::map<uint16_t, qsizetype> preview;
    for (unsigned i = 0; i < u16(preview_ifd); ++i) {
        const qsizetype pos = preview_ifd + 2 + i * 12;
        preview[u16(pos)] = pos;
    }
    Check(u16(preview[262] + 8) == 2 && u32(preview[50970] + 8) == 2,
          "large preview is sRGB");
    const auto preview_pixels = bytes.mid(u32(preview[273] + 8), u32(preview[279] + 8));
    Check(std::any_of(preview_pixels.begin(), preview_pixels.end(),
                     [](char v) { return uint8_t(v) > 0; }), "preview is not black");
    entries.clear();
    for (unsigned i = 0; i < u16(raw_ifd); ++i) {
        const qsizetype pos = raw_ifd + 2 + i * 12;
        entries[u16(pos)] = pos;
    }
    Check(entries.count(34675) == 0 && entries.count(50831) == 0,
          "RAW IFD has no ICC (sRGB belongs only to previews)");
    Check(entries.count(50712) == 0, "native DNG has no nonlinear storage table");
    Check(u16(entries[262] + 8) == 34892 && u32(entries[254] + 8) == 0,
          "full resolution raw is LinearRaw main image");
    const uint32_t strip = u32(entries[273] + 8);
    std::vector<uint16_t> row(size_t(ramp.width()) * 3);
    for (int y = 0; y < ramp.height(); ++y) {
        Check(TIFFReadScanline(tif, row.data(), y, 0) >= 0, "native TIFF row readable");
        for (int x = 0; x < ramp.width(); ++x)
            for (int c = 0; c < 3; ++c) {
                const auto expected = uint16_t(std::lround(std::clamp(
                    double(ramp.data.at<cv::Vec3f>(y, x)[c]), 0.0, 1.0) * 65535.0));
                Check(row[x * 3 + c] == expected, "TIFF exact linear quantization");
                Check(u16(strip + ((y * ramp.width() + x) * 3 + c) * 2) == expected,
                      "DNG samples equal TIFF: no gamma, color transform or exposure scaling");
            }
    }
    TIFFClose(tif);
    const QString invalid = QDir(root).filePath("invalid-native.tif");
    Check(!desktop::WriteNativeLinearExport(working, false, invalid, &reason),
          "working-space image cannot silently masquerade as native");
    ramp.data.at<cv::Vec3f>(0, 0)[0] = std::numeric_limits<float>::quiet_NaN();
    Check(!desktop::WriteNativeLinearExport(ramp, false, invalid, &reason) &&
          !desktop::WriteNativeLinearExport(ramp, true, invalid, &reason) &&
          !QFileInfo::exists(invalid), "non-finite samples rejected before creating output");
    Check(!desktop::WriteConfiguredExport(native, "unknown", "srgb", 16, invalid, &reason),
          "unknown export mode rejected");
}

void TestUnicodeLongPathAndOverwrite(const QString& root) {
    QString dir = root;
    for (int i = 0; i < 5; ++i)
        dir = QDir(dir).filePath(QStringLiteral("很长的导出目录 with spaces %1").arg(i));
    Check(QDir().mkpath(dir), "create Unicode nested export directory");
    const QString path = QDir(dir).filePath(QStringLiteral("成片 Ω кадр 01.tiff"));
    QString reason;
    Check(desktop::WriteExport(Pattern(31, 19), QStringLiteral("display_p3"), 16,
                               path, &reason), "Unicode long-path export");
    Check(desktop::WriteExport(Pattern(17, 11), QStringLiteral("srgb"), 8,
                               path, &reason), "overwrite existing export");
    const TiffInfo info = ReadTiff(path);
    Check(info.width == 17 && info.height == 11 && info.bits == 8,
          "overwrite truncates and replaces container");
}

void TestFailures(const QString& root) {
    QString reason;
    ImageBuf empty;
    Check(!desktop::WriteExport(empty, QStringLiteral("srgb"), 16,
                                QDir(root).filePath("empty.tiff"), &reason),
          "empty input rejected");
    Check(!desktop::WriteExport(Pattern(2, 2), QStringLiteral("not_a_space"), 16,
                                QDir(root).filePath("bad-space.tiff"), &reason),
          "unknown color space rejected");
    ImageBuf unknown_source = Pattern(2, 2);
    unknown_source.color_space = "unknown";
    Check(!desktop::WriteExport(unknown_source, QStringLiteral("srgb"), 16,
                                QDir(root).filePath("bad-source.tiff"), &reason),
          "unknown source color space rejected");
    const QString missing = QDir(root).filePath("missing/parent/frame.tiff");
    Check(!desktop::WriteExport(Pattern(2, 2), QStringLiteral("srgb"), 16,
                                missing, &reason), "missing parent rejected");
    Check(!QFileInfo::exists(missing), "failed export leaves no output");
}

void TestConcurrentBatch(const QString& root) {
    const QString dir = QDir(root).filePath(QStringLiteral("批量 batch"));
    QDir().mkpath(dir);
    const ImageBuf image = Pattern(1024, 768);
    std::atomic<int> successes{0};
    std::vector<std::thread> workers;
    for (int i = 0; i < 8; ++i) {
        workers.emplace_back([&, i] {
            QString reason;
            const QString path = QDir(dir).filePath(QString("frame_%1.tiff").arg(i));
            if (desktop::WriteExport(image, i % 2 ? QStringLiteral("acescg_linear")
                                                  : QStringLiteral("srgb"),
                                     i % 2 ? 16 : 8, path, &reason))
                ++successes;
        });
    }
    for (auto& worker : workers) worker.join();
    Check(successes == 8, "eight concurrent exports complete");
    for (int i = 0; i < 8; ++i) {
        const TiffInfo info = ReadTiff(QDir(dir).filePath(QString("frame_%1.tiff").arg(i)));
        Check(info.width == 1024 && info.height == 768, "concurrent output readable");
    }
}

void TestRealisticFullResolution(const QString& root) {
    const ImageBuf image = Pattern(4096, 3072);
    const QString path = QDir(root).filePath(QStringLiteral("12MP_16bit_AP0.tiff"));
    QString reason;
    Check(desktop::WriteExport(image, QStringLiteral("aces_ap0_linear"), 16,
                               path, &reason), "12MP 16-bit export");
    const TiffInfo info = ReadTiff(path);
    Check(info.width == 4096 && info.height == 3072 && info.bits == 16,
          "12MP output structure");
    Check(QFileInfo(path).size() > 4096LL * 3072LL * 6LL,
          "12MP output has expected payload");
}

void TestDngPreviews(const QString& root) {
    namespace tri = softloaf::trichrome;
    ImageBuf image = Pattern(2001, 1001);
    const cv::Mat before = image.data.clone();
    for (bool native : {false, true}) {
        image.state = native ? tri::ColorState::kTrichromeNativeLinear : tri::ColorState::kWorkingLinear;
        image.color_space = native ? tri::kTrichromeNativeSpace : tri::kTrichromeWorkingSpace;
        const QString name = native ? "synthetic-native.dng" : "synthetic-rendered.dng";
        const QString path = QDir(root).filePath(name);
        QString error;
        Check(desktop::WriteConfiguredExport(image, native ? "dng_native_linear" : "dng",
                                             "srgb", 16, path, &error),
              "large DNG preview export: " + error.toStdString());
        const auto thumbnail = ReadTiff(path);
        Check(thumbnail.width == 256 && thumbnail.height == 128 &&
              thumbnail.bits == 8 && thumbnail.icc_size > 128,
              "independent libtiff reads bounded sRGB thumbnail");
        if (thumbnail.first_pixel.size() == 3)
            Check(thumbnail.first_pixel[2] > 100, "thumbnail contains rendered pixels");
        QFile file(path);
        Check(file.open(QIODevice::ReadOnly), "open preview test file");
        const auto bytes = file.readAll();
        const auto u16 = [&](int p) -> uint16_t {
            if (p < 0 || p + 2 > bytes.size()) { Check(false,"preview TIFF bounds"); return 0; }
            return uint8_t(bytes[p]) | (uint16_t(uint8_t(bytes[p+1])) << 8);
        };
        const auto u32 = [&](int p) -> uint32_t { return u16(p) | (uint32_t(u16(p+2)) << 16); };
        const auto tags = [&](uint32_t offset) {
            std::map<uint16_t,int> out;
            for (int i=0; i<u16(int(offset)); ++i) {
                const int p = int(offset) + 2 + i*12;
                out[u16(p)] = p;
            }
            return out;
        };
        auto top = tags(u32(4));
        auto raw = tags(u32(u32(top[330]+8)));
        auto preview = tags(u32(u32(top[330]+8)+4));
        Check(u32(raw[256]+8)==2001 && u32(raw[257]+8)==1001 &&
              u16(raw[262]+8)==34892, "RAW stays full resolution");
        Check(u32(preview[256]+8)==1600 && u32(preview[257]+8)==800,
              "larger preview preserves aspect ratio and caps long edge");
        Check(raw.count(50712) == (native ? 0u : 1u),
              "storage linearization unchanged by display preview");
        Check(cv::norm(image.data,before,cv::NORM_INF)==0, "preview never mutates input buffer");
        const QString keep = qEnvironmentVariable("SOFTLOAF_DNG_TEST_ARTIFACT_DIR");
        if (!keep.isEmpty()) {
            Check(QDir().mkpath(keep), "create synthetic diagnostic output directory");
            Check(QFile::copy(path,QDir(keep).filePath(name)), "retain synthetic DNG (no overwrite)");
        }
    }
    tri::dng::DngWriteOptions invalid;
    invalid.thumbnail_rgb8 = cv::Mat(257,1,CV_8UC3);
    std::string err;
    const auto invalid_path = QDir(root).filePath("invalid-preview.dng");
    Check(!tri::dng::WriteLinearDng(image.data, fs::path(invalid_path.toStdU16String()), invalid, &err) &&
          !QFileInfo::exists(invalid_path), "incomplete/oversized preview rejected before output");
}

void TestDcpDngRoundTrip(const QString& root) {
    namespace tri = softloaf::trichrome;
    // The default Studio calibration DNG uses Adobe's SDK, a separate writer
    // from the rendered and native LinearRaw exports tested above.
    ImageBuf image = Pattern(385, 257);
    image.state = tri::ColorState::kTrichromeNativeLinear;
    image.color_space = tri::kTrichromeNativeSpace;
    // Fit the synthetic ramp inside the SDK path's strict [0, 1] bounds.
    image.data.convertTo(image.data, -1, 0.75, 0.1);
    const cv::Mat original = image.data.clone();
    tri::CompositeMetadata metadata;
    metadata.representative.available = true;
    metadata.representative.make = "Trichrome";
    metadata.representative.model = "Synthetic RGB";
    metadata.representative.date_time_original = "2026:01:12 03:04:05";
    metadata.system_identity = "test-three-captures";
    metadata.provenance_json = R"({"sources":[
        {"available":true,"role":"red","model":"Synthetic RGB"},
        {"available":true,"role":"green","model":"Synthetic RGB"},
        {"available":true,"role":"blue","model":"Synthetic RGB"}]})";

    QImage reference;
    for (const bool uncompressed : {true, false}) {
        desktop::DcpSettings settings;
        settings.uncompressed = uncompressed;
        const QString path = QDir(root).filePath(uncompressed
            ? QStringLiteral("三拍 DCP 原始.dng") : QStringLiteral("三拍 DCP 无损.dng"));
        QImage preview;
        QString error;
        const bool written = desktop::WriteConfiguredExport(image, "dng_dcp", "srgb", 16,
            path, &error, metadata, settings, &preview);
        Check(written, "Adobe DNG export: " + error.toStdString());
        if (!written) continue;
        Check(preview.size() == QSize(image.width(), image.height()), "SDK preview dimensions");
        const QImage reopened = desktop::RenderExistingDcpDng(path, settings, &error);
        Check(!reopened.isNull() && reopened.size() == preview.size(),
              "SDK reopens exported DNG: " + error.toStdString());
        if (reopened.isNull()) continue;
        Check(reopened.pixel(0, 0) != reopened.pixel(reopened.width()-1, 0),
              "SDK renders the gradient after reopening");
        if (uncompressed) reference = reopened;
        else Check(reopened == reference, "lossless storage preserves SDK rendering");
        Check(cv::norm(image.data, original, cv::NORM_INF) == 0, "SDK preserves source pixels");
    }
}

void TestFilesystemOperations(const QString& root, const std::string& label) {
    const QString original = QDir(root).filePath(QStringLiteral("写入后重命名.tiff"));
    const QString renamed = QDir(root).filePath(QStringLiteral("重命名后的成片.tiff"));
    QString reason;
    Check(desktop::WriteExport(Pattern(257, 193), QStringLiteral("rec_2020_linear"),
                               16, original, &reason), label + ": initial write");
    Check(QFile::rename(original, renamed), label + ": rename on target filesystem");
    const TiffInfo info = ReadTiff(renamed);
    Check(info.width == 257 && info.height == 193, label + ": renamed file readable");
    Check(QFile::remove(renamed), label + ": delete on target filesystem");
    Check(!QFileInfo::exists(renamed), label + ": deletion visible immediately");
}

void TestRealTarget(const char* environment_name, const std::string& label) {
    const QString configured = qEnvironmentVariable(environment_name).trimmed();
    if (configured.isEmpty()) {
        std::cout << "SKIP: " << label << " target (set " << environment_name << ")\n";
        return;
    }
    const QDir target(configured);
    Check(target.exists(), label + ": configured root exists");
    if (!target.exists()) return;

    const QString leaf = QStringLiteral("SoftLoaf导出测试-%1")
        .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    const QString isolated = target.filePath(leaf);
    Check(QDir().mkpath(isolated), label + ": create isolated Chinese test directory");
    if (!QDir(isolated).exists()) return;

    TestUnicodeLongPathAndOverwrite(isolated);
    TestConcurrentBatch(isolated);
    TestFilesystemOperations(isolated, label);

    const ImageBuf image = Pattern(2048, 1536);
    const QString large = QDir(isolated).filePath(QStringLiteral("外部介质_3MP_16bit.tiff"));
    QString reason;
    Check(desktop::WriteExport(image, QStringLiteral("aces_ap0_linear"), 16,
                               large, &reason), label + ": multi-megabyte 16-bit write");
    Check(ReadTiff(large).width == 2048, label + ": large file read-after-write");

    Check(QDir(isolated).removeRecursively(), label + ": recursive cleanup");
    Check(!QFileInfo::exists(isolated), label + ": cleanup visible immediately");
}

}  // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QStandardPaths::setTestModeEnabled(true);
    QTemporaryDir temp(QDir::tempPath() + QStringLiteral("/SoftLoaf 导出集成-XXXXXX"));
    Check(temp.isValid(), "temporary export root");
    if (!temp.isValid()) return 1;
    TestColorSpacesAndDepths(temp.path());
    TestStudioTiffMetadata(temp.path());
    TestNativeLinearExports(temp.path());
    TestUnicodeLongPathAndOverwrite(temp.path());
    TestFailures(temp.path());
    TestConcurrentBatch(temp.path());
    TestRealisticFullResolution(temp.path());
    TestDngPreviews(temp.path());
    CheckDcpProfiles(Check);
    TestDcpDngRoundTrip(temp.path());
    TestFilesystemOperations(temp.path(), "local");
    TestRealTarget("SOFTLOAF_EXPORT_EXTERNAL_TARGET", "external-volume");
    TestRealTarget("SOFTLOAF_EXPORT_NAS_TARGET", "NAS/SMB");
    if (failures) std::cerr << failures << " export integration assertion(s) failed\n";
    else std::cout << "export integration tests passed\n";
    return failures ? 1 : 0;
}
