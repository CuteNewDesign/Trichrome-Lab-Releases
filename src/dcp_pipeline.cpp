#include "dcp_pipeline.hpp"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>
#include <chrono>
#include <QCoreApplication>
#include <QDateTime>
#include <QColorSpace>
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QStandardPaths>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QSaveFile>
#include <QRegularExpression>
#include <QThread>
#include <opencv2/imgproc.hpp>
#include "softloaf_trichrome/color_management.hpp"
#include "softloaf_trichrome/trichrome_color_pipeline.hpp"
#include "dng_abort_sniffer.h"
#include "dng_area_task.h"
#include "dng_tile_iterator.h"
#include "dng_simple_image.h"
#include "dng_memory.h"
#include "obs_log.hpp"
#include "dng_camera_profile.h"
#include "dng_color_space.h"
#include "dng_exceptions.h"
#include "dng_exif.h"
#include "dng_host.h"
#include "dng_image.h"
#include "dng_image_writer.h"
#include "dng_info.h"
#include "dng_negative.h"
#include "dng_orientation.h"
#include "dng_pixel_buffer.h"
#include "dng_preview.h"
#include "dng_render.h"
#include "dng_stream.h"
#include "dng_tag_values.h"
#include "dng_tag_types.h"

namespace softloaf::trichrome::desktop {
QString DcpPerformanceLogPath() {
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)
        + QStringLiteral("/logs/dcp-export.log");
}

