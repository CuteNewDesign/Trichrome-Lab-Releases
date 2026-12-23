#include "trichrome_controller.hpp"
#include <QFileDialog>
#include <QDialog>
#include <QLabel>
#include <QVBoxLayout>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>
#if defined(__APPLE__)
#include <sys/sysctl.h>
#include <sys/types.h>
#elif defined(__linux__)
#include <sys/sysinfo.h>
#elif defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <windows.h>
#endif

#include <QDir>
#include <QDesktopServices>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QColorSpace>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QImage>
#include <QImageWriter>
#include <QMetaObject>
#include <QPointer>
#include <QSet>
#include <QSettings>
#include <QScopedValueRollback>
#include <QThread>

#include <opencv2/imgproc.hpp>

#include "desktop_decoder.hpp"
#include "export_naming.hpp"
#include "export_writer.hpp"
#include "hot_folder.hpp"
#include "native_open_panel.hpp"
#include "obs_log.hpp"
#include "qt_path_utils.hpp"
#include "softloaf_trichrome/composer.hpp"
#include "softloaf_trichrome/ccm_calibration.hpp"
#include "source_metadata.hpp"
#include "raw_quality_report.hpp"
#include "softloaf_trichrome/color_management.hpp"
#include "softloaf_trichrome/raw_metadata.hpp"
#include "trichrome_cache.hpp"
#include "trichrome_image_provider.hpp"

