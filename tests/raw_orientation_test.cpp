#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <vector>

#include <QCoreApplication>
#include <QTemporaryDir>
#include <libraw/libraw.h>
#include <tiffio.h>

#include "desktop_decoder.hpp"
#include "export_writer.hpp"
#include "light_fixture.hpp"
#include "qt_path_utils.hpp"
#include "softloaf_trichrome/composer.hpp"
#include "softloaf_trichrome/dng_writer.hpp"

namespace fs = std::filesystem;
namespace tri = softloaf::trichrome;
namespace desktop = tri::desktop;

namespace {
void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

// Only edit the generated fixture's orientation SHORT; pixel data stays exact.
void SetFixtureOrientation(const fs::path& path, unsigned orientation) {
    std::fstream stream(path, std::ios::in | std::ios::out | std::ios::binary);
    auto read16 = [&]() {
        unsigned char b[2]{};
        stream.read(reinterpret_cast<char*>(b), 2);
        return unsigned(b[0]) | (unsigned(b[1]) << 8);
    };
    auto read32 = [&]() {
        const unsigned lo = read16();
        return lo | (read16() << 16);
    };
    Require(read16() == 0x4949 && read16() == 42, "expected little-endian TIFF");
    const unsigned offset = read32();
    stream.seekg(offset);
    const unsigned count = read16();
    for (unsigned i = 0; i < count; ++i) {
        stream.seekg(offset + 2 + 12 * i);
        if (read16() != TIFFTAG_ORIENTATION) continue;
        Require(read16() == 3 && read32() == 1, "invalid orientation tag");
        stream.seekp(offset + 2 + 12 * i + 8);
        const char bytes[2] = {static_cast<char>(orientation), 0};
        stream.write(bytes, 2);
        Require(stream.good(), "cannot write fixture orientation");
        return;
    }
    throw std::runtime_error("fixture has no orientation tag");
}

void TestAllOrientations(const fs::path& root) {
    cv::Mat pattern(64, 96, CV_32FC3);
    for (int y = 0; y < pattern.rows; ++y)
        for (int x = 0; x < pattern.cols; ++x)
            pattern.at<cv::Vec3f>(y, x) = {
                0.1f + x / 200.f, 0.1f + y / 200.f,
                0.1f + (x + y * 2) / 500.f};
    tri::dng::DngWriteOptions options;
    options.scale = 1.0;
    options.baseline_exposure = 0.0;
    options.storage_gamma = 1.0;
    options.primaries = tri::dng::DngPrimaries::kSrgbD65;
    const fs::path reference_path = root / "orientation-1.dng";
    std::string error;
    Require(tri::dng::WriteLinearDng(pattern, reference_path, options, &error), error);
    std::vector<fs::path> paths{reference_path};
    for (unsigned orientation = 2; orientation <= 8; ++orientation) {
        const fs::path path = root / ("orientation-" + std::to_string(orientation) + ".dng");
        fs::copy_file(reference_path, path);
        SetFixtureOrientation(path, orientation);
        paths.push_back(path);
    }
    // Ensure these fixtures really contain distinct metadata seen by LibRaw.
    auto raw = std::make_unique<LibRaw>();
#if defined(_WIN32)
    Require(raw->open_file(paths.back().wstring().c_str()) == LIBRAW_SUCCESS,
#else
    Require(raw->open_file(paths.back().string().c_str()) == LIBRAW_SUCCESS,
#endif
            "cannot read generated DNG");
    Require(raw->imgdata.sizes.flip != 0, "test fixture lost its orientation");
    for (auto mode : {desktop::DecodeMode::kPreview, desktop::DecodeMode::kExport}) {
        for (bool mono : {false, true}) {
            const auto reference = desktop::DecodeLinear(reference_path, mono, mode);
            Require(!reference.empty(), "reference decode failed");
            for (const auto& path : paths) {
                const auto decoded = desktop::DecodeLinear(path, mono, mode);
                Require(decoded.data.size() == reference.data.size(), "orientation changed dimensions");
                Require(decoded.data.type() == reference.data.type(), "orientation changed pixel type");
                Require(cv::norm(decoded.data, reference.data, cv::NORM_INF) == 0,
                        "orientation rotated/mirrored pixel positions");
            }
        }
        const auto r = desktop::DecodeLinear(paths[0], true, mode);
        const auto g = desktop::DecodeLinear(paths[5], true, mode);
        const auto b = desktop::DecodeLinear(paths[7], true, mode);
        auto result = tri::ComposeMonoRgb(r, g, b);
        Require(result.ok, result.reason);
        // A real resolution mismatch must still fail instead of being stretched.
        auto shorter = b;
        shorter.data = b.data.rowRange(0, b.height() - 1);
        result = tri::ComposeMonoRgb(r, g, shorter);
        Require(!result.ok && result.reason == "compose_dimension_mismatch",
                "real size mismatch must remain an error");
    }
    std::cout << "PASS all 8 EXIF orientations: identical pixels in preview/export, RGB/mono\n";
}

// Optional local customer regression; the original RAWs are read-only and are
// never bundled with the application/source archive. Usage: test R.CR2 G.CR2 B.CR2 out.tif
void TestCustomerGroup(const std::array<fs::path, 3>& paths, const fs::path& output) {
    for (auto mode : {desktop::DecodeMode::kPreview, desktop::DecodeMode::kExport}) {
        std::array<tri::ImageBuf, 3> planes;
        for (int c = 0; c < 3; ++c) {
            auto frame = desktop::DecodeLinear(paths[c], false, mode);
            Require(!frame.empty(), "customer RAW decode failed");
            std::cout << paths[c].filename().string() << ' '
                      << (mode == desktop::DecodeMode::kPreview ? "preview=" : "export=")
                      << frame.width() << 'x' << frame.height() << std::endl;
            planes[c] = tri::ExtractRgbChannel(frame, c);
        }
        auto result = tri::ComposeMonoRgb(planes[0], planes[1], planes[2]);
        Require(result.ok, result.reason);
        planes = {};
        if (mode == desktop::DecodeMode::kExport) {
            const int width = result.rgb.width(), height = result.rgb.height();
            result.rgb = tri::ConvertTrichromeNativeToLinearRec2020(result.rgb,
                tri::LegacySrgbAssumptionCalibration());
            Require(!result.rgb.empty(), "working-space conversion failed");
            QString reason;
            Require(desktop::WriteExport(result.rgb, QStringLiteral("acescg_linear"), 16,
                desktop::QStringFromPath(output), &reason), reason.toStdString());
#if defined(_WIN32)
            TIFF* tif = TIFFOpenW(output.wstring().c_str(), "r");
#else
            TIFF* tif = TIFFOpen(output.string().c_str(), "r");
#endif
            Require(tif != nullptr, "exported TIFF unreadable");
            uint32_t w = 0, h = 0;
            TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &w);
            TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &h);
            TIFFClose(tif);
            Require(w == unsigned(width) && h == unsigned(height), "export dimensions changed");
            std::cout << "PASS customer full-resolution TIFF export " << w << 'x' << h << std::endl;
        }
    }
}