void RecordDcpTiming(const char* phase, qint64 milliseconds) noexcept {
    try {
        static std::mutex log_mutex;
        std::lock_guard<std::mutex> guard(log_mutex);
        const QString path = DcpPerformanceLogPath();
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile file(path);
        // Diagnostic data is optional, contains no source paths or serials,
        // and cannot grow indefinitely. Keep one previous generated log.
        if (file.size() > 2 * 1024 * 1024) {
            QFile::remove(path + ".previous");
            file.rename(path + ".previous");
            file.setFileName(path);
        }
        if (!file.open(QIODevice::WriteOnly | QIODevice::Append)) return;
        const QString phaseName = QString::fromLatin1(phase);
        const QJsonObject record{{"time", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
            {"phase", phaseName}, {phaseName.endsWith("_count") ? "count" : "ms", double(milliseconds)}};
        file.write(QJsonDocument(record).toJson(QJsonDocument::Compact) + '\n');
    } catch (...) {} // Logging must never turn a successful export into a failure.
}

namespace {
// Serialise SDK work, including lazy caches. Qt compose lanes can remain parallel.
std::mutex sdk_mutex;
class Abort : public dng_abort_sniffer {
    QThread* owner_ = QThread::currentThread();
public:
    void Sniff() override {
        if (owner_->isInterruptionRequested()) ThrowUserCanceled();
    }
};

uint32 WorkerCount() {
    return uint32(std::clamp(QThread::idealThreadCount(), 1, 8));
}

// All children join before errors propagate or SDK task buffers are released.
template<class Function> void RunWorkers(uint32 count, Function work) {
    std::vector<std::exception_ptr> errors(count);
    std::vector<std::thread> children;
    children.reserve(count - 1);
    auto run = [&](uint32 index) {
        try { work(index); } catch (...) { errors[index] = std::current_exception(); }
    };
    try {
        for (uint32 i=1;i<count;++i) children.emplace_back(run,i);
        run(0);
    } catch (...) {
        for (auto& child : children) if (child.joinable()) child.join();
        throw;
    }
    for (auto& child : children) child.join();
    for (const auto& error : errors) if (error) std::rethrow_exception(error);
}

class ParallelHost : public dng_host {
public:
    explicit ParallelHost(dng_abort_sniffer* abort) : dng_host(nullptr,abort) {}
    uint32 PerformAreaTaskThreads() override { return WorkerCount(); }
    void PerformAreaTask(dng_area_task& task, const dng_rect& area,
                         dng_area_task_progress* progress = nullptr) override {
        const auto tileSize = task.FindTileSize(area);
        dng_tile_iterator iterator(tileSize,area);
        std::vector<dng_rect> tiles;
        dng_rect tile;
        while (iterator.GetOneTile(tile)) tiles.push_back(tile);
        const uint64 minArea = std::max<uint32>(task.MinTaskArea(),1);
        const uint64 useful = std::max<uint64>(1,uint64(area.W()) * area.H() / minArea);
        const uint32 count = uint32(std::min<uint64>({WorkerCount(),task.MaxThreads(),
            std::max<size_t>(1,tiles.size()),useful}));
        if (count <= 1 || progress) {
            // Preserve the progress callback's existing single-thread contract.
            dng_host::PerformAreaTask(task,area,progress);
            return;
        }
        task.Start(count,area,tileSize,&Allocator(),Sniffer());
        try {
            RunWorkers(count,[&](uint32 index) {
                for (size_t i=index;i<tiles.size();i+=count)
                    task.ProcessOnThread(index,tiles[i],tileSize,Sniffer(),nullptr);
            });
        } catch (...) { task.Finish(count); throw; }
        task.Finish(count);
    }
};

class Phase {
    const char* name_;
    std::chrono::steady_clock::time_point start_ = std::chrono::steady_clock::now();
public:
    explicit Phase(const char* name) : name_(name) {}
    ~Phase() noexcept { try {
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now()-start_).count();
        ObsLog("dcp.export.phase", {{"phase",name_},{"duration_ms",std::to_string(ms)}});
        RecordDcpTiming(name_, ms);
    } catch (...) {} }
};
// Unicode paths and transactional output. Never truncate an existing destination.
class QtDngStream : public dng_stream {
    QFileDevice& file_;
public:
    explicit QtDngStream(QFileDevice& file, dng_abort_sniffer* abort)
        : dng_stream(abort,1024*1024), file_(file) {}
protected:
    uint64 DoGetLength() override { return uint64(file_.size()); }
    void DoRead(void* data, uint32 count, uint64 offset) override {
        if (offset > uint64(INT64_MAX) || !file_.seek(qint64(offset)) ||
            file_.read(static_cast<char*>(data), count) != count) ThrowReadFile();
    }
    void DoWrite(const void* data, uint32 count, uint64 offset) override {
        if (offset > uint64(INT64_MAX) || !file_.seek(qint64(offset)) ||
            file_.write(static_cast<const char*>(data), count) != count) ThrowWriteFile();
    }
    void DoSetLength(uint64 length) override {
        if (length > uint64(INT64_MAX) || !file_.resize(qint64(length))) ThrowWriteFile();
    }
};

constexpr int kMaxDcpBytes = 32 * 1024 * 1024;

AutoPtr<dng_camera_profile> ParseProfile(const QByteArray& data) {
    if (data.isEmpty() || data.size() > kMaxDcpBytes)
        throw std::runtime_error("Empty DCP or file exceeds 32 MB / DCP 为空或超过 32 MB");
    AutoPtr<dng_camera_profile> profile(new dng_camera_profile);
    dng_stream stream(data.constData(), uint32(data.size()));
    if (!profile->ParseExtended(stream) || !profile->IsValid(3))
        throw std::runtime_error("Invalid RGB DCP profile / 无效或不支持的 RGB DCP 文件");
    profile->SetWasReadFromDisk();
    return AutoPtr<dng_camera_profile>(profile.Release());
}

QString TrichromeIdentity(const QString& model, bool* legacy = nullptr) {
    static const QRegularExpression oldName("^Trichrome Lab RGB DCP v1 ([0-9a-f]{20})$");
    static const QRegularExpression newName("^.+ \\[Trichrome RGB v1 ([0-9a-f]{20})\\]$");
    const auto oldMatch = oldName.match(model);
    if (legacy) *legacy = oldMatch.hasMatch();
    if (oldMatch.hasMatch()) return oldMatch.captured(1);
    const auto newMatch = newName.match(model);
    return newMatch.hasMatch() ? newMatch.captured(1) : QString();
}

void RequireSystemMatch(const QString& expected, const QString& model) {
    if (expected.isEmpty())
        throw std::runtime_error("DCP has no camera-model restriction; re-export it from the matching Trichrome target in Lumariver");
    if (!DcpCameraModelsCompatible(expected, model))
        throw std::runtime_error(QString("DCP system mismatch / DCP 与拍摄系统不匹配 [%1] ≠ [%2]")
            .arg(expected, model).toStdString());
}

void CheckRestriction(dng_camera_profile& profile, const QString& model) {
    const QString expected = QString::fromUtf8(profile.UniqueCameraModelRestriction().Get());
    RequireSystemMatch(expected, model);
    // Rewrite only the in-memory profile copy. A DNG's embedded profile must
    // exactly match that DNG; never modify the user's source .dcp file.
    if (expected != model) profile.SetUniqueCameraModelRestriction(model.toUtf8().constData());
}

dng_pixel_buffer Buffer(void* data, int width, int height, uint32 type, int bytes, int rowStep) {
    dng_pixel_buffer b;
    b.fArea = dng_rect(height, width);
    b.fPlane = 0; b.fPlanes = 3;
    b.fRowStep = rowStep; b.fColStep = 3; b.fPlaneStep = 1;
    b.fPixelType = type; b.fPixelSize = bytes; b.fData = data;
    return b;
}

// With a full-frame crop and no resampling dng_render requests one output
// image. Back it with OpenCV storage to avoid a third full-size RGB copy.
class LinearRenderHost final : public ParallelHost {
public:
    explicit LinearRenderHost(Abort* abort) : ParallelHost(abort) {}
    cv::Mat pixels;
    dng_image* Make_dng_image(const dng_rect& bounds, uint32 planes, uint32 type) override {
        if (!pixels.empty() || bounds.t || bounds.l || planes != 3 || type != ttFloat ||
            bounds.W() > INT32_MAX / 3 || bounds.H() > INT32_MAX)
            throw std::runtime_error("Unexpected DCP render layout");
        pixels.create(int(bounds.H()), int(bounds.W()), CV_32FC3);
        auto buffer = Buffer(pixels.data, pixels.cols, pixels.rows, ttFloat, sizeof(float), int(pixels.step1()));
        return new dng_simple_image(buffer, Allocator());
    }
};

void RequireCompositeIdentity(const CompositeMetadata& metadata) {
    const auto sources = QJsonDocument::fromJson(QByteArray::fromStdString(metadata.provenance_json))
        .object().value("sources").toArray();
    if (metadata.system_identity.empty() || sources.size() != 3)
        throw std::runtime_error("DCP requires three RAW captures / 三拍 DCP 缺少原片信息");
    for (const auto& source : sources)
        if (!source.toObject().value("available").toBool() || source.toObject().value("model").toString().isEmpty())
            throw std::runtime_error("Cannot identify all three source cameras / 无法识别三张原片的机型");
}

QString MatchedModel(const CompositeMetadata& metadata, const DcpSettings& settings,
                     const QString& restricted, bool tri) {
    if (!settings.error.isEmpty()) throw std::runtime_error(settings.error.toStdString());
    if (tri) {
        RequireCompositeIdentity(metadata);
        const auto model = DcpCameraModel(metadata, settings);
        RequireSystemMatch(restricted, model);
        return model;
    }
    // Only match conventional camera profiles for a single exposure. LibRaw
    // sometimes drops the maker prefix from Model, so compare both exact forms.
    const auto& capture = metadata.representative;
    const auto model = QString::fromStdString(capture.model).simplified();
    const auto make = QString::fromStdString(capture.make).simplified();
    if (!capture.available || model.isEmpty())
        throw std::runtime_error("Cannot identify the camera / 无法识别相机型号");
    const auto match = restricted.simplified();
    const auto full = (make + " " + model).simplified();
    if (!TrichromeIdentity(match).isEmpty() ||
        (match.compare(model, Qt::CaseInsensitive) && match.compare(full, Qt::CaseInsensitive)))
        throw std::runtime_error(QString("DCP camera mismatch / DCP 与机型不匹配 [%1] ≠ [%2]")
            .arg(restricted, model).toStdString());
    return restricted;
}

AutoPtr<dng_negative> CameraNegative(dng_host& host, const ImageBuf& native,
                                    const QString& model, const DcpSettings& settings) {
    for (double value : settings.neutral)
        if (!std::isfinite(value) || value <= 0 || value > 1)
            throw std::runtime_error("Invalid DCP neutral values; use positive normalized R,G,B in (0,1]");
    if (native.empty() || native.data.type() != CV_32FC3 ||
        native.state != ColorState::kTrichromeNativeLinear ||
        native.color_space != kTrichromeNativeSpace)
        throw std::runtime_error("DCP requires pre-CCM native linear RGB");
    AutoPtr<dng_negative> negative(host.Make_dng_negative());
    negative->SetModelName(model.toUtf8().constData());
    negative->SetRGB();
    negative->SetBaseOrientation(dng_orientation::Normal());
    negative->SetActiveArea(dng_rect(native.height(), native.width()));
    negative->SetDefaultCropOrigin(0u, 0u);
    negative->SetDefaultCropSize(uint32(native.width()), uint32(native.height()));
    negative->SetDefaultScale(dng_urational(1,1), dng_urational(1,1));
    negative->SetBlackLevel(0);
    negative->SetWhiteLevel(65535);
    negative->SetCameraNeutral(dng_vector_3(settings.neutral[0], settings.neutral[1], settings.neutral[2]));
    negative->SetAnalogBalance(dng_vector_3(1.0, 1.0, 1.0));
    negative->SetBaselineExposure(0);
    return AutoPtr<dng_negative>(negative.Release());
}

AutoPtr<dng_negative> MakeNegative(dng_host& host, const ImageBuf& native,
                                  const CompositeMetadata& metadata,
                                  const DcpSettings& settings) {
    if (!settings.error.isEmpty()) throw std::runtime_error(settings.error.toStdString());
    RequireCompositeIdentity(metadata);
    const QString model = DcpCameraModel(metadata, settings);
    auto negative = CameraNegative(host, native, model, settings);
    auto* exif = negative->GetExif();
    const auto& capture = metadata.representative;
    // Descriptive EXIF and display name are separate from the frozen DCP identity.
    exif->fMake.Set(capture.make.c_str());
    exif->fModel.Set(capture.model.c_str());
    negative->SetLocalName((capture.make + " " + capture.model + " (Trichrome RGB)").c_str());
    exif->fSoftware.Set((QStringLiteral("Trichrome Lab ") + QCoreApplication::applicationVersion()).toUtf8().constData());
    exif->fImageDescription.Clear();
    exif->fCameraSerialNumber.Set(capture.body_serial.c_str());
    exif->fLensMake.Set(capture.lens_make.c_str());
    exif->fLensName.Set(capture.lens_model.c_str());
    exif->fLensSerialNumber.Set(capture.lens_serial.c_str());
    exif->fLensNameWasReadFromExif = !capture.lens_model.empty();
    if (capture.focal_length > 0 && capture.focal_length < 100000)
        exif->fFocalLength = dng_urational(uint32(std::llround(capture.focal_length*10000)),10000);
    const auto date = QDateTime::fromString(QString::fromStdString(capture.date_time_original),
                                          "yyyy:MM:dd HH:mm:ss");
    if (date.isValid()) {
        const dng_date_time dt(date.date().year(),date.date().month(),date.date().day(),
                               date.time().hour(),date.time().minute(),date.time().second());
        exif->fDateTimeOriginal.SetDateTime(dt);
        exif->fDateTimeDigitized.SetDateTime(dt);
        exif->fDateTime.SetDateTime(dt);
    }
    // DNG private payload uses an application prefix, never a visible description.
    const QByteArray privateData = QByteArray("TrichromeLab",13) +
        QJsonDocument(QJsonObject{{"schema",1},{"setup",settings.system},
          {"source_captures",QJsonDocument::fromJson(QByteArray::fromStdString(metadata.provenance_json)).object()}})
          .toJson(QJsonDocument::Compact);
    AutoPtr<dng_memory_block> privateBlock(host.Allocate(uint32(privateData.size())));
    memcpy(privateBlock->Buffer(),privateData.constData(),size_t(privateData.size()));
    negative->SetPrivateData(privateBlock);
    if (capture.shutter > 0 && capture.shutter < 4000)
        exif->fExposureTime = dng_urational(uint32(std::llround(capture.shutter*1000000)),1000000);
    if (capture.aperture > 0 && capture.aperture < 1000)
        exif->fFNumber = dng_urational(uint32(std::llround(capture.aperture*10000)),10000);
    exif->fISOSpeedRatings[0] = capture.iso;

    AutoPtr<dng_camera_profile> profile;
    if (settings.active()) {
        auto parsed = ParseProfile(settings.profile);
        profile.Reset(parsed.Release());
        CheckRestriction(*profile, model);
        if (!profile->IsLegalToEmbed())
            throw std::runtime_error("This DCP does not permit embedding; export an embeddable profile in Lumariver");
    } else {
        profile.Reset(new dng_camera_profile);
        profile->SetName("Trichrome Standard");
        profile->SetCalibrationIlluminant1(lsD65);
        const auto cm = color::Invert(LegacySrgbAssumptionCalibration().native_to_xyz_d65);
        dng_matrix_3by3 matrix;
        for (int r=0;r<3;++r) for (int c=0;c<3;++c) matrix[r][c] = cm[r*3+c];
        profile->SetColorMatrix1(matrix);
        profile->SetUniqueCameraModelRestriction(model.toUtf8().constData());
        profile->SetEmbedPolicy(pepAllowCopying);
    }
    negative->AddProfile(profile);
    AutoPtr<dng_image> raw(new dng_simple_image(dng_rect(native.height(),native.width()),3,ttShort,host.Allocator()));
    dng_pixel_buffer destination;
    static_cast<dng_simple_image&>(*raw).GetPixelBuffer(destination);
    {
        Phase phase("validate_quantize");
        const uint32 count = native.height() >= 256 ? WorkerCount() : 1;
        RunWorkers(count,[&](uint32 index) {
            for (int y=int(index);y<native.height();y+=int(count)) {
                dng_abort_sniffer::SniffForAbort(host.Sniffer());
                const auto* src=native.data.ptr<cv::Vec3f>(y);
                uint16* out[3];
                for (int c=0;c<3;++c) out[c]=static_cast<uint16*>(destination.DirtyPixel(y,0,c));
                for (int x=0;x<native.width();++x) for (int c=0;c<3;++c) {
                    const double v=src[x][c];
                    if (!std::isfinite(v) || v < -1e-6 || v > 1.000001)
                        throw std::runtime_error("DCP input outside 0..1 or non-finite; export refused instead of silently clipping calibration data");
                    // Same half-up result as lround for nonnegative samples.
                    out[c][size_t(x)*destination.fColStep]=uint16(std::clamp(v,0.0,1.0)*65535.0+0.5);
                }
            }
        });
    }
    negative->SetStage1Image(raw);
    return AutoPtr<dng_negative>(negative.Release());
}

AutoPtr<dng_image> Render(dng_host& host, dng_negative& negative, uint32 edge) {
    if (negative.Stage1Image()) negative.BuildStage2Image(host);
    if (negative.Stage2Image()) negative.BuildStage3Image(host);
    dng_render render(host, negative);
    render.SetFinalSpace(dng_space_sRGB::Get());
    render.SetFinalPixelType(ttByte);
    render.SetMaximumSize(edge);
    if (negative.ProfileCount()) render.SetCameraProfileID(negative.ProfileByIndex(0).ProfileID());
    return AutoPtr<dng_image>(render.Render());
}

QImage ToQImage(const dng_image& image) {
    QImage out(image.Width(),image.Height(),QImage::Format_RGB888);
    auto b = Buffer(out.bits(),out.width(),out.height(),ttByte,1,out.bytesPerLine());
    b.fArea = image.Bounds();
    image.Get(b);
    out.setColorSpace(QColorSpace::SRgb);
    return out;
}
QString ErrorMessage(const dng_exception& e) {
    return QString("Adobe DNG SDK error %1").arg(e.ErrorCode());
}
}