namespace softloaf::trichrome::desktop {
namespace {

constexpr int kPreviewCacheMaxEdge = 2048;
constexpr int kBackgroundFrameConcurrencyCap = 4;
constexpr const char* kDisplayColorSpace = "srgb";
constexpr uint64_t kGiB = 1024ull * 1024ull * 1024ull;
using SteadyClock = std::chrono::steady_clock;

int64_t DurationMs(SteadyClock::time_point begin, SteadyClock::time_point end) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(end - begin).count();
}

int64_t ElapsedMs(SteadyClock::time_point begin) {
    return DurationMs(begin, SteadyClock::now());
}

QString BaseName(const std::filesystem::path& path) {
    return QStringFromPath(path.filename());
}

QString PathString(const std::filesystem::path& path) {
    return QStringFromPath(path);
}

std::string LowerPathKey(const std::filesystem::path& path) {
    std::string key = PathGenericUtf8String(path.lexically_normal());
    std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return key;
}

QString RoleName(QChar c) {
    if (c == u'R') return "red";
    if (c == u'G') return "green";
    return "blue";
}

bool PathExists(const std::filesystem::path& path) {
    std::error_code ec;
    return std::filesystem::is_regular_file(path, ec);
}

int LogicalCpuCount() {
    return std::max(1, QThread::idealThreadCount());
}

uint64_t PhysicalMemoryBytes() {
#if defined(__APPLE__)
    uint64_t mem = 0;
    size_t len = sizeof(mem);
    if (sysctlbyname("hw.memsize", &mem, &len, nullptr, 0) == 0) return mem;
#elif defined(__linux__)
    struct sysinfo info {};
    if (sysinfo(&info) == 0)
        return static_cast<uint64_t>(info.totalram) * static_cast<uint64_t>(info.mem_unit);
#endif
    return 0;
}

int CpuBoundFrameConcurrency(int logical_cpus) {
    if (logical_cpus < 6) return 1;
    if (logical_cpus < 12) return 2;
    if (logical_cpus < 16) return 3;
    return kBackgroundFrameConcurrencyCap;
}

int MemoryBoundFrameConcurrency(uint64_t physical_memory) {
    if (physical_memory == 0) return 2;
    if (physical_memory < 12ull * kGiB) return 1;
    if (physical_memory < 24ull * kGiB) return 2;
    if (physical_memory < 48ull * kGiB) return 3;
    return kBackgroundFrameConcurrencyCap;
}

int BackgroundFrameConcurrency(int frame_count) {
    const int logical_cpus = LogicalCpuCount();
    const uint64_t physical_memory = PhysicalMemoryBytes();
    const int cpu_bound = CpuBoundFrameConcurrency(logical_cpus);
    const int memory_bound = MemoryBoundFrameConcurrency(physical_memory);
    return std::clamp(std::min({cpu_bound, memory_bound, frame_count}),
                      1, kBackgroundFrameConcurrencyCap);
}

struct ComposeTaskResult {
    int generation = 0;
    int group_index = -1;
    bool ok = false;
    bool cache_hit = false;
    QString status;
    QImage before_ccm;
    QImage image;
};

struct ExportTaskResult {
    int generation = 0;
    bool ok = false;
    int exported = 0;
    int total = 0;
    QString status;
    QStringList raw_warnings;
};

struct HotFolderTaskResult {
    int generation = 0;
    bool ok = false;
    QString status;
    QString raw_warning;
    QString output;
    QImage preview, before_ccm;
    std::vector<std::string> identities;
};

ProjectTrichromeGroup HotFolderGroupFor(
    const std::vector<std::filesystem::path>& paths,
    const QString& sensor_mode,
    const QString& role_order,
    int group_index) {
    ProjectTrichromeGroup group;
    group.mode = "trichrome_rgb";
    group.sensor_type = sensor_mode.toStdString();
    group.strict_order = "RGB";
    group.validation_status = "valid";
    group.group_index = group_index;
    group.group_size = 3;
    group.logical_frame_index = group_index;
    group.artifact_format = "rgb16_npy";
    group.alignment_policy = "identity";
    group.alignment_applied = false;
    for (int offset = 0; offset < 3; ++offset) {
        ProjectTrichromeSource source;
        source.role = RoleName(role_order[offset]).toStdString();
        source.path = PathUtf8String(paths[offset]);
        group.sources.push_back(std::move(source));
    }
    return group;
}

QString NormalizeExportFormat(QString format) {
    format = format.trimmed().toLower();
    if (format == "tiff_native_linear" || format == "dng_dcp") return format;
    if (format == "dng_native_linear") return "dng_dcp";
    return "dng";
}

QString NormalizeExportColorSpace(QString color_space) {
    color_space = color_space.trimmed().toLower();
    color_space.replace("-", "_");
    color_space.replace(" ", "_");
    if (color_space == "aces_ap0" || color_space == "ap0" ||
        color_space == "aces2065_1" || color_space == "aces_2065_1") {
        return "aces_ap0_linear";
    }
    if (color_space == "acescg" || color_space == "ap1" ||
        color_space == "aces_ap1") {
        return "acescg_linear";
    }
    if (color_space == "prophoto" || color_space == "prophoto_rgb" ||
        color_space == "romm_rgb") {
        return "prophoto_linear";
    }
    if (color_space == "rec2020" || color_space == "bt2020" ||
        color_space == "bt_2020") {
        return "rec_2020_linear";
    }
    if (color_space == "displayp3") return "display_p3";
    if (color_space == "p3") return "display_p3";
    if (color_space == "p3_d65_gamma_26") return "p3_d65_gamma_2_6";
    if (color_space == "rec709") return "rec_709";
    if (color_space == "adobergb") return "adobe_rgb";
    if (color_space == "srgb" || color_space == "aces_ap0_linear" ||
        color_space == "acescg_linear" || color_space == "prophoto_linear" ||
        color_space == "rec_2020_linear" || color_space == "display_p3" ||
        color_space == "p3_d65_gamma_2_6" || color_space == "rec_709" ||
        color_space == "adobe_rgb") {
        return color_space;
    }
    return "aces_ap0_linear";
}

int NormalizeExportBitDepth(int bit_depth) {
    return bit_depth >= 16 ? 16 : 8;
}

QByteArray ExportFormatName() {
    return QByteArrayLiteral("tiff");
}

QString ExportExtension(const QString& format) {
    if (IsDngExportFormat(format)) return "dng";
    return "tiff";
}

QString ExportColorSpaceLabel(const QString& color_space) {
    const auto* space = color::LookupColorSpace(color_space.toStdString());
    if (space) return QString::fromUtf8(space->label.data(), static_cast<int>(space->label.size()));
    return "sRGB";
}

QImage::Format ExportImageFormat(int bit_depth) {
    return bit_depth >= 16 ? QImage::Format_RGBX64 : QImage::Format_RGB888;
}

bool ExportCanEmbedIcc(const QString& color_space) {
    const auto* space = color::LookupColorSpace(color_space.toStdString());
    return space && !color::CreateIccProfile(*space).empty();
}

QString ExportEncodingLabel(const TrichromeController::ExportSettings& settings) {
    if (settings.format == "dng_dcp")
        return settings.dcp.uncompressed
            ? QStringLiteral("DCP DNG, native RGB, 16-bit, uncompressed")
            : QStringLiteral("DCP DNG, native RGB, 16-bit, lossless compressed");
    if (IsNativeLinearExportFormat(settings.format))
        return QStringLiteral("Native Linear, gamma 1, 16-bit, no ICC, CCM bypassed");
    if (settings.format == "dng")
        return QStringLiteral("Linear DNG, 16-bit, scene-referred");
    return QString("%1, %2-bit, %3")
        .arg(ExportColorSpaceLabel(settings.color_space))
        .arg(settings.bit_depth)
        .arg(ExportCanEmbedIcc(settings.color_space)
                 ? QStringLiteral("ICC embedded")
                 : QStringLiteral("no ICC profile"));
}

quint16 Quantize16(double value) {
    return static_cast<quint16>(
        std::lround(std::clamp(value, 0.0, 1.0) * 65535.0));
}

uchar Quantize8(double value) {
    return static_cast<uchar>(
        std::lround(std::clamp(value, 0.0, 1.0) * 255.0));
}

QImage LinearRgbToQImage(const ImageBuf& image,
                         const QString& color_space,
                         int bit_depth) {
    if (image.empty() || image.data.depth() != CV_32F || image.data.channels() != 3)
        return {};

    const auto* src_space = color::LookupColorSpace(image.color_space);
    const auto* dst_space = color::LookupColorSpace(color_space.toStdString());
    if (!src_space || !dst_space) return {};
    const QImage::Format format = ExportImageFormat(bit_depth);
    QImage out(image.width(), image.height(), format);
    const color::Mat3 src_to_dst =
        color::ColorSpaceToColorSpaceMatrix(*src_space, *dst_space);
    const auto cpu_start = SteadyClock::now();
    if (format == QImage::Format_RGBX64) {
        for (int y = 0; y < image.height(); ++y) {
            const auto* src = image.data.ptr<cv::Vec3f>(y);
            auto* dst = reinterpret_cast<quint16*>(out.scanLine(y));
            for (int x = 0; x < image.width(); ++x) {
                const color::Vec3 encoded = color::ConvertLinearRgbToEncoded(
                    *dst_space, src_to_dst, {src[x][0], src[x][1], src[x][2]});
                dst[4 * x + 0] = Quantize16(encoded[0]);
                dst[4 * x + 1] = Quantize16(encoded[1]);
                dst[4 * x + 2] = Quantize16(encoded[2]);
                dst[4 * x + 3] = 0xffff;
            }
        }
    } else {
        for (int y = 0; y < image.height(); ++y) {
            const auto* src = image.data.ptr<cv::Vec3f>(y);
            auto* dst = out.scanLine(y);
            for (int x = 0; x < image.width(); ++x) {
                const color::Vec3 encoded = color::ConvertLinearRgbToEncoded(
                    *dst_space, src_to_dst, {src[x][0], src[x][1], src[x][2]});
                dst[3 * x + 0] = Quantize8(encoded[0]);
                dst[3 * x + 1] = Quantize8(encoded[1]);
                dst[3 * x + 2] = Quantize8(encoded[2]);
            }
        }
    }
    (void)cpu_start;

    const std::vector<unsigned char> icc = color::CreateIccProfile(*dst_space);
    if (!icc.empty()) {
        const QByteArray bytes(reinterpret_cast<const char*>(icc.data()),
                               static_cast<int>(icc.size()));
        const QColorSpace qt_space = QColorSpace::fromIccProfile(bytes);
        if (qt_space.isValid()) out.setColorSpace(qt_space);
    }
    return out;
}

ComposeResult ComposeGroupDecoded(const ProjectTrichromeGroup& group,
                                     bool force_mono,
                                     DecodeMode decode_mode) {
    ComposeResult result;
    // Only one full-resolution group at a time, including manual/hot-folder
    // requests. Parallelism is inside the group, with a shared CPU/RAM budget.
    static std::mutex export_decode_mutex;
    std::unique_lock<std::mutex> export_lock(export_decode_mutex, std::defer_lock);
    if (decode_mode == DecodeMode::kExport) export_lock.lock();
    QThread* owner = QThread::currentThread();
    if (owner->isInterruptionRequested()) { result.reason = "export_canceled"; return result; }
    const bool bayer = group.sensor_type == "bayer";
    struct DecodedSource {
        std::string role;
        ImageBuf image;
    };
    std::vector<DecodedSource> decoded_sources(group.sources.size());
    std::vector<DecodedSource> bayer_cross_check_sources(group.sources.size());
    try {
        int lanes = 1;
        const int cpu_budget = std::clamp(LogicalCpuCount() - 1, 1, 32);
        if (decode_mode == DecodeMode::kExport && group.sources.size() > 1) {
            uint64_t available = 0;
#if defined(_WIN32)
            MEMORYSTATUSEX memory{};
            memory.dwLength = sizeof(memory);
            if (GlobalMemoryStatusEx(&memory)) available = std::min(memory.ullAvailPhys, memory.ullAvailPageFile);
#elif defined(__linux__)
            struct sysinfo memory{};
            if (sysinfo(&memory) == 0) available = uint64_t(memory.freeram) * memory.mem_unit;
#endif
            uint64_t per_lane = 0;
            for (const auto& source : group.sources)
                per_lane = std::max(per_lane, EstimateRawDecodeMemory(PathFromQString(QString::fromUtf8(source.path))));
            const uint64_t budget = available > 2 * kGiB ? available - 2 * kGiB : 0;
            lanes = std::clamp(int(std::min<uint64_t>({uint64_t(group.sources.size()),
                3, uint64_t(std::max(1, cpu_budget / 4)), per_lane ? budget / per_lane : 1})), 1, 3);
        }
        const int threads_per_lane = decode_mode == DecodeMode::kExport
            ? std::max(1, cpu_budget / lanes) : 1;
        if (decode_mode == DecodeMode::kExport) {
            RecordDcpTiming("decode_lanes_count", lanes);
            RecordDcpTiming("decode_threads_per_lane_count", threads_per_lane);
        }
        auto decode_one = [&](size_t index) {
            if (owner->isInterruptionRequested()) return;
            const ProjectTrichromeSource& source = group.sources[index];
            const auto decode_start = SteadyClock::now();
            DecodeOptions options;
            options.threads = threads_per_lane;
            options.cancel_owner = owner;
            if (decode_mode == DecodeMode::kExport) options.timing = [role = source.role](const char* stage, int64_t ms) {
                const std::string phase = "raw_" + role + "_" + stage;
                RecordDcpTiming(phase.c_str(), ms);
            };
            ImageBuf image = DecodeLinear(
                PathFromQString(QString::fromUtf8(source.path)), force_mono,
                decode_mode, options);
            for (auto& quality : image.raw_quality) quality.role = source.role;
            const int64_t decode_ms = ElapsedMs(decode_start);
            ObsLog("trichrome.decode", {{"role", source.role},
                                         {"path", source.path},
                                         {"decode_mode", decode_mode == DecodeMode::kPreview
                                             ? "preview" : "export"},
                                         {"force_mono", force_mono ? "true" : "false"},
                                         {"duration_ms", std::to_string(decode_ms)},
                                         {"width", std::to_string(image.width())},
                                         {"height", std::to_string(image.height())},
                                         {"channels", std::to_string(image.data.channels())},
                                         {"empty", image.data.empty() ? "true" : "false"},
                                         {"color_space", image.color_space}});
            if (bayer) {
                const int channel = ExpectedChannelForRole(source.role);
                if (channel >= 0) {
                    bayer_cross_check_sources[index] = {source.role, ResizeLongEdge(image, 1024)};
                    image = ExtractRgbChannel(image, channel);
                }
            }
            decoded_sources[index] = {source.role, std::move(image)};
        };
        std::vector<std::exception_ptr> errors(lanes);
        auto run_lane = [&](int lane) noexcept {
            try {
                for (size_t index = lane; index < group.sources.size(); index += lanes) decode_one(index);
            } catch (...) { errors[lane] = std::current_exception(); }
        };
        // Explicit Qt stack size also applies to the new channel worker lanes.
        struct JoinedWorkers {
            std::vector<std::unique_ptr<QThread>> threads;
            void join() { for (auto& thread : threads) thread->wait(); }
            ~JoinedWorkers() { join(); }
        } workers;
        for (int lane = 1; lane < lanes; ++lane) {
            auto child = std::unique_ptr<QThread>(QThread::create([&, lane] { run_lane(lane); }));
            child->setStackSize(8 * 1024 * 1024);
            workers.threads.push_back(std::move(child));
            workers.threads.back()->start();
        }
        run_lane(0);
        workers.join();
        for (const auto& error : errors) if (error) std::rethrow_exception(error);
        if (owner->isInterruptionRequested()) { result.reason = "export_canceled"; return result; }
    } catch (...) {
        result.reason = "compose_decode_exception";
        return result;
    }

    if (bayer) {
        const ImageBuf* role_imgs[3] = {nullptr, nullptr, nullptr};
        for (const DecodedSource& ds : bayer_cross_check_sources) {
            const int ch = ExpectedChannelForRole(ds.role);
            if (ch >= 0 && ch < 3) role_imgs[ch] = &ds.image;
        }
        if (role_imgs[0] && role_imgs[1] && role_imgs[2]) {
            std::string cross_reason;
            if (!CheckBayerRolesCrossFrame(*role_imgs[0], *role_imgs[1], *role_imgs[2],
                                           &result.warnings, &cross_reason)) {
                result.reason = cross_reason;
                return result;
            }
        }
    }

    ImageBuf red;
    ImageBuf green;
    ImageBuf blue;
    for (DecodedSource& source : decoded_sources) {
        if (source.role == "red") red = std::move(source.image);
        else if (source.role == "green") green = std::move(source.image);
        else if (source.role == "blue") blue = std::move(source.image);
    }
    result = ComposeMonoRgb(red, green, blue);
    return result;
}

QImage ComposeGroupToEncodedImage(const ProjectTrichromeGroup& group,
                                  const QString& sensor_mode,
                                  DecodeMode decode_mode,
                                  int max_edge,
                                  const QString& output_color_space,
                                  int bit_depth,
                                  QString* reason,
                                  ImageBuf* linear_output = nullptr,
                                  const CalibrationTransform* ccm = nullptr,
                                  bool preserve_native = false,
                                  QImage* before_ccm = nullptr) {
    try {
    if (ccm && !preserve_native && !ValidateCalibrationCaptures(
            ccm->context, CapturesForGroup(group), sensor_mode, reason)) return {};
    const bool force_mono = sensor_mode != "bayer";
    const bool log_export_timing = decode_mode == DecodeMode::kExport;
    const auto total_start = SteadyClock::now();
    const auto compose_start = total_start;
    ComposeResult result = ComposeGroupDecoded(group, force_mono, decode_mode);
    const int64_t compose_ms = ElapsedMs(compose_start);
    if (log_export_timing) {
        ObsLog("export.phase", {{"phase", "decode_compose"},
                                {"group", std::to_string(group.group_index)},
                                {"duration_ms", std::to_string(compose_ms)},
                                {"result", result.ok ? "ok" : "fail"},
                                {"reason", result.reason}});
    }
    if (!result.ok) {
        if (reason) *reason = QString::fromStdString(result.reason);
        return {};
    }

    // Render the uncalibrated side from the same decode, before the measured
    // transform. Never reconstruct it from clipped or gamma-encoded output.
    if (before_ccm && ccm && !preserve_native) {
        const auto small = ResizeLongEdge(result.rgb, kPreviewCacheMaxEdge);
        *before_ccm = LinearRgbToQImage(ConvertTrichromeNativeToLinearRec2020(
            small, LegacySrgbAssumptionCalibration()), kDisplayColorSpace, 8);
    }
    if (ccm && !preserve_native && !ccm->flat.apply(result.rgb.data, decode_mode==DecodeMode::kPreview)) {
        if (reason) *reason = QStringLiteral("平场与当前图像尺寸不匹配");
        return {};
    }

    // Trichrome Native Linear → XYZ D65 → Linear Rec.2020.
    // The legacy fallback keeps the former sRGB interpretation. An active
    // measured CCM replaces the Native→XYZ calibration boundary directly,
    // so the image is never normalized from its own content and the CCM is
    // never applied twice.
    TrichromeCalibration calibration = LegacySrgbAssumptionCalibration();
    if (ccm && !preserve_native && ccm->highPrecision()) {
        ccm->applyRpcc(result.rgb.data);
        calibration.id="active_rpcc_linear_srgb_d65";
        calibration.measured=true;
    } else if (ccm && !preserve_native) {
        calibration.native_to_xyz_d65 =
            color::Mul(color::RgbToXyzMatrix(color::kSrgb), ccm->matrix);
        calibration.id = "active_ccm_linear_srgb_d65";
        calibration.measured = true;
    }
    const auto color_start = SteadyClock::now();
    result.rgb = PrepareTrichromeLinearOutput(result.rgb, calibration, preserve_native);
    if (result.rgb.empty()) {
        if (reason) *reason = QStringLiteral("trichrome_color_transform_failed");
        return {};
    }
    if (log_export_timing) {
        ObsLog("export.phase", {{"phase", preserve_native ? "native_linear_passthrough" : "native_to_linear_rec2020"},
                                {"group", std::to_string(group.group_index)},
                                {"duration_ms", std::to_string(ElapsedMs(color_start))},
                                {"calibration", preserve_native ? "bypassed" : std::string(calibration.id)}});
    }
    ObsLog("color.pipeline", {{"source", kTrichromeNativeSpace},
                              {"connection", preserve_native ? "none" : "xyz_d65"},
                              {"working", result.rgb.color_space},
                              {"calibration", preserve_native ? "bypassed" : std::string(calibration.id)},
                              {"measured", !preserve_native && calibration.measured ? "true" : "false"}});

    if (max_edge > 0) {
        const auto resize_start = SteadyClock::now();
        result.rgb = ResizeLongEdge(result.rgb, max_edge);
        if (log_export_timing) {
            ObsLog("export.phase", {{"phase", "resize"},
                                    {"group", std::to_string(group.group_index)},
                                    {"duration_ms", std::to_string(ElapsedMs(resize_start))},
                                    {"max_edge", std::to_string(max_edge)},
                                    {"width", std::to_string(result.rgb.width())},
                                    {"height", std::to_string(result.rgb.height())}});
        }
    }

    if (linear_output) {
        *linear_output = std::move(result.rgb);
        if (reason) *reason = QStringLiteral("ok");
        return {};
    }

    const auto encode_start = SteadyClock::now();
    QImage image = LinearRgbToQImage(result.rgb, output_color_space, bit_depth);
    const int64_t encode_ms = ElapsedMs(encode_start);
    if (log_export_timing) {
        ObsLog("export.phase", {{"phase", "encode_qimage"},
                                {"group", std::to_string(group.group_index)},
                                {"duration_ms", std::to_string(encode_ms)},
                                {"color_space", output_color_space.toStdString()},
                                {"bit_depth", std::to_string(bit_depth)},
                                {"width", std::to_string(result.rgb.width())},
                                {"height", std::to_string(result.rgb.height())},
                                {"result", image.isNull() ? "fail" : "ok"}});
    }
    if (image.isNull() && reason) *reason = "preview_image_empty";
    else if (reason) *reason = "ok";
    if (log_export_timing) {
        ObsLog("export.phase", {{"phase", "compose_to_qimage_total"},
                                {"group", std::to_string(group.group_index)},
                                {"duration_ms", std::to_string(ElapsedMs(total_start))},
                                {"result", image.isNull() ? "fail" : "ok"}});
    }
    return image;
    } catch (const std::exception& error) {
        if (linear_output) *linear_output = ImageBuf{};
        if (reason) *reason = QString("Composition failed / 合成失败: %1").arg(QString::fromUtf8(error.what()));
        return {};
    } catch (...) {
        if (linear_output) *linear_output = ImageBuf{};
        if (reason) *reason = QStringLiteral("Composition failed / 合成失败：内存或解码异常");
        return {};
    }
}

TrichromeCacheInput CacheInputFor(const ProjectTrichromeGroup& group,
                                  const QString& sensor_mode,
                                  const QString& role_order,
                                  DecodeMode decode_mode,
                                  const std::string& ccm_identity = "none") {
    TrichromeCacheInput input;
    input.ccm_identity = ccm_identity;
    input.sensor_mode = sensor_mode.toStdString();
    input.role_order = role_order.toStdString();
    input.decode_mode =
        decode_mode == DecodeMode::kPreview ? "preview" : "export";
    input.max_edge = decode_mode == DecodeMode::kPreview
        ? kPreviewCacheMaxEdge
        : 0;
    input.paths.reserve(group.sources.size());
    for (const ProjectTrichromeSource& source : group.sources)
        input.paths.emplace_back(source.path);
    return input;
}

std::string DcpPreviewCacheIdentity(const DcpSettings& dcp) {
    return ("dcp-sdk-v1.3-ab:" + dcp.system + ":" + dcp.fingerprint + ":" + dcp.error + ":" +
        QString::number(dcp.neutral[0],'g',17) + "," + QString::number(dcp.neutral[1],'g',17) + "," +
        QString::number(dcp.neutral[2],'g',17)).toStdString();
}

QImage CacheDcpComparisonBaseline(const ImageBuf& native, const CompositeMetadata& metadata,
                                  const DcpSettings& selected, const ProjectTrichromeGroup& group,
                                  const QString& sensor, const QString& order) {
    try {
    const auto baseline = DcpSettingsForPreview(selected, false);
    QString error;
    const auto image = RenderDcpPreview(native, metadata, baseline, &error);
    if (image.isNull()) { ObsLog("dcp.compare", {{"error", error.toStdString()}}); return {}; }
    TrichromePreviewCache cache;
    std::filesystem::path path;
    std::string reason;
    const auto input = CacheInputFor(group, sensor, order, DecodeMode::kPreview,
        DcpPreviewCacheIdentity(baseline));
    if (!cache.write(cache.keyFor(input), image, &path, &reason))
        ObsLog("cache.write", {{"result", "ignored"}, {"reason", reason}});
    return image;
    } catch (...) {
        ObsLog("dcp.compare", {{"error", "optional_comparison_cache_failed"}});
        return {};
    }
}

ComposeTaskResult ComposePreviewFrame(int generation,
                                      int group_index,
                                      const ProjectTrichromeGroup& group,
                                      const QString& sensor_mode,
                                      const QString& role_order,
                                      const CalibrationTransform* ccm = nullptr,
                                      const std::string& ccm_identity = "none",
                                      const DcpSettings* dcp = nullptr) {
    ComposeTaskResult task_result;
    task_result.generation = generation;
    task_result.group_index = group_index;

    TrichromePreviewCache cache;
    const TrichromeCacheInput cache_input = CacheInputFor(
        group, sensor_mode, role_order, DecodeMode::kPreview,
        dcp ? DcpPreviewCacheIdentity(*dcp) : ccm_identity);
    const CacheLookupResult cached = cache.lookup(cache_input);
    const bool pair = ccm && !dcp;
    CacheLookupResult baseline;
    if (pair) baseline = cache.lookup(CacheInputFor(
        group, sensor_mode, role_order, DecodeMode::kPreview, "none"));
    if (cached.hit && (!pair || (baseline.hit && baseline.image.size() == cached.image.size()))) {
        task_result.before_ccm = baseline.image;
        task_result.ok = true;
        task_result.cache_hit = true;
        task_result.image = cached.image;
        task_result.status = QString("Frame %1 restored from cache").arg(group_index + 1);
        return task_result;
    }

    ObsLog("trichrome.compose", {{"event", "start"},
                                 {"group", std::to_string(group_index)},
                                 {"sensor", sensor_mode.toStdString()},
                                 {"decode_mode", "preview"}});
    QString reason;
    QImage image;
    if (dcp) {
        ImageBuf native;
        ComposeGroupToEncodedImage(group, sensor_mode, DecodeMode::kPreview,
            1600, kDisplayColorSpace, 8, &reason, &native, nullptr, true);
        if (!native.empty()) {
            const auto metadata = MetadataForGroup(group, sensor_mode);
            image = RenderDcpPreview(native, metadata, *dcp, &reason);
            // Both sides use the SAME native samples, WB and rendering engine.
            if (!image.isNull() && dcp->active())
                CacheDcpComparisonBaseline(native, metadata, *dcp, group, sensor_mode, role_order);
        }
    } else {
        image = ComposeGroupToEncodedImage(group, sensor_mode, DecodeMode::kPreview,
            kPreviewCacheMaxEdge, kDisplayColorSpace, 8, &reason, nullptr, ccm,
            false, pair ? &task_result.before_ccm : nullptr);
        if (pair && !image.isNull() && !task_result.before_ccm.isNull()) {
            std::filesystem::path path;
            std::string why;
            if (!cache.write(baseline.key, task_result.before_ccm, &path, &why))
                ObsLog("cache.write", {{"category","ccm_before"},{"reason",why}});
        }
    }
    if (image.isNull()) {
        task_result.status = reason;
    } else {
        std::filesystem::path cache_path;
        std::string write_reason;
        const bool cache_written =
            cache.write(cached.key, image, &cache_path, &write_reason);
        if (!cache_written) {
            ObsLog("cache.write", {{"category", "trichrome_preview"},
                                   {"result", "ignored"},
                                   {"reason", write_reason}});
        }
        task_result.ok = true;
        task_result.image = image;
        task_result.status = QString("Frame %1 composed").arg(group_index + 1);
        ObsLog("display.preview", {{"event", "cache_source_ready"},
                                   {"width", std::to_string(image.width())},
                                   {"height", std::to_string(image.height())},
                                   {"max_edge", std::to_string(kPreviewCacheMaxEdge)}});
    }
    ObsLog("trichrome.compose", {{"event", "finish"},
                                 {"group", std::to_string(group_index)},
                                 {"result", task_result.ok ? "ok" : "fail"},
                                 {"reason", task_result.status.toStdString()}});
    return task_result;
}

}  // namespace