// The second fixture also has a different EXIF orientation. The linear
// decoder must keep both images in the same sensor coordinates.
void TestCameraWhiteBalance(const QTemporaryDir& dir) {
    const std::array<uint16_t, 4> levels{3600, 4000, 4000, 4400};
    const auto neutral = light_fixture::fixture(dir, "neutral", levels);
    const auto tinted = light_fixture::fixture(dir, "tinted", levels, false, false, true);
    for (auto mode : {desktop::DecodeMode::kPreview, desktop::DecodeMode::kExport}) {
        std::array<double, 9> matrix{};
        double viewScale = 0;
        desktop::DecodeOptions options;
        options.cameraToSrgb = &matrix;
        options.cameraViewScale = &viewScale;
        const auto a = desktop::DecodeLinear(desktop::PathFromQString(neutral), false, mode, options);
        Require(!a.empty() && std::abs(viewScale - 1.) < 1e-5, "unity white balance");
        const auto neutralMatrix = matrix;
        const auto b = desktop::DecodeLinear(desktop::PathFromQString(tinted), false, mode, options);
        // AsShotNeutral = (1/4, 1, 3/4). Green is the preview exposure reference.
        Require(!b.empty() && std::abs(viewScale - 4.) < 1e-5, "camera preview green reference");
        Require(matrix != neutralMatrix, "white balance missing from camera transform");
        Require(a.data.size() == b.data.size() && cv::norm(a.data, b.data, cv::NORM_INF) == 0,
                "camera white balance changed linear samples");
    }
    std::cout << "PASS camera white balance: display transform and linear sample isolation\n";
}

void TestNativeDngDecode(const fs::path& root) {
    tri::ImageBuf native;
    native.state = tri::ColorState::kTrichromeNativeLinear;
    native.color_space = tri::kTrichromeNativeSpace;
    native.data = cv::Mat(64, 96, CV_32FC3);
    for (int y = 0; y < native.height(); ++y)
        for (int x = 0; x < native.width(); ++x)
            native.data.at<cv::Vec3f>(y, x) = {0.125f + x / 200.f,
                0.25f + y / 200.f, 0.375f};
    const auto path = root / "native-linear.dng";
    QString reason;
    Require(desktop::WriteNativeLinearExport(native, true, desktop::QStringFromPath(path), &reason),
            "native DNG export: " + reason.toStdString());
    const auto decoded = desktop::DecodeLinear(path, false, desktop::DecodeMode::kExport);
    Require(!decoded.empty() && decoded.data.size() == native.data.size(),
            "LibRaw must recognize and decode native LinearRaw DNG");
    Require(cv::norm(decoded.data, native.data, cv::NORM_INF) <= 1.1 / 65535.0,
            "native DNG must decode to original channel samples within 16-bit rounding");
    std::cout << "PASS native Linear DNG: LibRaw decode and original sample round-trip\n";
}
} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    try {
        if (argc == 5) {
            const auto args = app.arguments();
            TestCustomerGroup({desktop::PathFromQString(args[1]), desktop::PathFromQString(args[2]),
                desktop::PathFromQString(args[3])}, desktop::PathFromQString(args[4]));
        } else {
            Require(argc == 1, "usage: raw_orientation_test [R.CR2 G.CR2 B.CR2 out.tif]");
            QTemporaryDir temp;
            Require(temp.isValid(), "cannot create temporary fixture directory");
            TestAllOrientations(desktop::PathFromQString(temp.path()));
            TestCameraWhiteBalance(temp);
            TestNativeDngDecode(desktop::PathFromQString(temp.path()));
        }
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