QString DcpCameraModel(const CompositeMetadata& metadata, const DcpSettings& settings) {
    // Excludes filenames, timestamps, selected DCP and individual exposure values.
    // The user system key separates light/filter presets with different responses.
    const auto id = QCryptographicHash::hash(
        QByteArray::fromStdString(metadata.system_identity) + '|' + settings.system.toUtf8(),
        QCryptographicHash::Sha256).toHex().left(20);
    QString camera = QString::fromStdString(metadata.representative.model).simplified();
    const QString make = QString::fromStdString(metadata.representative.make).simplified();
    if (!make.isEmpty() && !camera.startsWith(make, Qt::CaseInsensitive))
        camera = (make + " " + camera).trimmed();
    if (camera.isEmpty()) camera = "Unknown camera";
    return camera + " [Trichrome RGB v1 " + QString::fromLatin1(id) + "]";
}

bool DcpCameraModelsCompatible(const QString& profile_model, const QString& image_model) {
    if (profile_model.isEmpty() || image_model.isEmpty()) return false;
    if (profile_model == image_model) return true;
    bool profile_legacy = false, image_legacy = false;
    const QString profile_id = TrichromeIdentity(profile_model, &profile_legacy);
    const QString image_id = TrichromeIdentity(image_model, &image_legacy);
    // Only the documented old/new rename is an alias. Do not relax validation
    // to camera make/model alone, or accept unrelated model strings.
    return profile_legacy != image_legacy && !profile_id.isEmpty() && profile_id == image_id;
}