ImageBuf StudioTri(const QStringList& paths,const QString& sensor, DecodeMode mode,
                   QString* error,CompositeMetadata* meta){
    std::vector<std::filesystem::path> p;
    for(const auto& s:paths)p.emplace_back(s.toStdU16String());
    auto group=HotFolderGroupFor(p,sensor,"RGB",0);
    *meta=MetadataForGroup(group,sensor);
    auto res=ComposeGroupDecoded(group,sensor=="mono",mode);
    if(!res.ok)*error=QString::fromStdString(res.reason);
    return res.rgb;
}
QImage StudioDisplay(const ImageBuf& work){
    return LinearRgbToQImage(ResizeLongEdge(work,2048),"srgb",8);
}

TrichromeController::TrichromeController(TrichromeImageProvider* image_provider,
                                         QObject* parent)
    : QObject(parent), image_provider_(image_provider) {
    QSettings settings;
    dcp_settings_.system = settings.value("dcp/system", "RGB-v1").toString();
    for (int i=0; i<3; ++i) {
        const double v = settings.value(QString("dcp/neutral%1").arg(i),1.0).toDouble();
        dcp_settings_.neutral[i] = std::isfinite(v) && v>0 && v<=1 ? v : 1.0;
    }
    dcp_auto_export_ = settings.value("dcp/autoExport", true).toBool();
    dcp_preview_enabled_ = settings.value("dcp/previewEnabled", true).toBool();
    dcp_settings_.uncompressed = settings.value("dcp/uncompressed", true).toBool();
    const QString dcp_path = settings.value("dcp/profilePath").toString();
    if (!dcp_path.isEmpty()) {
        QString error;
        if (!ReadDcpSettings(dcp_path, &dcp_settings_, &error)) {
            // Never silently export unprofiled images after a saved profile disappears.
            dcp_auto_export_ = false;
            status_ = "DCP not loaded: " + error;
            dcp_settings_.error = status_;
            dcp_settings_.name = status_;
        }
    }
    const auto previous = settings.value("export/format", "dng").toString();
    export_format_ = NormalizeExportFormat(previous);
    if (previous != export_format_) {
        settings.setValue("export/format", export_format_);
        // A migrated native DNG selection must not start exporting on import.
        if (export_format_ == "dng_dcp") {
            dcp_auto_export_ = false;
            settings.setValue("dcp/autoExport", false);
        }
    }
    // 校准: 载入上次激活的 .ccm.json (setActiveCalibration 里做合法性校验)
    const QString saved_calibration = settings.value(
        QStringLiteral("calibration/active"), QString()).toString();
    if (!saved_calibration.isEmpty()) setActiveCalibration(saved_calibration);
    export_color_space_ = settings.value(
        QStringLiteral("export/colorSpace"), QStringLiteral("acescg_linear")).toString();
    export_name_suffix_ = settings.value(
        QStringLiteral("export/nameSuffix"), QStringLiteral("_rgb")).toString();
    export_folder_ = settings.value(
        QStringLiteral("export/folder"), QString()).toString().trimmed();
    const QSet<QString> supported_spaces = {
        QStringLiteral("aces_ap0_linear"), QStringLiteral("prophoto_linear"),
        QStringLiteral("acescg_linear"), QStringLiteral("rec_2020_linear"),
        QStringLiteral("display_p3"), QStringLiteral("adobe_rgb"),
        QStringLiteral("p3_d65_gamma_2_6"), QStringLiteral("srgb"),
        QStringLiteral("rec_709")};
    if (!supported_spaces.contains(export_color_space_))
        export_color_space_ = QStringLiteral("acescg_linear");
    hot_folder_timer_.setInterval(hot_folder_interval_ms_);
    connect(&hot_folder_timer_, &QTimer::timeout,
            this, &TrichromeController::scanHotFolder);
}

QString TrichromeController::defaultExportFolder() const {
    if (!export_folder_.isEmpty()) return export_folder_;
    if (files_.empty()) return {};
    return QStringFromPath(files_.front().path.parent_path() / "RGB");
}

int TrichromeController::hotFolderPendingCount() const {
    return static_cast<int>(hot_folder_queue_.size()) +
           (hot_folder_processing_ ? 1 : 0);
}

void TrichromeController::chooseHotFolder() {
    if (hot_folder_processing_ || !hot_folder_queue_.empty()) {
        setStatus("Wait for the current hot-folder batch to finish");
        return;
    }
    const std::filesystem::path folder =
        NativeChooseExportTarget("Choose RAW hot folder");
    if (folder.empty()) return;

    ++hot_folder_generation_;
    hot_folder_path_ = QStringFromPath(folder);
    hot_folder_file_states_.clear();
    hot_folder_consumed_identities_.clear();
    hot_folder_queued_identities_.clear();
    hot_folder_reserved_outputs_.clear();
    hot_folder_queue_.clear();
    hot_folder_processed_count_ = 0;
    hot_folder_last_output_.clear();
    emit hotFolderChanged();
    setHotFolderEnabled(true);
}

void TrichromeController::chooseExportFolder() {
    const std::filesystem::path folder =
        NativeChooseExportTarget("Choose export folder");
    if (folder.empty()) return;
    const QString selected = QStringFromPath(folder);
    if (export_folder_ == selected) return;
    export_folder_ = selected;
    QSettings().setValue(QStringLiteral("export/folder"), export_folder_);
    emit exportSettingsChanged();
}

void TrichromeController::clearExportFolder() {
    if (export_folder_.isEmpty()) return;
    export_folder_.clear();
    QSettings().remove(QStringLiteral("export/folder"));
    emit exportSettingsChanged();
}

void TrichromeController::scanHotFolderNow() {
    scanHotFolder();
}

void TrichromeController::setHotFolderEnabled(bool enabled) {
    if (enabled && hot_folder_path_.isEmpty()) {
        setStatus("Choose a hot folder first");
        return;
    }
    if (hot_folder_enabled_ == enabled) return;
    hot_folder_enabled_ = enabled;
    if (enabled) {
        hot_folder_timer_.start();
        setStatus(QString("Watching %1 every %2 seconds")
                      .arg(QFileInfo(hot_folder_path_).fileName())
                      .arg(hot_folder_interval_ms_ / 1000.0, 0, 'g', 2));
        scanHotFolder();
    } else {
        hot_folder_timer_.stop();
        setStatus("Hot-folder monitoring stopped");
    }
    emit hotFolderChanged();
}

void TrichromeController::setHotFolderIntervalMs(int value) {
    value = std::clamp(value, 500, 60000);
    if (hot_folder_interval_ms_ == value) return;
    hot_folder_interval_ms_ = value;
    hot_folder_timer_.setInterval(value);
    emit hotFolderChanged();
}

void TrichromeController::setExportFormat(const QString& value) {
    if (busy_ || exporting_ || hot_folder_enabled_ || hotFolderPendingCount()) {
        setStatus("Stop monitoring and finish exports before changing the output pipeline");
        return;
    }
    const QString normalized = NormalizeExportFormat(value);
    if (export_format_ == normalized) return;
    export_format_ = normalized;
    QSettings().setValue(QStringLiteral("export/format"), normalized);
    emit exportSettingsChanged();
    refreshDcpPreviews();
}

void TrichromeController::refreshDcpPreviews() {
    ++compose_generation_;
    preview_source_.clear();
    current_preview_ = QImage();
    if (image_provider_) image_provider_->clearPreview();
    emit previewChanged();
    if (completeGroupCount() == 0 && export_format_ == "dng_dcp" &&
        !hot_folder_last_output_.isEmpty() && QFileInfo::exists(hot_folder_last_output_)) {
        const int generation = compose_generation_;
        const QString path = hot_folder_last_output_;
        const auto preview = DcpSettingsForPreview(dcp_settings_, dcp_preview_enabled_);
        QPointer<TrichromeController> self(this);
        setBusy(true);
        auto* worker = QThread::create([self, generation, path, preview] {
            QString error;
            const auto image = RenderExistingDcpDng(path, preview, &error, true);
            if (!self) return;
            QMetaObject::invokeMethod(self, [self, generation, image, error] {
                if (!self || self->compose_generation_ != generation) return;
                self->setBusy(false);
                if (image.isNull()) { self->setStatus(error); return; }
                self->current_preview_ = image;
                self->preview_source_ = self->publishPreview(image);
                emit self->previewChanged();
            }, Qt::QueuedConnection);
        });
        worker->setStackSize(8 * 1024 * 1024);
        worker->setObjectName("DcpCompareHotFolder");
        addWorker(worker, "DcpCompareHotFolder");
        return;
    }
    startBackgroundFrameProcessing();
}

void TrichromeController::setDcpPreviewEnabled(bool enabled) {
    if (busy_ || exporting_ || hot_folder_enabled_ || hotFolderPendingCount()) return;
    if (dcp_preview_enabled_ == enabled) return;
    dcp_preview_enabled_ = enabled;
    QSettings().setValue("dcp/previewEnabled", enabled);
    emit dcpPreviewChanged();
    // Do not change dcp_settings_, the export format or auto-export state.
    refreshDcpPreviews();
}

void TrichromeController::setDcpAutoExport(bool enabled) {
    dcp_auto_export_ = enabled;
    QSettings().setValue("dcp/autoExport", enabled);
    emit exportSettingsChanged();
}

void TrichromeController::setDcpUncompressed(bool enabled) {
    if (busy_ || exporting_ || hot_folder_enabled_ || hotFolderPendingCount()) return;
    if (dcp_settings_.uncompressed == enabled) return;
    dcp_settings_.uncompressed = enabled;
    QSettings().setValue("dcp/uncompressed", enabled);
    emit exportSettingsChanged();
    // Compression changes storage only; do not recompute any previews.
}