bool ParseDcpSettings(const QByteArray& bytes, DcpSettings* settings, QString* error) {
    try {
        if (!settings) throw std::invalid_argument("Missing DCP settings");
        std::lock_guard<std::mutex> lock(sdk_mutex);
        auto p = ParseProfile(bytes);
        if (p->UniqueCameraModelRestriction().IsEmpty())
            throw std::runtime_error("DCP must identify its camera / DCP 缺少相机型号限制");
        settings->profile = bytes;
        settings->name = QString::fromUtf8(p->Name().Get());
        settings->restriction = QString::fromUtf8(p->UniqueCameraModelRestriction().Get());
        settings->embeddable = p->IsLegalToEmbed();
        settings->fingerprint = QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex());
        settings->error.clear();
        if (error) error->clear();
        return true;
    } catch (const dng_exception& e) { if(error)*error=ErrorMessage(e); }
      catch (const std::exception& e) { if(error)*error=QString::fromUtf8(e.what()); }
    return false;
}

bool ReadDcpSettings(const QString& path, DcpSettings* settings, QString* error) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly) || f.size() <= 0 || f.size() > kMaxDcpBytes) {
        if (error) *error = "Cannot read DCP, or file exceeds 32 MB / DCP 不可读或超过 32 MB";
        return false;
    }
    const auto bytes = f.read(kMaxDcpBytes + 1);
    if (bytes.size() != f.size() || f.error() != QFileDevice::NoError) {
        if (error) *error = "Incomplete DCP read / DCP 读取不完整";
        return false;
    }
    return ParseDcpSettings(bytes, settings, error);
}

bool DcpMatchesCapture(const CompositeMetadata& metadata, const DcpSettings& settings,
                       bool tri, QString* error) {
    try {
        MatchedModel(metadata, settings, settings.restriction, tri);
        if (error) error->clear();
        return true;
    } catch (const std::exception& e) { if(error)*error=QString::fromUtf8(e.what()); }
    return false;
}

ImageBuf ConvertDcpToLinearRec2020(const ImageBuf& native, const CompositeMetadata& metadata,
                                   const DcpSettings& settings, bool tri, QString* error) {
    try {
        std::lock_guard<std::mutex> lock(sdk_mutex);
        auto profile = ParseProfile(settings.profile);
        // Check the snapshot itself, even when the UI already checked its labels.
        const auto restriction = QString::fromUtf8(profile->UniqueCameraModelRestriction().Get());
        const auto model = MatchedModel(metadata, settings, restriction, tri);
        if (restriction != model) profile->SetUniqueCameraModelRestriction(model.toUtf8().constData());
        Abort abort;
        LinearRenderHost host(&abort);
        auto negative = CameraNegative(host, native, model, settings);
        negative->AddProfile(profile);

        // The supplied pixels have already been demosaiced, black-subtracted
        // and normalized. Bypass stage 1/2 and all integer quantization.
        if (native.data.step1() > INT32_MAX || !cv::checkRange(native.data))
            throw std::runtime_error("Invalid DCP input pixels / DCP 输入像素无效");
        auto src = Buffer(native.data.data, native.width(), native.height(),
                          ttFloat, sizeof(float), int(native.data.step1()));
        src.fDirty = false;
        AutoPtr<dng_image> stage(new dng_simple_image(src, host.Allocator()));
        negative->SetStage3Image(stage);
        dng_render render(host, *negative);
        render.SetCameraProfileID(negative->ProfileByIndex(0).ProfileID());
        // Keep the SDK's profile-specified LUTs and tone curve, but don't add
        // its default ACR contrast curve or shadow clipping to a linear DCP.
        render.SetShadows(0.0);
        render.SetToneCurve(dng_1d_identity::Get());
        render.SetFinalSpace(dng_space_Rec2020_Linear::Get());
        render.SetFinalPixelType(ttFloat);
        AutoPtr<dng_image> rendered(render.Render());
        if (!rendered.Get() || host.pixels.size() != native.data.size() || !cv::checkRange(host.pixels))
            throw std::runtime_error("Invalid DCP output / DCP 转换结果无效");
        ImageBuf out = native;
        out.data = host.pixels;
        out.state = ColorState::kWorkingLinear;
        out.color_space = kTrichromeWorkingSpace;
        if (error) error->clear();
        return out;
    } catch (const dng_exception& e) { if(error)*error=ErrorMessage(e); }
      catch (const std::exception& e) { if(error)*error=QString::fromUtf8(e.what()); }
    return {};
}