void TrichromeController::openDcpPerformanceLog() {
    const QString path = DcpPerformanceLogPath();
    if (!QFileInfo::exists(path)) {
        setStatus("No DCP export timing log yet / 请先导出一张 DCP DNG 后再查看耗时记录");
        return;
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

QString TrichromeController::dcpNeutral() const {
    return QString("%1, %2, %3").arg(dcp_settings_.neutral[0],0,'g',8)
        .arg(dcp_settings_.neutral[1],0,'g',8).arg(dcp_settings_.neutral[2],0,'g',8);
}

void TrichromeController::setDcpNeutral(const QString& value) {
    if (busy_ || exporting_ || hot_folder_enabled_ || hotFolderPendingCount()) return;
    const auto parts = QString(value).replace(QChar(0xff0c), ',').split(',');
    std::array<double,3> neutral{};
    if (parts.size() != 3) { setStatus("White balance: enter R,G,B / 白平衡请输入 R,G,B 三个数值"); return; }
    for (int i=0;i<3;++i) {
        bool ok=false;
        neutral[i] = parts[i].trimmed().toDouble(&ok);
        if (!ok || !std::isfinite(neutral[i]) || neutral[i]<=0 || neutral[i]>1) {
            setStatus("White balance values must be in (0,1] / 白平衡数值必须大于 0 且不超过 1"); return;
        }
    }
    const double largest = *std::max_element(neutral.begin(),neutral.end());
    for (double& v : neutral) v /= largest;
    if (neutral == dcp_settings_.neutral) return;
    dcp_settings_.neutral = neutral;
    for (int i=0;i<3;++i) QSettings().setValue(QString("dcp/neutral%1").arg(i), neutral[i]);
    emit exportSettingsChanged();
    refreshDcpPreviews();
}

void TrichromeController::setDcpSystem(const QString& value) {
    if (busy_ || exporting_ || hot_folder_enabled_ || hotFolderPendingCount()) return;
    const QString key = value.trimmed();
    if (key.isEmpty() || key.size() > 80 || key == dcp_settings_.system) return;
    const bool uncompressed = dcp_settings_.uncompressed;
    dcp_settings_ = DcpSettings{};
    dcp_settings_.uncompressed = uncompressed;
    dcp_settings_.system = key;
    for (int i=0;i<3;++i) QSettings().remove(QString("dcp/neutral%1").arg(i));
    QSettings().setValue("dcp/system", key);
    QSettings().remove("dcp/profilePath");
    emit exportSettingsChanged();
    refreshDcpPreviews();
}

void TrichromeController::chooseDcpProfile(bool chinese) {
    if (busy_ || exporting_ || hot_folder_enabled_ || hotFolderPendingCount()) return;
    const QString path = QFileDialog::getOpenFileName(nullptr, chinese ? "载入 DCP" : "Load DCP", {}, "DCP (*.dcp *.DCP)");
    if (path.isEmpty()) return;
    DcpSettings candidate = dcp_settings_;
    QString error;
    if (!ReadDcpSettings(path, &candidate, &error)) { setStatus(error); return; }
    if (active_group_ >= 0 && active_group_ < completeGroupCount() &&
        !DcpCameraModelsCompatible(candidate.restriction,
            DcpCameraModel(MetadataForGroup(projectGroupFor(active_group_), sensor_mode_), candidate))) {
        setStatus("DCP system mismatch / DCP 与当前相机或光源方案不匹配: " + candidate.restriction);
        return;
    }
    dcp_settings_ = candidate;
    dcp_preview_enabled_ = true;
    QSettings().setValue("dcp/previewEnabled", true);
    emit dcpPreviewChanged();
    export_format_ = "dng_dcp";
    QSettings().setValue("dcp/profilePath", path);
    QSettings().setValue("export/format", export_format_);
    emit exportSettingsChanged();
    refreshDcpPreviews();
    setStatus("DCP loaded / 已载入 DCP: " + candidate.name);
}

void TrichromeController::clearDcpProfile() {
    if (busy_ || exporting_ || hot_folder_enabled_ || hotFolderPendingCount()) return;
    const QString system = dcp_settings_.system;
    const auto neutral = dcp_settings_.neutral;
    const bool uncompressed = dcp_settings_.uncompressed;
    dcp_settings_ = DcpSettings{};
    dcp_settings_.uncompressed = uncompressed;
    dcp_settings_.system = system;
    dcp_settings_.neutral = neutral;
    QSettings().remove("dcp/profilePath");
    emit exportSettingsChanged();
    refreshDcpPreviews();
}

void TrichromeController::openDcpComposite(bool chinese) {
    if (busy_ || exporting_ || hot_folder_enabled_ || hotFolderPendingCount()) return;
    const QString path = QFileDialog::getOpenFileName(nullptr,
        chinese ? "预览合成 DNG" : "Preview composite DNG", {}, "DNG (*.dng *.DNG)");
    if (path.isEmpty()) return;
    const DcpSettings snapshot = dcp_settings_;
    QPointer<TrichromeController> self(this);
    QThread* worker = QThread::create([self, path, snapshot, chinese]() {
        QString error;
        const QImage image = RenderExistingDcpDng(path, snapshot, &error);
        if (!self) return;
        QMetaObject::invokeMethod(self, [self, path, snapshot, image, error, chinese]() {
            if (!self) return;
            if (image.isNull()) { self->setStatus(error); return; }
            auto* dialog = new QDialog;
            dialog->setAttribute(Qt::WA_DeleteOnClose);
            dialog->setWindowTitle(QFileInfo(path).fileName() + " — " +
                (snapshot.active() ? snapshot.name : (chinese ? "内嵌配置" : "Embedded profile")));
            dialog->setStyleSheet("QDialog {background:#292b2e;} QLabel {color:#eeeeee;}");
            auto* layout = new QVBoxLayout(dialog);
            auto* label = new QLabel(dialog);
            label->setPixmap(QPixmap::fromImage(image.scaled(1000,750,Qt::KeepAspectRatio,Qt::SmoothTransformation)));
            label->setAlignment(Qt::AlignCenter);
            layout->addWidget(label);
            layout->addWidget(new QLabel(chinese ? "DCP 预览 · 原始 DNG 未修改" : "DCP preview · Source DNG unchanged", dialog));
            dialog->show();
            self->setStatus("DCP composite preview opened / 已打开 DCP 合成预览");
        }, Qt::QueuedConnection);
    });
    addWorker(worker, "DcpPreviewFile");
}

// 激活 / 停用光谱校准。
// path_or_empty: .ccm.json 路径, 空串 = 停用。
// 仅接受 target_color_space == "linear_srgb_d65" 的配置 —
// "acescg_linear" 是扫描系统直出用的, 在本软件叠加会造成双重变换。
// !! 色域说明: CCM 输出的负分量 (超 sRGB 色域的鲜艳色) 在浮点管线中
// 完整保留, 由导出端的 sRGB→AP0/AP1/ProPhoto 矩阵映射回正值 —
// 本函数之后到导出量化之间不得插入任何 clamp。
void TrichromeController::setActiveCalibration(const QString& path_or_empty) {
    const auto invalidateComparison = [this] {
        if (!hasPreview()) return;
        preview_source_.clear();
        current_preview_ = {};
        if (image_provider_) image_provider_->clearPreview();
        emit previewChanged();
    };
    const QString path = path_or_empty.trimmed();
    if (path.isEmpty()) {
        if (!ccm_active_ && active_calibration_.isEmpty()) return;
        invalidateComparison();
        ccm_active_ = false;
        active_calibration_.clear();
        ccm_matrix_ = {1,0,0, 0,1,0, 0,0,1};
        ccm_identity_ = "none";
        ccm_context_ = {};
        ccm_flat_ = {};
        ccm_roots_ = {};
        QSettings().setValue(QStringLiteral("calibration/active"), QString());
        emit exportSettingsChanged();
        composeActive();
        startBackgroundFrameProcessing();
        setStatus(QStringLiteral("三色系统颜色校准已关闭"));
        return;
    }
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        setStatus(QStringLiteral("Calibration file could not be opened"));
        return;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    const QJsonObject o = doc.object();
    std::array<double, 9> candidate;
    QString validation_error;
    FilmFlat candidate_flat;
    ccm::Mat3d candidate_roots{};
    if (!ReadCalibrationMatrix(o, &candidate, &validation_error, &candidate_flat, &candidate_roots)) {
        setStatus(validation_error);
        return;
    }
    if(o["input_kind"].toString("tri")!="tri") {setStatus("Calibration input mismatch");return;}
    if (o["sensor_mode"].toString() != sensor_mode_) {
        setStatus(QStringLiteral("校准传感器模式不匹配，请先切换 monochrome / Bayer 模式"));
        return;
    }
    invalidateComparison();
    ccm_matrix_ = candidate;
    ccm_roots_ = candidate_roots;
    ccm_context_ = o;
    ccm_flat_ = std::move(candidate_flat);
    ccm_active_ = true;
    active_calibration_ = path;
    // Include schema, source conditions and full-precision coefficients.
    ccm_identity_ = "ccm-pair-v3:" + QCryptographicHash::hash(
        doc.toJson(QJsonDocument::Compact), QCryptographicHash::Sha256).toHex().toStdString();
    QSettings().setValue(QStringLiteral("calibration/active"), path);
    emit exportSettingsChanged();
    composeActive();
    startBackgroundFrameProcessing();
    // The preview header owns the persistent preset badge. Keep task status separate.
    if (completeGroupCount()==0) setStatus("No photos loaded");
}

void TrichromeController::setExportColorSpace(const QString& value) {
    const QSet<QString> supported = {
        QStringLiteral("aces_ap0_linear"), QStringLiteral("prophoto_linear"),
        QStringLiteral("acescg_linear"), QStringLiteral("rec_2020_linear"),
        QStringLiteral("display_p3"), QStringLiteral("adobe_rgb"),
        QStringLiteral("p3_d65_gamma_2_6"), QStringLiteral("srgb"),
        QStringLiteral("rec_709")};
    if (!supported.contains(value) || export_color_space_ == value) return;
    export_color_space_ = value;
    QSettings().setValue(QStringLiteral("export/colorSpace"), value);
    emit exportSettingsChanged();
}

void TrichromeController::setExportNameSuffix(const QString& value) {
    QString normalized = value.trimmed();
    if (normalized.isEmpty()) normalized = QStringLiteral("_rgb");
    if (export_name_suffix_ == normalized) return;
    export_name_suffix_ = normalized;
    QSettings().setValue(QStringLiteral("export/nameSuffix"), normalized);
    emit exportSettingsChanged();
}

void TrichromeController::chooseImport() {
    importPicked(NativeOpenFilesOrFolders("Choose trichrome photos or folder"));
}

void TrichromeController::chooseImportFiles() {
    importPicked(NativeOpenFiles("Choose trichrome photos"));
}

void TrichromeController::chooseImportFolder() {
    const std::filesystem::path folder =
        NativeOpenFolder("Choose trichrome folder");
    if (folder.empty()) return;
    importPicked({folder});
}

void TrichromeController::importPicked(
    const std::vector<std::filesystem::path>& picked) {
    if (picked.empty()) return;
    const std::vector<std::filesystem::path> paths = resolveImportSelection(picked);
    if (paths.empty()) return;

    if (!files_.empty()) {
        ++compose_generation_;
        ++process_generation_;
        ++export_generation_;
        cancelAndDrainWorkers(30000);
        files_.clear();
        groups_model_.clear();
        active_group_ = -1;
        preview_source_.clear();
        current_preview_ = QImage();
        resetPreviewReadiness(0);
        if (image_provider_) {
            image_provider_->clearPreview();
            image_provider_->clearThumbnails();
        }
        emit groupsChanged();
        emit activeGroupChanged();
        emit previewChanged();
    }
    const bool direct_export = export_format_ == "dng_dcp" && dcp_auto_export_;
    {
        QScopedValueRollback<bool> direct_import(direct_dcp_import_, direct_export);
        addFiles(paths);
    }
    if (direct_export && completeGroupCount() > 0) exportAllUsingPreferences();
}

std::vector<std::filesystem::path> TrichromeController::resolveImportSelection(
    const std::vector<std::filesystem::path>& picked) const {
    std::vector<std::filesystem::path> paths;
    bool includes_directory = false;
    for (const std::filesystem::path& picked_path : picked) {
        std::error_code ec;
        if (std::filesystem::is_directory(picked_path, ec)) {
            includes_directory = true;
            const std::string suffix = DetectDominantRawSuffix(picked_path);
            if (suffix.empty()) continue;
            std::vector<std::filesystem::path> folder_paths =
                CollectRollFrames(picked_path, suffix);
            paths.insert(paths.end(), folder_paths.begin(), folder_paths.end());
        } else if (std::filesystem::is_regular_file(picked_path, ec) &&
                   IsImportableRawPath(picked_path)) {
            paths.push_back(picked_path);
        }
    }
    if (includes_directory) {
        std::sort(paths.begin(), paths.end());
        paths.erase(std::unique(paths.begin(), paths.end()), paths.end());
    }
    return paths;
}

void TrichromeController::clear() {
    ++compose_generation_;
    ++process_generation_;
    ++export_generation_;
    cancelAndDrainWorkers(30000);
    files_.clear();
    groups_model_.clear();
    active_group_ = -1;
    preview_source_.clear();
    current_preview_ = QImage();
    resetPreviewReadiness(0);
    if (image_provider_) {
        image_provider_->clearPreview();
        image_provider_->clearThumbnails();
    }
    setStatus("No photos loaded");
    emit groupsChanged();
    emit activeGroupChanged();
    emit previewChanged();
}

void TrichromeController::setActiveGroup(int index) {
    if (index == active_group_) return;
    active_group_ = index;
    preview_source_.clear();
    current_preview_ = QImage();
    if (image_provider_) image_provider_->clearPreview();
    emit activeGroupChanged();
    emit previewChanged();
    composeActive();
}

void TrichromeController::deleteGroup(int index) {
    if (index < 0) return;
    const int first_source = index * 3;
    if (first_source >= static_cast<int>(files_.size())) return;

    ++compose_generation_;
    ++process_generation_;
    ++export_generation_;
    setExportProgress(false, 0, 0, {});
    for (const QPointer<QThread>& worker : workers_) {
        if (worker) worker->requestInterruption();
    }

    const int remove_count =
        std::min(3, static_cast<int>(files_.size()) - first_source);
    files_.erase(files_.begin() + first_source,
                 files_.begin() + first_source + remove_count);

    const bool deleted_active = active_group_ == index;
    if (active_group_ > index) {
        --active_group_;
    }

    const int complete_groups = static_cast<int>(files_.size()) / 3;
    if (complete_groups == 0) {
        active_group_ = -1;
    } else if (active_group_ < 0 || active_group_ >= complete_groups) {
        active_group_ = std::min(index, complete_groups - 1);
    }

    if (deleted_active || active_group_ < 0) {
        preview_source_.clear();
        current_preview_ = QImage();
        if (image_provider_) image_provider_->clearPreview();
    }

    rebuildGroupModel();
    emit activeGroupChanged();
    emit previewChanged();
    setStatus(QString("Deleted frame %1").arg(index + 1));
    ObsLog("command.accepted", {{"command", "DeleteFrame"},
                                {"group", std::to_string(index)},
                                {"removed_sources", std::to_string(remove_count)}});

    if (active_group_ >= 0 && deleted_active) composeActive();
    startBackgroundFrameProcessing();
}

void TrichromeController::composeActive() {
    if (active_group_ < 0 || active_group_ * 3 + 2 >= static_cast<int>(files_.size())) {
        setStatus("Load at least one complete R/G/B group");
        return;
    }
    if (exporting_ && export_format_ == "dng_dcp") {
        // Switching frames must not launch a competing RAW decode during export.
        TrichromePreviewCache cache;
        const auto cached = cache.lookup(CacheInputFor(projectGroupFor(active_group_),
            sensor_mode_, role_order_, DecodeMode::kPreview,
            DcpPreviewCacheIdentity(DcpSettingsForPreview(dcp_settings_, dcp_preview_enabled_))));
        if (cached.hit) {
            current_preview_ = cached.image;
            preview_source_ = publishPreview(cached.image);
            emit previewChanged();
        }
        return;
    }
    const std::vector<std::filesystem::path> active_paths = pathsForGroup(active_group_);
    for (const auto& path : active_paths) {
        if (!PathExists(path)) {
            setStatus("Frame has missing sources");
            return;
        }
    }
    const int generation = ++compose_generation_;
    const int group_index = active_group_;
    const QString sensor_mode = sensor_mode_;
    const QString role_order = role_order_;
    const ProjectTrichromeGroup group = projectGroupFor(group_index);
    ObsLog("command.received", {{"command", "ComposePreview"},
                                {"group", std::to_string(group_index)}});
    ObsLog("command.accepted", {{"command", "ComposePreview"},
                                {"policy", "latest_wins"},
                                {"generation", std::to_string(generation)}});
    setBusy(true);

    QPointer<TrichromeController> self(this);
    // 值捕获校准状态 (worker 线程内不访问成员)
    const bool ccm_on = ccm_active_;
    const CalibrationTransform ccm_mat{ccm_matrix_, ccm_context_, ccm_flat_, ccm_roots_};
    const std::string ccm_id = ccm_identity_;
    const DcpSettings dcp = DcpSettingsForPreview(dcp_settings_, dcp_preview_enabled_);
    const bool dcp_mode = export_format_ == "dng_dcp";
    QThread* worker = QThread::create([self, generation, group_index, group,
                                       sensor_mode, role_order,
                                       ccm_on, ccm_mat, ccm_id, dcp, dcp_mode]() mutable {
        ObsLog("task.started", {{"task", "PreviewCompose"},
                                {"generation", std::to_string(generation)},
                                {"group", std::to_string(group_index)}});
        ComposeTaskResult task_result = ComposePreviewFrame(
            generation, group_index, group, sensor_mode, role_order,
            ccm_on ? &ccm_mat : nullptr, ccm_id, dcp_mode ? &dcp : nullptr);

        if (!self) return;
        QMetaObject::invokeMethod(self, [self, task_result = std::move(task_result)]() mutable {
            if (!self) return;
            if (task_result.generation != self->compose_generation_) {
                ObsLog("task.stale_drop", {{"task", "PreviewCompose"},
                                           {"generation", std::to_string(task_result.generation)}});
                return;
            }
            if (task_result.ok) {
                self->preview_source_ = self->publishPreview(task_result.image, task_result.before_ccm);
                self->current_preview_ = task_result.image;
                self->markPreviewReady(task_result.group_index, true);
                self->publishGroupThumbnail(task_result.group_index,
                                            task_result.image);
                ObsLog("display.preview", {{"event", "publish"},
                                           {"generation", std::to_string(task_result.generation)},
                                           {"source", "image_provider"}});
            } else {
                self->preview_source_.clear();
                self->current_preview_ = QImage();
                self->markPreviewReady(task_result.group_index, false);
                if (self->image_provider_) self->image_provider_->clearPreview();
            }
            emit self->previewChanged();
            self->setStatus(task_result.status);
            ObsLog("task.finished", {{"task", "PreviewCompose"},
                                     {"generation", std::to_string(task_result.generation)},
                                     {"result", task_result.ok ? "ok" : "fail"},
                                     {"cache", task_result.cache_hit ? "hit" : "miss"}});
        }, Qt::QueuedConnection);
    });
    worker->setObjectName("PreviewComposeWorker");
    worker->setStackSize(8 * 1024 * 1024);
    addWorker(worker, "PreviewCompose");
}

void TrichromeController::chooseExport() {
    exportCurrentUsingPreferences();
}

void TrichromeController::exportUsingPreferences(
    const QVariantList& selected_group_indexes) {
    const int complete_groups = static_cast<int>(files_.size()) / 3;
    std::vector<int> group_indexes;
    group_indexes.reserve(selected_group_indexes.size());
    for (const QVariant& value : selected_group_indexes) {
        bool ok = false;
        const int index = value.toInt(&ok);
        if (ok && index >= 0 && index < complete_groups)
            group_indexes.push_back(index);
    }
    if (group_indexes.empty() && active_group_ >= 0)
        group_indexes.push_back(active_group_);
    exportPreferredGroups(std::move(group_indexes));
}

void TrichromeController::exportCurrentUsingPreferences() {
    std::vector<int> group_indexes;
    if (active_group_ >= 0) group_indexes.push_back(active_group_);
    exportPreferredGroups(std::move(group_indexes));
}

void TrichromeController::exportAllUsingPreferences() {
    const int complete_groups = static_cast<int>(files_.size()) / 3;
    std::vector<int> group_indexes;
    group_indexes.reserve(complete_groups);
    for (int i = 0; i < complete_groups; ++i) group_indexes.push_back(i);
    exportPreferredGroups(std::move(group_indexes));
}

void TrichromeController::exportPreferredGroups(
    std::vector<int> group_indexes) {
    if (exporting_) return;
    if (group_indexes.empty()) {
        setStatus("Load at least one complete R/G/B group");
        return;
    }
    const QString folder = defaultExportFolder();
    if (folder.isEmpty()) {
        setStatus("Could not determine the RGB export folder");
        return;
    }

    ExportSettings settings;
    settings.dcp = dcp_settings_;
    settings.format = NormalizeExportFormat(export_format_);
    settings.color_space = export_color_space_.isEmpty()
        ? QStringLiteral("acescg_linear") : export_color_space_;
    settings.bit_depth = 16;
    settings.name_suffix = export_name_suffix_.isEmpty()
        ? QStringLiteral("_rgb") : export_name_suffix_;
    requestBackgroundFrameProcessingStop();
    ++compose_generation_;
    exportGroupsTo(folder, settings, std::move(group_indexes));
}

void TrichromeController::startExport(const QUrl& folder_url,
                                      bool export_all,
                                      const QString& format,
                                      const QString& color_space,
                                      int bit_depth,
                                      const QString& name_suffix) {
    if (exporting_) return;
    QString folder = LocalPathFromUrl(folder_url);
    if (folder.isEmpty()) {
        setStatus("Choose an export folder");
        return;
    }
    ExportSettings settings;
    settings.dcp = dcp_settings_;
    settings.format = NormalizeExportFormat(format);
    settings.color_space = NormalizeExportColorSpace(color_space);
    settings.bit_depth = NormalizeExportBitDepth(bit_depth);
    settings.name_suffix = NormalizeExportNameSuffix(name_suffix);
    requestBackgroundFrameProcessingStop();
    if (export_all)
        exportAllTo(folder, settings);
    else
        exportActiveTo(folder, settings);
}

void TrichromeController::startExportSelected(const QUrl& folder_url,
                                              const QVariantList& group_indexes,
                                              const QString& format,
                                              const QString& color_space,
                                              int bit_depth,
                                              const QString& name_suffix) {
    if (exporting_) return;
    QString folder = LocalPathFromUrl(folder_url);
    if (folder.isEmpty()) {
        setStatus("Choose an export folder");
        return;
    }
    ExportSettings settings;
    settings.dcp = dcp_settings_;
    settings.format = NormalizeExportFormat(format);
    settings.color_space = NormalizeExportColorSpace(color_space);
    settings.bit_depth = NormalizeExportBitDepth(bit_depth);
    settings.name_suffix = NormalizeExportNameSuffix(name_suffix);

    std::vector<int> indexes;
    indexes.reserve(group_indexes.size());
    const int complete_groups = static_cast<int>(files_.size()) / 3;
    for (const QVariant& value : group_indexes) {
        bool ok = false;
        const int index = value.toInt(&ok);
        if (!ok || index < 0 || index >= complete_groups) continue;
        if (std::find(indexes.begin(), indexes.end(), index) == indexes.end())
            indexes.push_back(index);
    }
    if (indexes.empty()) {
        setStatus("Select at least one complete frame to export");
        return;
    }

    requestBackgroundFrameProcessingStop();
    if (indexes.size() == 1) {
        const int previous_active = active_group_;
        active_group_ = indexes.front();
        exportActiveTo(folder, settings);
        active_group_ = previous_active;
    } else {
        exportGroupsTo(folder, settings, std::move(indexes));
    }
}

QString TrichromeController::displayPath(const QUrl& url) const {
    return LocalPathFromUrl(url);
}

bool TrichromeController::openFolder(const QString& folder) const {
    const QString path = QDir::cleanPath(folder.trimmed());
    if (path.isEmpty() || !QFileInfo(path).isDir()) return false;
    return QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

void TrichromeController::exportActiveTo(const QString& folder, const ExportSettings& settings) {
    if (active_group_ < 0 || active_group_ * 3 + 2 >= static_cast<int>(files_.size())) {
        setExportProgress(false, 0, 0, {});
        return;
    }
    const std::vector<std::filesystem::path> active_paths = pathsForGroup(active_group_);
    for (const auto& path : active_paths) {
        if (!PathExists(path)) {
            setExportProgress(false, 0, 0, {});
            setStatus("Resolve missing sources before export");
            return;
        }
    }
    if (folder.isEmpty()) {
        setExportProgress(false, 0, 0, {});
        return;
    }
    QDir dir(folder);
    if (!dir.exists() && !dir.mkpath(".")) {
        setExportProgress(false, 0, 0, {});
        setStatus("Could not create export folder");
        return;
    }
    const int generation = ++export_generation_;
    const int group_index = active_group_;
    const QString sensor_mode = sensor_mode_;
    const ProjectTrichromeGroup group = projectGroupFor(group_index);
    ObsLog("command.received", {{"command", "ExportFrame"},
                                {"group", std::to_string(group_index)},
                                {"format", settings.format.toStdString()},
                                {"bit_depth", std::to_string(settings.bit_depth)},
                                {"icc", settings.format == "tiff" && ExportCanEmbedIcc(settings.color_space) ? "embedded" : "none"},
                                {"color_space", settings.color_space.toStdString()}});
    setExportProgress(true, 0, 1, QString("Exporting frame %1/1...").arg(group_index + 1));
    setStatus(export_progress_text_);
    setBusy(true);
    QPointer<TrichromeController> self(this);
    const bool ccm_on = ccm_active_;
    const CalibrationTransform ccm_mat{ccm_matrix_, ccm_context_, ccm_flat_, ccm_roots_};
    QThread* worker = QThread::create([self, generation, group, group_index,
                                       sensor_mode, folder, settings,
                                       ccm_on, ccm_mat]() {
        const auto task_start = SteadyClock::now();
        ObsLog("task.started", {{"task", "ExportFrame"},
                                {"generation", std::to_string(generation)},
                                {"group", std::to_string(group_index)},
                                {"decode_mode", "export"},
                                {"format", settings.format.toStdString()},
                                {"bit_depth", std::to_string(settings.bit_depth)},
                                {"icc", settings.format == "tiff" && ExportCanEmbedIcc(settings.color_space) ? "embedded" : "none"},
                                {"color_space", settings.color_space.toStdString()}});
        ExportTaskResult result;
        result.generation = generation;
        result.total = 1;
        QString reason;
        const QString out = UniqueExportPathForGroup(
            folder, group, ExportExtension(settings.format), settings.name_suffix);
        ImageBuf image;
        ComposeGroupToEncodedImage(
            group, sensor_mode, DecodeMode::kExport, 0,
            settings.color_space, settings.bit_depth, &reason, &image,
            ccm_on ? &ccm_mat : nullptr, IsNativeLinearExportFormat(settings.format));
        if (QThread::currentThread()->isInterruptionRequested()) {
            result.status = "Export canceled";
        } else if (image.empty()) {
            result.status = reason;
        } else {
            if (self) {
                const QString file_name = QFileInfo(out).fileName();
                QMetaObject::invokeMethod(self, [self, generation, file_name]() {
                    if (!self || generation != self->export_generation_) return;
                    self->setExportProgress(true, 0, 1, QString("Writing %1...").arg(file_name));
                    self->setStatus(self->export_progress_text_);
                }, Qt::QueuedConnection);
            }
            const auto write_start = SteadyClock::now();
            // DNG 走线性直写路径, TIFF 走色彩编码路径 (export_writer 内分界)
            if (settings.format == "dng_dcp") RecordDcpTiming("frame_decode_compose", ElapsedMs(task_start));
            const bool write_ok = WriteConfiguredExport(image, settings.format,
                settings.color_space, settings.bit_depth, out, &reason,
                IsDngExportFormat(settings.format) ? MetadataForGroup(group, sensor_mode) : CompositeMetadata{}, settings.dcp);
            const char* write_phase =
                IsDngExportFormat(settings.format) ? "write_dng" : "write_tiff";
            if (settings.format == "dng_dcp") {
                RecordDcpTiming(write_ok ? "frame_write_ok" : "frame_write_failed", ElapsedMs(write_start));
                RecordDcpTiming("frame_total", ElapsedMs(task_start));
            }
            if (!write_ok) {
                ObsLog("export.phase", {{"phase", write_phase},
                                        {"group", std::to_string(group_index)},
                                        {"duration_ms", std::to_string(ElapsedMs(write_start))},
                                        {"output", QFileInfo(out).fileName().toStdString()},
                                        {"result", "fail"},
                                        {"reason", reason.toStdString()}});
                result.status = "Export failed: " + reason;
            } else {
                ObsLog("export.phase", {{"phase", write_phase},
                                        {"group", std::to_string(group_index)},
                                        {"duration_ms", std::to_string(ElapsedMs(write_start))},
                                        {"output", QFileInfo(out).fileName().toStdString()},
                                        {"result", "ok"}});
                result.ok = true;
                result.exported = 1;
                const auto warning = FormatRawQualityWarning(image, out);
                if (!warning.isEmpty()) result.raw_warnings << warning;
                result.status = QString("Exported %1 (%2)")
                    .arg(QFileInfo(out).fileName(), ExportEncodingLabel(settings));
            }
        }
        ObsLog("export.phase", {{"phase", "export_frame_total"},
                                {"group", std::to_string(group_index)},
                                {"duration_ms", std::to_string(ElapsedMs(task_start))},
                                {"result", result.ok ? "ok" : "fail"},
                                {"status", result.status.toStdString()}});
        if (!self) return;
        QMetaObject::invokeMethod(self, [self, folder, result = std::move(result)]() {
            if (!self) return;
            if (result.generation != self->export_generation_) {
                ObsLog("task.stale_drop", {{"task", "ExportFrame"},
                                           {"generation", std::to_string(result.generation)}});
                return;
            }
            self->setExportProgress(false, result.ok ? result.exported : 0,
                                    result.total, result.status);
            self->setStatus(result.status);
            if (result.ok)
                emit self->exportCompleted(folder, result.exported);
            if (!result.raw_warnings.isEmpty())
                emit self->rawQualityWarning(result.raw_warnings.join("\n\n"));
            ObsLog("task.finished", {{"task", "ExportFrame"},
                                     {"generation", std::to_string(result.generation)},
                                     {"result", result.ok ? "ok" : "fail"},
                                     {"status", result.status.toStdString()}});
        }, Qt::QueuedConnection);
    });
    worker->setObjectName("ExportFrameWorker");
    worker->setStackSize(8 * 1024 * 1024);
    addWorker(worker, "ExportFrame");
}

void TrichromeController::exportGroupsTo(const QString& folder,
                                         const ExportSettings& settings,
                                         std::vector<int> group_indexes) {
    if (group_indexes.empty()) {
        setExportProgress(false, 0, 0, {});
        return;
    }
    std::sort(group_indexes.begin(), group_indexes.end());
    group_indexes.erase(std::unique(group_indexes.begin(), group_indexes.end()),
                        group_indexes.end());
    const int complete_groups = static_cast<int>(files_.size()) / 3;
    for (int index : group_indexes) {
        if (index < 0 || index >= complete_groups) {
            setExportProgress(false, 0, 0, {});
            setStatus("Select complete frames before export");
            return;
        }
        for (const auto& path : pathsForGroup(index)) {
            if (!PathExists(path)) {
                setExportProgress(false, 0, 0, {});
                setStatus("Resolve missing sources before export");
                return;
            }
        }
    }
    if (folder.isEmpty()) {
        setExportProgress(false, 0, 0, {});
        return;
    }
    QDir dir(folder);
    if (!dir.exists() && !dir.mkpath(".")) {
        setExportProgress(false, 0, 0, {});
        setStatus("Could not create export folder");
        return;
    }
    const int generation = ++export_generation_;
    const QString sensor_mode = sensor_mode_;
    std::vector<ProjectTrichromeGroup> groups;
    const QString role_order = role_order_;
    groups.reserve(group_indexes.size());
    for (int index : group_indexes) groups.push_back(projectGroupFor(index));
    ObsLog("command.received", {{"command", "ExportAll"},
                                {"groups", std::to_string(groups.size())},
                                {"format", settings.format.toStdString()},
                                {"bit_depth", std::to_string(settings.bit_depth)},
                                {"icc", settings.format == "tiff" && ExportCanEmbedIcc(settings.color_space) ? "embedded" : "none"},
                                {"color_space", settings.color_space.toStdString()}});
    setExportProgress(true, 0, static_cast<int>(groups.size()),
                      QString("Exporting frame 1/%1...").arg(groups.size()));
    setStatus(export_progress_text_);
    setBusy(true);
    QPointer<TrichromeController> self(this);
    const bool ccm_on = ccm_active_;
    const CalibrationTransform ccm_mat{ccm_matrix_, ccm_context_, ccm_flat_, ccm_roots_};
    QThread* worker = QThread::create([self, generation, groups = std::move(groups),
                                       sensor_mode, role_order, folder, settings,
                                       ccm_on, ccm_mat, preview_enabled = dcp_preview_enabled_]() {
        const auto task_start = SteadyClock::now();
        ObsLog("task.started", {{"task", "ExportAll"},
                                {"generation", std::to_string(generation)},
                                {"groups", std::to_string(groups.size())},
                                {"decode_mode", "export"},
                                {"format", settings.format.toStdString()},
                                {"bit_depth", std::to_string(settings.bit_depth)},
                                {"icc", settings.format == "tiff" && ExportCanEmbedIcc(settings.color_space) ? "embedded" : "none"},
                                {"color_space", settings.color_space.toStdString()}});
        ExportTaskResult result;
        result.generation = generation;
        result.total = static_cast<int>(groups.size());
        QSet<QString> reserved_paths;
        for (size_t i = 0; i < groups.size(); ++i) {
            const auto frame_start = SteadyClock::now();
            if (QThread::currentThread()->isInterruptionRequested()) {
                result.status = "Export canceled";
                break;
            }
            if (self) {
                const int frame = static_cast<int>(i) + 1;
                const int total = static_cast<int>(groups.size());
                QMetaObject::invokeMethod(self, [self, generation, frame, total]() {
                    if (!self || generation != self->export_generation_) return;
                    self->setExportProgress(
                        true, frame - 1, total,
                        QString("Exporting frame %1/%2...").arg(frame).arg(total));
                    self->setStatus(self->export_progress_text_);
                }, Qt::QueuedConnection);
            }
            QString reason;
            const QString out = UniqueExportPathForGroup(
                folder, groups[i], ExportExtension(settings.format),
                settings.name_suffix, &reserved_paths);
            ImageBuf image;
            ComposeGroupToEncodedImage(
                groups[i], sensor_mode, DecodeMode::kExport, 0,
                settings.color_space, settings.bit_depth, &reason, &image,
                ccm_on ? &ccm_mat : nullptr, IsNativeLinearExportFormat(settings.format));
            if (QThread::currentThread()->isInterruptionRequested()) {
                result.status = "Export canceled";
                break;
            }
            if (image.empty()) {
                result.status = QString("Frame %1: %2").arg(i + 1).arg(reason);
                break;
            }
            if (self) {
                const int frame = static_cast<int>(i) + 1;
                const int total = static_cast<int>(groups.size());
                const QString file_name = QFileInfo(out).fileName();
                QMetaObject::invokeMethod(self, [self, generation, frame, total, file_name]() {
                    if (!self || generation != self->export_generation_) return;
                    self->setExportProgress(
                        true, frame - 1, total,
                        QString("Writing %1 (%2/%3)...").arg(file_name).arg(frame).arg(total));
                    self->setStatus(self->export_progress_text_);
                }, Qt::QueuedConnection);
            }
            const auto write_start = SteadyClock::now();
            // DNG 走线性直写路径, TIFF 走色彩编码路径 (export_writer 内分界)
            QImage exported_preview;
            if (settings.format == "dng_dcp") RecordDcpTiming("frame_decode_compose", ElapsedMs(frame_start));
            const bool write_ok = WriteConfiguredExport(image, settings.format,
                settings.color_space, settings.bit_depth, out, &reason,
                IsDngExportFormat(settings.format) ? MetadataForGroup(groups[i], sensor_mode) : CompositeMetadata{}, settings.dcp,
                settings.format == "dng_dcp" ? &exported_preview : nullptr);
            if (settings.format == "dng_dcp") {
                RecordDcpTiming(write_ok ? "frame_write_ok" : "frame_write_failed", ElapsedMs(write_start));
                RecordDcpTiming("frame_total", ElapsedMs(frame_start));
            }
            const char* write_phase =
                IsDngExportFormat(settings.format) ? "write_dng" : "write_tiff";
            if (!write_ok) {
                ObsLog("export.phase", {{"phase", write_phase},
                                        {"group", std::to_string(groups[i].group_index)},
                                        {"frame", std::to_string(i + 1)},
                                        {"duration_ms", std::to_string(ElapsedMs(write_start))},
                                        {"output", QFileInfo(out).fileName().toStdString()},
                                        {"result", "fail"},
                                        {"reason", reason.toStdString()}});
                result.status = QString("Frame %1 export failed: %2").arg(i + 1).arg(reason);
                break;
            }
            ObsLog("export.phase", {{"phase", write_phase},
                                    {"group", std::to_string(groups[i].group_index)},
                                    {"frame", std::to_string(i + 1)},
                                    {"duration_ms", std::to_string(ElapsedMs(write_start))},
                                    {"output", QFileInfo(out).fileName().toStdString()},
                                    {"result", "ok"}});
            ++result.exported;
            const auto warning = FormatRawQualityWarning(image, out);
            if (!warning.isEmpty() && result.raw_warnings.size() < 20)
                result.raw_warnings << warning;
            if (!exported_preview.isNull()) {
                // Reuse the exact SDK rendition embedded in the DNG. Failure to
                // cache this optional preview must not invalidate a saved DNG.
                try {
                    TrichromePreviewCache cache;
                    const auto input = CacheInputFor(groups[i], sensor_mode, role_order,
                        DecodeMode::kPreview, DcpPreviewCacheIdentity(settings.dcp));
                    std::filesystem::path cache_path;
                    std::string cache_reason;
                    const bool cached = cache.write(cache.keyFor(input), exported_preview,
                        &cache_path, &cache_reason);
                    if (!cached) ObsLog("cache.write", {{"result", "ignored"}, {"reason", cache_reason}});
                } catch (...) {}
                if (settings.dcp.active()) {
                    const auto baseline = CacheDcpComparisonBaseline(image,
                        MetadataForGroup(groups[i], sensor_mode), settings.dcp,
                        groups[i], sensor_mode, role_order);
                    if (!preview_enabled) exported_preview = baseline;
                }
                const int group_index = groups[i].group_index;
                if (self && !exported_preview.isNull()) QMetaObject::invokeMethod(self, [self, generation, group_index, exported_preview]() {
                    if (!self || generation != self->export_generation_) return;
                    self->publishGroupThumbnail(group_index, exported_preview);
                    self->markPreviewReady(group_index, true);
                    if (self->active_group_ == group_index) {
                        self->current_preview_ = exported_preview;
                        self->preview_source_ = self->publishPreview(exported_preview);
                        emit self->previewChanged();
                    }
                }, Qt::QueuedConnection);
            }
            ObsLog("export.phase", {{"phase", "export_frame_total"},
                                    {"group", std::to_string(groups[i].group_index)},
                                    {"frame", std::to_string(i + 1)},
                                    {"duration_ms", std::to_string(ElapsedMs(frame_start))},
                                    {"result", "ok"}});
            if (self) {
                const int exported = result.exported;
                const int total = static_cast<int>(groups.size());
                QMetaObject::invokeMethod(self, [self, generation, exported, total]() {
                    if (!self || generation != self->export_generation_) return;
                    self->setExportProgress(
                        true, exported, total,
                        QString("Exported %1/%2 frames").arg(exported).arg(total));
                    self->setStatus(self->export_progress_text_);
                }, Qt::QueuedConnection);
            }
        }
        result.ok = result.exported == static_cast<int>(groups.size());
        if (result.ok)
                result.status = QString("Exported %1 frames (%2)")
                    .arg(result.exported)
                    .arg(ExportEncodingLabel(settings));
        ObsLog("export.phase", {{"phase", "export_all_total"},
                                {"duration_ms", std::to_string(ElapsedMs(task_start))},
                                {"result", result.ok ? "ok" : "fail"},
                                {"exported", std::to_string(result.exported)},
                                {"total", std::to_string(result.total)},
                                {"status", result.status.toStdString()}});
        if (!self) return;
        QMetaObject::invokeMethod(self, [self, folder, result = std::move(result)]() {
            if (!self) return;
            if (result.generation != self->export_generation_) {
                ObsLog("task.stale_drop", {{"task", "ExportAll"},
                                           {"generation", std::to_string(result.generation)}});
                return;
            }
            self->setExportProgress(false, result.exported, result.total, result.status);
            self->setStatus(result.status);
            if (result.ok)
                emit self->exportCompleted(folder, result.exported);
            if (!result.raw_warnings.isEmpty())
                emit self->rawQualityWarning(result.raw_warnings.join("\n\n"));
            ObsLog("task.finished", {{"task", "ExportAll"},
                                     {"generation", std::to_string(result.generation)},
                                     {"result", result.ok ? "ok" : "fail"},
                                     {"exported", std::to_string(result.exported)},
                                     {"total", std::to_string(result.total)},
                                     {"status", result.status.toStdString()}});
        }, Qt::QueuedConnection);
    });
    worker->setObjectName("ExportAllWorker");
    worker->setStackSize(8 * 1024 * 1024);
    addWorker(worker, "ExportAll");
}

void TrichromeController::exportAllTo(const QString& folder, const ExportSettings& settings) {
    const int complete_groups = static_cast<int>(files_.size()) / 3;
    if (complete_groups <= 0) {
        setExportProgress(false, 0, 0, {});
        return;
    }
    std::vector<int> group_indexes;
    group_indexes.reserve(complete_groups);
    for (int i = 0; i < complete_groups; ++i) group_indexes.push_back(i);
    exportGroupsTo(folder, settings, std::move(group_indexes));
}

void TrichromeController::setSensorMode(const QString& value) {
    if (exporting_) return;
    if (value != "mono" && value != "bayer") return;
    if (sensor_mode_ == value) return;
    sensor_mode_ = value;
    emit sensorModeChanged();
    if (ccm_active_) { setActiveCalibration(QString()); return; }
    composeActive();
    startBackgroundFrameProcessing();
}

void TrichromeController::setRoleOrder(const QString& value) {
    if (exporting_) return;
    QString normalized = value.toUpper();
    QString sorted = normalized;
    std::sort(sorted.begin(), sorted.end());
    if (sorted != QStringLiteral("BGR") || role_order_ == normalized) return;
    role_order_ = normalized;
    emit roleOrderChanged();
    rebuildGroupModel();
    composeActive();
    startBackgroundFrameProcessing();
}

void TrichromeController::setSortMode(const QString& value) {
    if (exporting_) return;
    if (value != "filename" && value != "selection") return;
    if (sort_mode_ == value) return;
    sort_mode_ = value;
    emit sortModeChanged();
    regroup();
}

void TrichromeController::setStatus(QString status) {
    if (status_ == status) return;
    status_ = std::move(status);
    emit statusChanged();
}

void TrichromeController::setBusy(bool busy) {
    if (busy_ == busy) return;
    busy_ = busy;
    emit busyChanged();
}

void TrichromeController::setExportProgress(bool exporting,
                                            int current,
                                            int total,
                                            QString text) {
    current = std::max(0, current);
    total = std::max(0, total);
    if (total > 0) current = std::min(current, total);
    if (exporting_ == exporting &&
        export_progress_current_ == current &&
        export_progress_total_ == total &&
        export_progress_text_ == text) {
        return;
    }
    exporting_ = exporting;
    export_progress_current_ = current;
    export_progress_total_ = total;
    export_progress_text_ = std::move(text);
    emit exportProgressChanged();
}

int TrichromeController::previewReadyCount() const {
    return static_cast<int>(std::count(preview_ready_groups_.begin(),
                                       preview_ready_groups_.end(), true));
}

void TrichromeController::setProcessProgress(bool active, int current, int total) {
    current = std::max(0, current);
    total = std::max(0, total);
    if (total > 0) current = std::min(current, total);
    if (process_progress_active_ == active &&
        process_progress_current_ == current &&
        process_progress_total_ == total) {
        return;
    }
    process_progress_active_ = active;
    process_progress_current_ = current;
    process_progress_total_ = total;
    emit processProgressChanged();
}

void TrichromeController::resetPreviewReadiness(int total) {
    total = std::max(0, total);
    if (static_cast<int>(preview_ready_groups_.size()) == total &&
        std::none_of(preview_ready_groups_.begin(), preview_ready_groups_.end(),
                     [](bool ready) { return ready; })) {
        return;
    }
    preview_ready_groups_.assign(total, false);
    emit processProgressChanged();
}

void TrichromeController::markPreviewReady(int group_index, bool ready) {
    if (group_index < 0 ||
        group_index >= static_cast<int>(preview_ready_groups_.size()) ||
        preview_ready_groups_[group_index] == ready) {
        return;
    }
    preview_ready_groups_[group_index] = ready;
    emit processProgressChanged();
}

void TrichromeController::addFiles(std::vector<std::filesystem::path> paths) {
    bool changed = false;
    for (std::filesystem::path& path : paths) {
        if (!IsImportableRawPath(path)) continue;
        files_.push_back(SourceFile{std::move(path), static_cast<int>(files_.size())});
        changed = true;
    }
    if (!changed) return;
    regroup();
}

void TrichromeController::addWorker(QThread* worker, const QString& task_name) {
    if (!worker) return;
    workers_.push_back(worker);
    ++active_workers_;
    setBusy(active_workers_ > 0);
    ObsLog("worker.started", {{"task", task_name.toStdString()},
                              {"active", std::to_string(active_workers_)}});
    connect(worker, &QThread::finished, this, [this, worker, task_name]() {
        workers_.erase(std::remove_if(workers_.begin(), workers_.end(),
                                      [worker](const QPointer<QThread>& ptr) {
                                          return ptr.isNull() || ptr.data() == worker;
                                      }),
                       workers_.end());
        active_workers_ = std::max(0, active_workers_ - 1);
        setBusy(active_workers_ > 0);
        ObsLog("worker.finished", {{"task", task_name.toStdString()},
                                   {"active", std::to_string(active_workers_)}});
        worker->deleteLater();
    });
    worker->start();
}

void TrichromeController::cancelAndDrainWorkers(int timeout_ms) {
    ++compose_generation_;
    ++process_generation_;
    ++export_generation_;
    setExportProgress(false, 0, 0, {});
    setProcessProgress(false, 0, 0);
    ObsLog("worker.drain", {{"event", "start"},
                            {"active", std::to_string(active_workers_)}});
    const auto snapshot = workers_;
    for (const QPointer<QThread>& worker : snapshot) {
        if (!worker) continue;
        worker->requestInterruption();
        if (!worker->wait(timeout_ms)) {
            ObsLog("worker.drain", {{"event", "timeout"},
                                    {"object", worker->objectName().toStdString()}});
        }
    }
    active_workers_ = 0;
    workers_.clear();
    setBusy(false);
    ObsLog("worker.drain", {{"event", "finish"}});
}

void TrichromeController::requestBackgroundFrameProcessingStop() {
    ++process_generation_;
    for (const QPointer<QThread>& worker : workers_) {
        if (worker && worker->objectName() == "ProcessImportedFramesWorker")
            worker->requestInterruption();
    }
    setProcessProgress(false, process_progress_current_, process_progress_total_);
    ObsLog("worker.interrupt", {{"task", "ProcessImportedFrames"},
                                {"reason", "export_requested"}});
}

void TrichromeController::scanHotFolder() {
    if (!hot_folder_enabled_ || hot_folder_path_.isEmpty()) return;
    const std::filesystem::path folder = PathFromQString(hot_folder_path_);
    std::error_code folder_ec;
    if (!std::filesystem::is_directory(folder, folder_ec)) {
        hot_folder_timer_.stop();
        hot_folder_enabled_ = false;
        setStatus("Hot folder is no longer available");
        emit hotFolderChanged();
        return;
    }

    const std::filesystem::path output_folder = export_folder_.isEmpty()
        ? folder / "RGB" : PathFromQString(export_folder_);
    std::error_code output_ec;
    std::filesystem::create_directories(output_folder, output_ec);
    if (output_ec) {
        setStatus("Could not create export folder");
        return;
    }

    const std::vector<HotFolderCandidate> candidates =
        ScanHotFolderCandidates(folder);
    std::set<std::string> seen_paths;
    std::vector<const HotFolderCandidate*> ready;
    for (const HotFolderCandidate& candidate : candidates) {
        const std::string path_key = LowerPathKey(candidate.path);
        seen_paths.insert(path_key);
        auto [it, inserted] = hot_folder_file_states_.try_emplace(
            path_key, HotFileState{candidate.size, candidate.modified, 0});
        if (!inserted) {
            if (it->second.size == candidate.size &&
                it->second.modified == candidate.modified) {
                it->second.stable_polls = std::min(2, it->second.stable_polls + 1);
            } else {
                it->second = HotFileState{candidate.size, candidate.modified, 0};
            }
        }
        if (it->second.stable_polls >= 1 &&
            hot_folder_consumed_identities_.count(candidate.identity) == 0 &&
            hot_folder_queued_identities_.count(candidate.identity) == 0) {
            ready.push_back(&candidate);
        }
    }
    for (auto it = hot_folder_file_states_.begin();
         it != hot_folder_file_states_.end();) {
        if (seen_paths.count(it->first) == 0) it = hot_folder_file_states_.erase(it);
        else ++it;
    }

    std::size_t offset = 0;
    while (ready.size() - offset >= 3) {
        // 输出格式跟随用户的成片格式设置 (与手动导出一致)
        const QString hot_format = NormalizeExportFormat(export_format_);
        const std::filesystem::path output = NextHotFolderOutputPath(
            output_folder, hot_folder_reserved_outputs_,
            IsDngExportFormat(hot_format) ? ".dng" : ".tif");
        if (output.empty()) {
            setStatus("Could not allocate a hot-folder output name");
            break;
        }
        HotFolderBatch batch;
        batch.output = output;
        batch.sensor_mode = sensor_mode_;
        batch.role_order = role_order_;
        batch.format = hot_format;
        batch.dcp = dcp_settings_;
        batch.dcp_preview_enabled = dcp_preview_enabled_;
        batch.ccm_active = ccm_active_;
        batch.ccm = {ccm_matrix_, ccm_context_, ccm_flat_, ccm_roots_};
        batch.color_space = export_color_space_.isEmpty()
            ? QStringLiteral("acescg_linear") : export_color_space_;
        for (int i = 0; i < 3; ++i) {
            const HotFolderCandidate& candidate = *ready[offset++];
            batch.paths.push_back(candidate.path);
            batch.identities.push_back(candidate.identity);
            hot_folder_queued_identities_.insert(candidate.identity);
        }
        hot_folder_reserved_outputs_.insert(LowerPathKey(output));
        hot_folder_queue_.push_back(std::move(batch));
    }
    emit hotFolderChanged();
    startNextHotFolderBatch();
}

void TrichromeController::startNextHotFolderBatch() {
    if (hot_folder_processing_ || hot_folder_queue_.empty()) return;
    HotFolderBatch batch = std::move(hot_folder_queue_.front());
    hot_folder_queue_.pop_front();
    hot_folder_processing_ = true;
    const int generation = hot_folder_generation_;
    const int group_index = hot_folder_processed_count_;
    const ProjectTrichromeGroup group = HotFolderGroupFor(
        batch.paths, batch.sensor_mode, batch.role_order, group_index);
    const QString output = QStringFromPath(batch.output);
    const QString temporary = output + QStringLiteral(".part");
    setStatus(QString("Composing hot-folder batch to %1...")
                  .arg(QFileInfo(output).fileName()));
    emit hotFolderChanged();

    QPointer<TrichromeController> self(this);
    QThread* worker = QThread::create(
        [self, generation, group, batch = std::move(batch), output, temporary]() mutable {
            HotFolderTaskResult result;
            result.generation = generation;
            result.output = output;
            result.identities = std::move(batch.identities);
            QString reason;
            ImageBuf image;
            ComposeGroupToEncodedImage(group, batch.sensor_mode,
                                       DecodeMode::kExport, 0,
                                       batch.color_space, 16,
                                       &reason, &image,
                                       batch.ccm_active ? &batch.ccm : nullptr,
                                       IsNativeLinearExportFormat(batch.format),
                                       batch.ccm_active && batch.format=="dng" ? &result.before_ccm : nullptr);
            if (QThread::currentThread()->isInterruptionRequested()) {
                result.status = "Hot-folder composition canceled";
            } else if (image.empty()) {
                result.status = "Hot-folder composition failed: " + reason;
            } else {
                if (batch.format != "dng_dcp") {
                  ImageBuf preview_image = ResizeLongEdge(image, kPreviewCacheMaxEdge);
                  if (IsNativeLinearExportFormat(batch.format)) {
                    auto display_calibration = LegacySrgbAssumptionCalibration();
                    if (batch.ccm_active && ValidateCalibrationCaptures(batch.ccm.context,
                            CapturesForGroup(group), batch.sensor_mode, nullptr)) {
                        // ResizeLongEdge may share storage with the native TIFF.
                        ImageBuf corrected=preview_image;
                        if(batch.ccm.flat.active() || batch.ccm.highPrecision()) corrected.data=preview_image.data.clone();
                        if(batch.ccm.flat.apply(corrected.data,false,image.data.size())) {
                            result.before_ccm = LinearRgbToQImage(ConvertTrichromeNativeToLinearRec2020(
                                preview_image, display_calibration), kDisplayColorSpace, 8);
                            preview_image=std::move(corrected);
                            if(batch.ccm.highPrecision()) batch.ccm.applyRpcc(preview_image.data);
                            else display_calibration.native_to_xyz_d65 = color::Mul(
                                color::RgbToXyzMatrix(color::kSrgb), batch.ccm.matrix);
                        }
                    }
                    preview_image = ConvertTrichromeNativeToLinearRec2020(
                        preview_image, display_calibration);
                }
                  result.preview = LinearRgbToQImage(preview_image, QStringLiteral("srgb"), 8);
                }
                QFile::remove(temporary);
                // DNG 走线性直写, TIFF 走色彩编码 (与手动导出同一分界)
                const bool hot_write_ok = WriteConfiguredExport(image, batch.format,
                    batch.color_space, 16, temporary, &reason,
                    IsDngExportFormat(batch.format) ? MetadataForGroup(group, batch.sensor_mode) : CompositeMetadata{}, batch.dcp,
                    batch.format == "dng_dcp" ? &result.preview : nullptr);
                if (!hot_write_ok) {
                    result.status = "Hot-folder write failed: " + reason;
                } else if (QThread::currentThread()->isInterruptionRequested()) {
                    QFile::remove(temporary);
                    result.status = "Hot-folder composition canceled";
                } else if (QFileInfo::exists(output) ||
                           !QFile::rename(temporary, output)) {
                    QFile::remove(temporary);
                    result.status = "Hot-folder final rename failed";
                } else {
                    result.ok = true;
                    result.raw_warning = FormatRawQualityWarning(image, output);
                    if (batch.format == "dng_dcp" && batch.dcp.active()) {
                        const auto baseline = CacheDcpComparisonBaseline(image,
                            MetadataForGroup(group, batch.sensor_mode), batch.dcp,
                            group, batch.sensor_mode, batch.role_order);
                        if (!batch.dcp_preview_enabled) result.preview = baseline;
                    }
                    result.status = QString("Created %1 from 3 RAW files")
                        .arg(QFileInfo(output).fileName());
                }
            }

            if (!self) return;
            QMetaObject::invokeMethod(
                self,
                [self, result = std::move(result)]() mutable {
                    if (!self) return;
                    for (const std::string& identity : result.identities) {
                        self->hot_folder_queued_identities_.erase(identity);
                        self->hot_folder_consumed_identities_.insert(identity);
                    }
                    self->hot_folder_reserved_outputs_.erase(
                        LowerPathKey(PathFromQString(result.output)));
                    self->hot_folder_processing_ = false;
                    if (result.generation == self->hot_folder_generation_ && result.ok) {
                        ++self->hot_folder_processed_count_;
                        self->hot_folder_last_output_ = result.output;
                        if (!result.preview.isNull()) {
                            self->current_preview_ = result.preview;
                            self->preview_source_ = self->publishPreview(result.preview, result.before_ccm);
                            emit self->previewChanged();
                        }
                    }
                    if (result.generation == self->hot_folder_generation_)
                        self->setStatus(result.status);
                    if (result.generation == self->hot_folder_generation_ && !result.raw_warning.isEmpty())
                        emit self->rawQualityWarning(result.raw_warning);
                    emit self->hotFolderChanged();
                    self->startNextHotFolderBatch();
                },
                Qt::QueuedConnection);
        });
    worker->setObjectName("HotFolderWorker");
    worker->setStackSize(8 * 1024 * 1024);
    addWorker(worker, "HotFolder");
}

void TrichromeController::shutdown() {
    hot_folder_timer_.stop();
    hot_folder_enabled_ = false;
    ++hot_folder_generation_;
    cancelAndDrainWorkers(30000);
}

void TrichromeController::startBackgroundFrameProcessing() {
    const int complete_groups = static_cast<int>(files_.size()) / 3;
    resetPreviewReadiness(complete_groups);
    if (image_provider_) image_provider_->clearThumbnails();
    ++thumbnail_rev_;
    rebuildGroupModel();
    if (direct_dcp_import_) {
        setProcessProgress(false, 0, complete_groups);
        return;
    }
    if (complete_groups <= 0) {
        setProcessProgress(false, 0, 0);
        return;
    }
    for (int i = 0; i < complete_groups; ++i) {
        for (const auto& path : pathsForGroup(i)) {
            if (!PathExists(path)) {
                setStatus("Frame has missing sources");
                setProcessProgress(false, 0, complete_groups);
                return;
            }
        }
    }

    for (const QPointer<QThread>& worker : workers_) {
        if (worker && worker->objectName() == "ProcessImportedFramesWorker")
            worker->requestInterruption();
    }

    const int generation = ++process_generation_;
    const QString sensor_mode = sensor_mode_;
    const QString role_order = role_order_;
    auto groups = std::make_shared<std::vector<ProjectTrichromeGroup>>();
    groups->reserve(complete_groups);
    for (int i = 0; i < complete_groups; ++i) groups->push_back(projectGroupFor(i));
    const int logical_cpus = LogicalCpuCount();
    const uint64_t physical_memory = PhysicalMemoryBytes();
    const int cpu_bound = CpuBoundFrameConcurrency(logical_cpus);
    const int memory_bound = MemoryBoundFrameConcurrency(physical_memory);
    const int worker_count = BackgroundFrameConcurrency(complete_groups);
    auto next_group = std::make_shared<std::atomic<int>>(0);
    auto processed = std::make_shared<std::atomic<int>>(0);
    auto failed = std::make_shared<std::atomic<int>>(0);
    auto remaining_workers = std::make_shared<std::atomic<int>>(worker_count);
    // 值捕获校准状态供全部 lane worker 使用
    const bool ccm_on = ccm_active_;
    const CalibrationTransform ccm_mat{ccm_matrix_, ccm_context_, ccm_flat_, ccm_roots_};
    const std::string ccm_id = ccm_identity_;

    const DcpSettings dcp = DcpSettingsForPreview(dcp_settings_, dcp_preview_enabled_);
    const bool dcp_mode = export_format_ == "dng_dcp";
    ObsLog("command.accepted", {{"command", "ProcessImportedFrames"},
                                {"policy", "parallel_limited"},
                                {"generation", std::to_string(generation)},
                                {"groups", std::to_string(complete_groups)},
                                {"workers", std::to_string(worker_count)},
                                {"logical_cpus", std::to_string(logical_cpus)},
                                {"memory_gib", std::to_string(physical_memory / kGiB)},
                                {"cpu_bound", std::to_string(cpu_bound)},
                                {"memory_bound", std::to_string(memory_bound)}});
    setProcessProgress(true, 0, complete_groups);
    setStatus(QString("Processing 0/%1 frames").arg(complete_groups));

    QPointer<TrichromeController> self(this);
    for (int lane = 0; lane < worker_count; ++lane) {
        QThread* worker = QThread::create(
            [self, generation, groups, sensor_mode, role_order,
             ccm_on, ccm_mat, ccm_id, dcp, dcp_mode, next_group,
             processed, failed, remaining_workers, lane]() mutable {
                const int total = static_cast<int>(groups->size());
                ObsLog("task.started", {{"task", "ProcessImportedFrames"},
                                        {"generation", std::to_string(generation)},
                                        {"groups", std::to_string(total)},
                                        {"decode_mode", "preview"},
                                        {"lane", std::to_string(lane)}});

                while (!QThread::currentThread()->isInterruptionRequested()) {
                    const int group_index = next_group->fetch_add(1);
                    if (group_index >= total) break;

                    ComposeTaskResult task_result = ComposePreviewFrame(
                        generation, group_index, (*groups)[group_index],
                        sensor_mode, role_order,
                        ccm_on ? &ccm_mat : nullptr, ccm_id, dcp_mode ? &dcp : nullptr);
                    const int processed_count = processed->fetch_add(1) + 1;
                    if (!task_result.ok) failed->fetch_add(1);

                    if (!self) return;
                    QMetaObject::invokeMethod(
                        self,
                        [self, task_result = std::move(task_result), processed_count, total,
                         lane]() mutable {
                            if (!self) return;
                            if (task_result.generation != self->process_generation_) {
                                ObsLog("task.stale_drop",
                                       {{"task", "ProcessImportedFrames"},
                                        {"generation", std::to_string(task_result.generation)},
                                        {"group", std::to_string(task_result.group_index)}});
                                return;
                            }
                            if (task_result.ok &&
                                task_result.group_index == self->active_group_) {
                                self->preview_source_ =
                                    self->publishPreview(task_result.image, task_result.before_ccm);
                                self->current_preview_ = task_result.image;
                                emit self->previewChanged();
                                ObsLog("display.preview",
                                       {{"event", "publish"},
                                        {"generation", std::to_string(task_result.generation)},
                                        {"group", std::to_string(task_result.group_index)},
                                        {"source", "background_cache"}});
                            }
                            self->markPreviewReady(task_result.group_index, task_result.ok);
                            if (task_result.ok) {
                                self->publishGroupThumbnail(task_result.group_index,
                                                            task_result.image);
                            }
                            if (task_result.ok) {
                                self->setProcessProgress(true, processed_count, total);
                                self->setStatus(QString("Processed %1/%2 frames")
                                                    .arg(processed_count)
                                                    .arg(total));
                            } else {
                                self->setProcessProgress(true, processed_count, total);
                                self->setStatus(QString("Frame %1: %2")
                                                    .arg(task_result.group_index + 1)
                                                    .arg(task_result.status));
                            }
                            ObsLog("task.progress",
                                   {{"task", "ProcessImportedFrames"},
                                    {"generation", std::to_string(task_result.generation)},
                                    {"group", std::to_string(task_result.group_index)},
                                    {"processed", std::to_string(processed_count)},
                                    {"total", std::to_string(total)},
                                    {"result", task_result.ok ? "ok" : "fail"},
                                    {"cache", task_result.cache_hit ? "hit" : "miss"},
                                    {"lane", std::to_string(lane)}});
                        },
                        Qt::QueuedConnection);
                }

                const int remaining = remaining_workers->fetch_sub(1) - 1;
                if (remaining != 0 || !self) return;
                const int processed_count = processed->load();
                const bool all_ok = failed->load() == 0 && processed_count == total;
                QMetaObject::invokeMethod(
                    self,
                    [self, generation, processed_count, total, all_ok]() {
                        if (!self) return;
                        if (generation != self->process_generation_) {
                            ObsLog("task.stale_drop",
                                   {{"task", "ProcessImportedFrames"},
                                    {"generation", std::to_string(generation)}});
                            return;
                        }
                        if (all_ok) {
                            self->setProcessProgress(false, total, total);
                            self->setStatus(QString("Processed %1 frames").arg(total));
                        } else {
                            self->setProcessProgress(false, processed_count, total);
                        }
                        ObsLog("task.finished", {{"task", "ProcessImportedFrames"},
                                                 {"generation", std::to_string(generation)},
                                                 {"result", all_ok ? "ok" : "fail"},
                                                 {"processed", std::to_string(processed_count)},
                                                 {"total", std::to_string(total)}});
                    },
                    Qt::QueuedConnection);
            });
        worker->setObjectName("ProcessImportedFramesWorker");
        worker->setStackSize(8 * 1024 * 1024);
        addWorker(worker, "ProcessImportedFrames");
    }
}

void TrichromeController::regroup() {
    ++compose_generation_;
    ++process_generation_;
    if (sort_mode_ == "filename") {
        std::sort(files_.begin(), files_.end(), [](const SourceFile& a, const SourceFile& b) {
            return QString::compare(QStringFromPath(a.path.filename()),
                                    QStringFromPath(b.path.filename()),
                                    Qt::CaseSensitive) < 0;
        });
    } else {
        std::sort(files_.begin(), files_.end(), [](const SourceFile& a, const SourceFile& b) {
            return a.selection_index < b.selection_index;
        });
    }
    const int complete_groups = static_cast<int>(files_.size()) / 3;
    if (complete_groups == 0) {
        active_group_ = -1;
        preview_source_.clear();
        current_preview_ = QImage();
        if (image_provider_) image_provider_->clearPreview();
    } else if (active_group_ < 0 || active_group_ >= complete_groups) {
        active_group_ = 0;
    }
    rebuildGroupModel();
    emit activeGroupChanged();
    emit previewChanged();
    setStatus(QString("%1 photos · %2 complete frames")
                  .arg(files_.size())
                  .arg(complete_groups));
    startBackgroundFrameProcessing();
}

void TrichromeController::rebuildGroupModel() {
    groups_model_.clear();
    const int group_count = static_cast<int>((files_.size() + 2) / 3);
    for (int group = 0; group < group_count; ++group) {
        QVariantMap item;
        item["index"] = group;
        const bool has_three = group * 3 + 2 < static_cast<int>(files_.size());
        item["complete"] = has_three;
        item["title"] = QString("Frame %1").arg(group + 1);
        const bool thumbnail_ready =
            group < static_cast<int>(preview_ready_groups_.size()) &&
            preview_ready_groups_[group];
        item["thumbnailSource"] = thumbnail_ready
            ? QString("image://trichrome/thumbnail/%1?rev=%2")
                  .arg(group).arg(thumbnail_rev_)
            : QString();
        QVariantList sources;
        for (int offset = 0; offset < 3 && group * 3 + offset < static_cast<int>(files_.size()); ++offset) {
            const int source_index = group * 3 + offset;
            QVariantMap source;
            source["role"] = RoleName(role_order_[offset]);
            source["roleShort"] = QString(role_order_[offset]);
            source["name"] = BaseName(files_[source_index].path);
            source["path"] = PathString(files_[source_index].path);
            source["sourceIndex"] = source_index;
            sources.push_back(source);
        }
        item["sources"] = sources;
        groups_model_.push_back(item);
    }
    emit groupsChanged();
}

ProjectTrichromeGroup TrichromeController::projectGroupFor(int group_index) const {
    ProjectTrichromeGroup group;
    group.mode = "trichrome_rgb";
    group.sensor_type = sensor_mode_.toStdString();
    group.strict_order = "RGB";
    group.validation_status = "valid";
    group.group_index = group_index;
    group.group_size = 3;
    group.logical_frame_index = group_index;
    group.artifact_path = QString("frame_%1.npy")
        .arg(group_index, 4, 10, QLatin1Char('0')).toStdString();
    group.artifact_format = "rgb16_npy";
    group.alignment_policy = "identity";
    group.alignment_applied = false;
    for (int offset = 0; offset < 3; ++offset) {
        const QChar role = role_order_[offset];
        ProjectTrichromeSource source;
        source.role = RoleName(role).toStdString();
        source.path = QStringFromPath(files_[group_index * 3 + offset].path)
            .toUtf8()
            .toStdString();
        group.sources.push_back(std::move(source));
    }
    return group;
}

std::vector<std::filesystem::path> TrichromeController::pathsForGroup(int group_index) const {
    std::vector<std::filesystem::path> paths;
    if (group_index < 0 || group_index * 3 + 2 >= static_cast<int>(files_.size()))
        return paths;
    paths.reserve(3);
    for (int offset = 0; offset < 3; ++offset)
        paths.push_back(files_[group_index * 3 + offset].path);
    return paths;
}

QString TrichromeController::fileFilter() const {
    return QString::fromStdString(SupportedImagesFileFilter());
}

QString TrichromeController::publishPreview(const QImage& image, const QImage& before) {
    before_ccm_source_.clear();
    if (image.isNull()) return {};
    ++preview_rev_;
    if (!before.isNull() && before.size()==image.size())
        before_ccm_source_ = QString("image://trichrome/before?rev=%1").arg(preview_rev_);
    if (image_provider_) image_provider_->setPreview(image, before);
    return QString("image://trichrome/preview?rev=%1").arg(preview_rev_);
}

void TrichromeController::publishGroupThumbnail(int group_index,
                                                const QImage& image) {
    if (group_index < 0 || image.isNull() ||
        group_index >= groups_model_.size()) return;
    if (image_provider_) image_provider_->setThumbnail(group_index, image);
    QVariantMap item = groups_model_[group_index].toMap();
    item["thumbnailSource"] =
        QString("image://trichrome/thumbnail/%1?rev=%2")
            .arg(group_index).arg(++thumbnail_rev_);
    groups_model_[group_index] = item;
    emit groupsChanged();
}

}  // namespace softloaf::trichrome::desktop