bool WriteDcpDng(const ImageBuf& native, const QString& path,
                 const CompositeMetadata& metadata, const DcpSettings& settings,
                 QString* error, QImage* preview_out) {
    if (preview_out) *preview_out = QImage();
    try {
        Phase total(settings.uncompressed ? "sdk_total_uncompressed" : "sdk_total_lossless");
        std::unique_lock<std::mutex> lock(sdk_mutex,std::defer_lock);
        { Phase wait("wait_sdk"); lock.lock(); }
        Abort abort;
        ParallelHost host(&abort);
        host.SetSaveDNGVersion(dngVersion_1_4_0_0);
        auto negative = MakeNegative(host,native,metadata,settings);
        const auto previewStart = std::chrono::steady_clock::now();
        // Render a separate reduced native image. Full-resolution RAW is never
        // replaced by the display rendition or passed through a profile transform.
        ImageBuf reduced = native;
        reduced.data = cv::Mat();
        const double scale=std::min(1.0,1600.0/std::max(native.width(),native.height()));
        cv::resize(native.data,reduced.data,cv::Size(std::max(1,int(native.width()*scale)),
            std::max(1,int(native.height()*scale))),0,0,cv::INTER_AREA);
        ParallelHost previewHost(&abort);
        auto previewNegative=MakeNegative(previewHost,reduced,metadata,settings);
        auto rendered=Render(previewHost,*previewNegative,1600);
        auto thumbnailImage=Render(previewHost,*previewNegative,256);
        dng_preview_list previews;
        AutoPtr<dng_preview> thumbnail(new dng_image_preview);
        thumbnail->fInfo.fColorSpace=previewColorSpace_sRGB;
        thumbnail->fInfo.fApplicationName.Set("Trichrome Lab");
        thumbnail->SetImage(host,thumbnailImage);
        previews.Append(thumbnail);
        AutoPtr<dng_preview> preview(new dng_jpeg_preview);
        preview->fInfo.fColorSpace=previewColorSpace_sRGB;
        preview->fInfo.fApplicationName.Set("Trichrome Lab");
        dng_image_writer writer;
        writer.EncodeJPEGPreview(host,*rendered,static_cast<dng_jpeg_preview&>(*preview),8);
        previews.Append(preview);
        RecordDcpTiming("sdk_preview", std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - previewStart).count());
        negative->SynchronizeMetadata();
        QSaveFile output(path);
        output.setDirectWriteFallback(false);
        if(!output.open(QIODevice::WriteOnly)) throw std::runtime_error("Cannot open output DNG");
        {
            Phase phase("write_container");
            QtDngStream stream(output,&abort);
            writer.WriteDNG(host,stream,*negative,&previews,dngVersion_1_4_0_0,settings.uncompressed,false);
            stream.Flush();
        }
        {
            Phase phase("commit");
            if(!output.commit()) throw std::runtime_error("Cannot commit output DNG");
        }
        // Optional UI rendition cannot make an already committed file fail.
        if (preview_out) { try { *preview_out = ToQImage(*rendered); } catch (...) {} }
        if(error)*error="ok";
        return true;
    } catch (const dng_exception& e) { if(error)*error=ErrorMessage(e); }
      catch (const std::exception& e) { if(error)*error=QString::fromUtf8(e.what()); }
    return false;
}

QImage RenderDcpPreview(const ImageBuf& native, const CompositeMetadata& metadata,
                        const DcpSettings& settings, QString* error) {
    try {
        std::lock_guard<std::mutex> lock(sdk_mutex);
        Abort abort;
        ParallelHost host(&abort);
        auto negative=MakeNegative(host,native,metadata,settings);
        auto rendered=Render(host,*negative,1600);
        return ToQImage(*rendered);
    } catch (const dng_exception& e) { if(error)*error=ErrorMessage(e); }
      catch (const std::exception& e) { if(error)*error=QString::fromUtf8(e.what()); }
    return {};
}

QImage RenderExistingDcpDng(const QString& path, const DcpSettings& settings, QString* error,
                          bool ignore_embedded_profile) {
    try {
        if (!settings.error.isEmpty()) throw std::runtime_error(settings.error.toStdString());
        std::lock_guard<std::mutex> lock(sdk_mutex);
        Abort abort;
        ParallelHost host(&abort);
        host.SetForPreview(true);
        host.SetPreferredSize(1600);
        QFile file(path);
        if(!file.open(QIODevice::ReadOnly)) throw std::runtime_error("Cannot read DNG");
        QtDngStream stream(file,&abort);
        dng_info info;
        info.Parse(host,stream); info.PostParse(host);
        if(!info.IsValidDNG()) throw std::runtime_error("Invalid DNG");
        AutoPtr<dng_negative> negative(host.Make_dng_negative());
        negative->Parse(host,stream,info); negative->PostParse(host,stream,info);
        const QString model=QString::fromUtf8(negative->ModelName().Get());
        if(TrichromeIdentity(model).isEmpty())
            throw std::runtime_error("Open a Trichrome DCP-compatible composite, not a camera Bayer DNG");
        if(settings.active()) {
            auto profile=ParseProfile(settings.profile);
            CheckRestriction(*profile,model);
            negative->ClearProfiles();
            negative->AddProfile(profile);
        } else if (ignore_embedded_profile) {
            // Match MakeNegative's uncalibrated baseline. Removing a selected
            // profile must not silently fall back to that SAME embedded DCP.
            AutoPtr<dng_camera_profile> profile(new dng_camera_profile);
            profile->SetName("Trichrome Standard");
            profile->SetCalibrationIlluminant1(lsD65);
            const auto cm = color::Invert(LegacySrgbAssumptionCalibration().native_to_xyz_d65);
            dng_matrix_3by3 matrix;
            for (int r=0;r<3;++r) for (int c=0;c<3;++c) matrix[r][c]=cm[r*3+c];
            profile->SetColorMatrix1(matrix);
            profile->SetUniqueCameraModelRestriction(model.toUtf8().constData());
            negative->ClearProfiles();
            negative->AddProfile(profile);
        }
        negative->ReadStage1Image(host,stream,info);
        auto rendered=Render(host,*negative,1600);
        return ToQImage(*rendered);
    } catch (const dng_exception& e) { if(error)*error=ErrorMessage(e); }
      catch (const std::exception& e) { if(error)*error=QString::fromUtf8(e.what()); }
    return {};
}
}
