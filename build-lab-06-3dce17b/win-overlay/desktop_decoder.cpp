#include "desktop_decoder.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <memory>
#include <string>
#include <vector>
#include <chrono>
#include <QThread>
#if defined(_WIN32) && defined(QT_GUI_LIB)
#include <QColorSpace>
#include <QImage>
#endif
#ifdef _OPENMP
#include <omp.h>
#endif

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include <libraw/libraw.h>
#include <lcms2.h>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include "softloaf_trichrome/model.hpp"
#include "softloaf_trichrome/raw_camera_matrix.hpp"
#include "softloaf_trichrome/raw_classification.hpp"
#include "softloaf_trichrome/raw_decode_hints.hpp"
#include "softloaf_trichrome/raw_levels.hpp"
#include "qt_path_utils.hpp"
#include "raw_sensor_quality.hpp"

namespace softloaf::trichrome::desktop {
namespace {

std::string LowerExt(const std::filesystem::path& path) {
    std::string ext = path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return ext;
}

const char* kRawExts[] = {
    ".3fr", ".ari", ".arq", ".arw", ".cam", ".cr2", ".cr3", ".crw",
    ".dcr", ".dng", ".erf", ".fff", ".gpr", ".iiq", ".kdc", ".lri",
    ".mdc", ".mef", ".mos", ".mrw", ".nef", ".nrw", ".orf", ".ori",
    ".pef", ".raf", ".raw", ".rw2", ".rwl", ".sr2", ".srf", ".srw",
    ".sti", ".x3f",
};

int OpenLibRawFile(LibRaw& raw, const std::filesystem::path& path) {
#if defined(_WIN32)
    return raw.open_file(path.wstring().c_str());
#else
    const std::string raw_path = QStringFromPath(path).toUtf8().toStdString();
    return raw.open_file(raw_path.c_str());
#endif
}

struct CmsProfileDeleter {
    void operator()(cmsHPROFILE profile) const {
        if (profile) cmsCloseProfile(profile);
    }
};

struct CmsCurveDeleter {
    void operator()(cmsToneCurve* curve) const {
        if (curve) cmsFreeToneCurve(curve);
    }
};

struct CmsTransformDeleter {
    void operator()(cmsHTRANSFORM transform) const {
        if (transform) cmsDeleteTransform(transform);
    }
};

using CmsProfile = std::unique_ptr<void, CmsProfileDeleter>;
using CmsCurve = std::unique_ptr<cmsToneCurve, CmsCurveDeleter>;
using CmsTransform = std::unique_ptr<void, CmsTransformDeleter>;

CmsProfile CreateLinearSrgbProfile() {
    cmsCIExyY white{0.3127, 0.3290, 1.0};
    cmsCIExyYTRIPLE primaries{};
    primaries.Red = {0.6400, 0.3300, 1.0};
    primaries.Green = {0.3000, 0.6000, 1.0};
    primaries.Blue = {0.1500, 0.0600, 1.0};
    CmsCurve linear(cmsBuildGamma(nullptr, 1.0));
    if (!linear) return {};
    cmsToneCurve* curves[3] = {linear.get(), linear.get(), linear.get()};
    return CmsProfile(cmsCreateRGBProfile(&white, &primaries, curves));
}

std::vector<unsigned char> EmbeddedIccProfile(const std::vector<int>& metadata_types,
                                               const std::vector<cv::Mat>& metadata) {
    for (size_t i = 0; i < metadata.size() && i < metadata_types.size(); ++i) {
        if (metadata_types[i] != cv::IMAGE_METADATA_ICCP) continue;
        cv::Mat chunk = metadata[i];
        if (chunk.empty() || chunk.depth() != CV_8U) continue;
        if (!chunk.isContinuous()) chunk = chunk.clone();
        const auto* begin = chunk.ptr<unsigned char>(0);
        return {begin, begin + chunk.total() * chunk.elemSize()};
    }
    return {};
}

cv::Mat ConvertRegularRgbToLinearSrgb(const cv::Mat& encoded_rgb,
                                      const std::vector<unsigned char>& icc) {
    if (encoded_rgb.empty() || encoded_rgb.type() != CV_32FC3) return encoded_rgb;

    CmsProfile input;
    if (!icc.empty()) {
        input.reset(cmsOpenProfileFromMem(icc.data(),
                                          static_cast<cmsUInt32Number>(icc.size())));
    }
    if (!input) input.reset(cmsCreate_sRGBProfile());
    if (!input || cmsGetColorSpace(input.get()) != cmsSigRgbData) return encoded_rgb;

    CmsProfile linear_srgb = CreateLinearSrgbProfile();
    if (!linear_srgb) return encoded_rgb;
    CmsTransform transform(cmsCreateTransform(
        input.get(), TYPE_RGB_FLT, linear_srgb.get(), TYPE_RGB_FLT,
        INTENT_RELATIVE_COLORIMETRIC, cmsFLAGS_NOOPTIMIZE));
    if (!transform) return encoded_rgb;

    cv::Mat out(encoded_rgb.size(), CV_32FC3);
    const cv::Mat contiguous = encoded_rgb.isContinuous()
        ? encoded_rgb : encoded_rgb.clone();
    cmsDoTransform(transform.get(), contiguous.ptr<float>(0), out.ptr<float>(0),
                   static_cast<cmsUInt32Number>(contiguous.total()));
    return out;
}

std::array<double, 9> CameraToXyzD50(const LibRaw& raw, bool* ok) {
    if (const auto override = LeicaSl2CameraToXyzD50Override(
            raw.imgdata.idata.make, raw.imgdata.idata.model)) {
        if (ok) *ok = true;
        return *override;
    }

    std::array<double, 9> m = {};
    bool any = false;
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            const double v = raw.imgdata.color.cam_xyz[r][c];
            m[static_cast<size_t>(r * 3 + c)] = v;
            any = any || std::abs(v) > 1e-12;
        }
    }
    if (ok) *ok = any;
    return m;
}

RawDecodeMode RawDecodeModeFor(DecodeMode decode_mode) {
    return decode_mode == DecodeMode::kPreview
        ? RawDecodeMode::kPreview
        : RawDecodeMode::kExport;
}

RawDecodeHintInput RawDecodeHintsFromLibRaw(const LibRaw& raw) {
    RawDecodeHintInput input;
    input.make = raw.imgdata.idata.make;
    input.model = raw.imgdata.idata.model;
    input.filters = raw.imgdata.idata.filters;
    input.colors = raw.imgdata.idata.colors;
    input.has_raw_image = raw.imgdata.rawdata.raw_image != nullptr;
    input.has_color3_image = raw.imgdata.rawdata.color3_image != nullptr;
    input.has_color4_image = raw.imgdata.rawdata.color4_image != nullptr;
    input.has_float3_image = raw.imgdata.rawdata.float3_image != nullptr;
    input.has_float4_image = raw.imgdata.rawdata.float4_image != nullptr;
    input.black = raw.imgdata.color.black;
    for (size_t i = 0; i < input.cblack.size(); ++i)
        input.cblack[i] = raw.imgdata.color.cblack[i];
    input.raw_width = raw.imgdata.sizes.raw_width;
    input.raw_height = raw.imgdata.sizes.raw_height;
    return input;
}

std::string CameraMatrixSourceFromLibRaw(const LibRaw& raw) {
    if (raw.imgdata.idata.filters == 0 && raw.imgdata.idata.colors <= 1)
        return "not_applicable_monochrome_intensity";
    return LeicaSl2CameraToXyzD50Override(raw.imgdata.idata.make,
                                          raw.imgdata.idata.model)
        ? "builtin_leica_sl2_dcraw_matrix_v1"
        : "libraw_cam_xyz";
}

void FillRawProbeMetadata(const LibRaw& raw, RawProvenanceProbeResult* result) {
    if (!result) return;
    result->make = raw.imgdata.idata.make;
    result->model = raw.imgdata.idata.model;
    result->matrix_source = CameraMatrixSourceFromLibRaw(raw);
    result->filters = raw.imgdata.idata.filters;
    result->colors = raw.imgdata.idata.colors;
    result->has_raw_image = raw.imgdata.rawdata.raw_image != nullptr;
    result->has_color3_image = raw.imgdata.rawdata.color3_image != nullptr;
    result->has_color4_image = raw.imgdata.rawdata.color4_image != nullptr;
    result->has_float3_image = raw.imgdata.rawdata.float3_image != nullptr;
    result->has_float4_image = raw.imgdata.rawdata.float4_image != nullptr;
    result->black = raw.imgdata.color.black;
    for (size_t i = 0; i < result->cblack.size(); ++i)
        result->cblack[i] = raw.imgdata.color.cblack[i];
    for (size_t i = 0; i < result->linear_max.size(); ++i)
        result->linear_max[i] = raw.imgdata.color.linear_max[i];
    result->maximum = raw.imgdata.color.maximum;
    result->data_maximum = raw.imgdata.color.data_maximum;
    result->raw_width = raw.imgdata.sizes.raw_width;
    result->raw_height = raw.imgdata.sizes.raw_height;
    result->visible_width = raw.imgdata.sizes.iwidth > 0
        ? raw.imgdata.sizes.iwidth
        : raw.imgdata.sizes.width;
    result->visible_height = raw.imgdata.sizes.iheight > 0
        ? raw.imgdata.sizes.iheight
        : raw.imgdata.sizes.height;
}

void ConfigureRawDecodeParams(LibRaw* raw, DecodeMode decode_mode) {
    // Compose in sensor coordinates. Camera/Capture One orientation tags can
    // change between fixed-position RGB exposures, especially when facing down.
    // Disable LibRaw's per-file EXIF rotation/mirroring before processing, for
    // both preview and export; any user rotation belongs to the final composite.
    raw->imgdata.params.user_flip = 0;
    raw->imgdata.params.output_color = 0;
    raw->imgdata.params.output_bps = 16;
    raw->imgdata.params.no_auto_bright = 1;
    raw->imgdata.params.use_auto_wb = 0;
    raw->imgdata.params.use_camera_wb = 0;
    // Preserve RAW samples as scene-linear intensity.  This also means an
    // identified monochrome camera cannot accidentally acquire an RGB matrix
    // or a display transfer curve during decoding.
    raw->imgdata.params.gamm[0] = 1.0;
    raw->imgdata.params.gamm[1] = 1.0;
    for (float& v : raw->imgdata.params.user_mul) v = 1.0f;

    const auto& color = raw->imgdata.color;
    const auto selected_white = softloaf::trichrome::SelectTrustedRawWhiteLevel(
        {color.black,
         {color.linear_max[0], color.linear_max[1],
          color.linear_max[2], color.linear_max[3]},
         color.maximum,
         0}); // Never normalize a frame using its observed image maximum.
    const RawDecodeHintInput hints = RawDecodeHintsFromLibRaw(*raw);
    const std::optional<unsigned> hinted_white =
        Canon70DReducedRawWhiteHint(hints);
    // user_sat is applied AFTER LibRaw subtracts black. Passing the original
    // sensor white there restores the wrong range (e.g. Fuji 16383 vs 15360).
    // Set the pre-subtraction metadata instead. raw2image_start restores it
    // from rawdata.color, so both copies must agree. LibRaw then subtracts its
    // camera/pattern-specific black exactly once, for preview and export alike.
    const auto sensor_white = hinted_white ? hinted_white : selected_white;
    if (sensor_white) {
        raw->imgdata.color.maximum = *sensor_white;
        raw->imgdata.rawdata.color.maximum = *sensor_white;
    }
    raw->imgdata.params.user_sat = 0;
    raw->imgdata.params.adjust_maximum_thr = 0.0f;

    if (const std::optional<unsigned> hinted_black =
            SonyPackedFullColorBlackHint(hints)) {
        raw->imgdata.params.user_black = static_cast<int>(*hinted_black);
        for (int& v : raw->imgdata.params.user_cblack) v = 0;
    }

    if (decode_mode == DecodeMode::kPreview) {
        raw->imgdata.params.half_size = 1;
        raw->imgdata.params.no_interpolation = 1;
    } else {
        raw->imgdata.params.half_size = 0;
        raw->imgdata.params.no_interpolation = 0;
    }
}

void ConfigureRawRec2020Params(LibRaw* raw,
                               DecodeMode decode_mode,
                               bool use_camera_wb) {
    ConfigureRawDecodeParams(raw, decode_mode);
    raw->imgdata.params.output_color = 5;
    raw->imgdata.params.use_camera_wb = use_camera_wb ? 1 : 0;
    raw->imgdata.params.use_auto_wb = 0;
}

bool HasXTransPattern(const LibRaw& raw) {
    for (const auto& row : raw.imgdata.idata.xtrans) {
        for (const char c : row) {
            if (c != 0) return true;
        }
    }
    return false;
}

RawClassificationInput RawClassificationFromLibRaw(const LibRaw& raw) {
    return {
        raw.imgdata.idata.filters,
        raw.imgdata.idata.colors,
        raw.imgdata.idata.is_foveon != 0,
        HasXTransPattern(raw),
        raw.imgdata.rawdata.color3_image != nullptr,
        raw.imgdata.rawdata.color4_image != nullptr,
        raw.imgdata.rawdata.float3_image != nullptr,
        raw.imgdata.rawdata.float4_image != nullptr,
    };
}

cv::Vec3f XyzToLinearRec2020(const cv::Vec3f& xyz) {
    return {
        static_cast<float>( 1.7166511880 * xyz[0] - 0.3556707838 * xyz[1] - 0.2533662814 * xyz[2]),
        static_cast<float>(-0.6666843518 * xyz[0] + 1.6164812366 * xyz[1] + 0.0157685458 * xyz[2]),
        static_cast<float>( 0.0176398574 * xyz[0] - 0.0427706133 * xyz[1] + 0.9421031212 * xyz[2]),
    };
}

void ConvertXyzMatToLinearRec2020(cv::Mat* image) {
    if (!image || image->empty() || image->depth() != CV_32F || image->channels() < 3)
        return;
    for (int y = 0; y < image->rows; ++y) {
        auto* row = image->ptr<cv::Vec3f>(y);
        for (int x = 0; x < image->cols; ++x)
            row[x] = XyzToLinearRec2020(row[x]);
    }
}

void CropRawTherapeeActiveArea(cv::Mat* image) {
    if (!image || image->cols <= 8 || image->rows <= 8) return;
    *image = (*image)(cv::Rect(4, 4, image->cols - 8, image->rows - 8)).clone();
}

void ApplyProcessedRawCropHint(const RawDecodeHintInput& hints, cv::Mat* image) {
    if (!image || image->empty()) return;
    const std::optional<RawCropHint> crop = ProcessedRawCropHint(hints);
    if (!crop) return;
    if (crop->left < 0 || crop->top < 0 ||
        crop->width <= 0 || crop->height <= 0 ||
        crop->left + crop->width > image->cols ||
        crop->top + crop->height > image->rows) {
        return;
    }
    *image = (*image)(cv::Rect(crop->left, crop->top,
                               crop->width, crop->height)).clone();
}

void ConfigureOpenMpDecode(DecodeMode decode_mode, int requested = 0) {
    const int threads = decode_mode == DecodeMode::kPreview ? 1
        : std::clamp(requested > 0 ? requested : QThread::idealThreadCount() - 1, 1, 32);
#ifdef _OPENMP
    omp_set_dynamic(0);
    omp_set_num_threads(threads);
#else
    using OmpSetNumThreads = void (*)(int);
#if defined(_WIN32)
    static const auto omp_set_num_threads = []() -> OmpSetNumThreads {
        static constexpr const char* kOpenMpModules[] = {
            "vcomp140.dll",
            "libomp.dll",
            "libiomp5md.dll",
            "libgomp-1.dll",
        };
        for (const char* module_name : kOpenMpModules) {
            HMODULE module = GetModuleHandleA(module_name);
            if (!module) continue;
            FARPROC proc = GetProcAddress(module, "omp_set_num_threads");
            if (proc) return reinterpret_cast<OmpSetNumThreads>(proc);
        }
        return nullptr;
    }();
#else
    static const auto omp_set_num_threads = reinterpret_cast<OmpSetNumThreads>(
        dlsym(RTLD_DEFAULT, "omp_set_num_threads"));
#endif
    if (omp_set_num_threads) omp_set_num_threads(threads);
#endif
}

ImageBuf DecodeRegularImage(const std::filesystem::path& path, bool force_mono) {
    ImageBuf out;
    const QByteArray bytes = ReadFileBytes(path);
    if (bytes.isEmpty()) return out;
    const auto* first = reinterpret_cast<const unsigned char*>(bytes.constData());
    std::vector<unsigned char> encoded(first, first + bytes.size());
    std::vector<int> metadata_types;
    std::vector<cv::Mat> metadata;
    cv::Mat input = cv::imdecodeWithMetadata(
        encoded, metadata_types, metadata, cv::IMREAD_UNCHANGED);
    if (input.empty()) return out;

    cv::Mat float_img;
    const double scale = input.depth() == CV_8U ? 1.0 / 255.0
        : input.depth() == CV_16U ? 1.0 / 65535.0
        : 1.0;
    input.convertTo(float_img, CV_32F, scale);

    // A single-channel regular image is a sensor plane, not an sRGB gray image:
    // preserve its normalized code values exactly for Mono Trichrome composition.
    if (float_img.channels() >= 3) {
        cv::Mat rgb;
        if (float_img.channels() == 3) {
            cv::cvtColor(float_img, rgb, cv::COLOR_BGR2RGB);
        } else if (float_img.channels() == 4) {
            cv::cvtColor(float_img, rgb, cv::COLOR_BGRA2RGB);
        }
        auto icc = EmbeddedIccProfile(metadata_types, metadata);
#if defined(_WIN32) && defined(QT_GUI_LIB)
        // OpenCV 4.12 on Windows can omit PNG iCCP metadata. Use Qt only
        // to recover the profile, keeping the original OpenCV pixel values.
        if (icc.empty() && bytes.startsWith("\x89PNG\r\n\x1a\n") && bytes.contains("iCCP")) {
            const auto profile = QImage::fromData(bytes, "PNG").colorSpace().iccProfile();
            icc.assign(profile.cbegin(), profile.cend());
        }
#endif
        float_img = ConvertRegularRgbToLinearSrgb(rgb, icc);
    }
    if (force_mono) {
        if (float_img.channels() == 1) {
            out.data = float_img;
        } else {
            cv::cvtColor(float_img, out.data, cv::COLOR_RGB2GRAY);
        }
    } else {
        if (float_img.channels() == 1) {
            cv::cvtColor(float_img, out.data, cv::COLOR_GRAY2RGB);
        } else {
            out.data = float_img;
        }
    }
    out.state = ColorState::kWorkingLinear;
    out.color_space = "linear_srgb";
    return out;
}

ImageBuf DecodeRawImage(const std::filesystem::path& path,
                        bool force_mono,
                        DecodeMode decode_mode, const DecodeOptions& options) {
    ImageBuf out;
    auto stage_start = std::chrono::steady_clock::now();
    auto mark = [&](const char* stage) {
        const auto now = std::chrono::steady_clock::now();
        if (options.timing) options.timing(stage,
            std::chrono::duration_cast<std::chrono::milliseconds>(now-stage_start).count());
        stage_start = now;
    };
    QThread* owner = options.cancel_owner ? options.cancel_owner : QThread::currentThread();
    if (owner->isInterruptionRequested()) return out;
    ConfigureOpenMpDecode(decode_mode, options.threads);
    // Keep LibRaw off the stack; large RAW decode paths can be stack-hungry.
    auto raw = std::make_unique<LibRaw>();
    raw->set_progress_handler([](void* data, enum LibRaw_progress, int, int) -> int {
        return static_cast<QThread*>(data)->isInterruptionRequested() ? 1 : 0;
    }, owner);
    if (OpenLibRawFile(*raw, path) != LIBRAW_SUCCESS) return out;
    mark("open");
    if (raw->unpack() != LIBRAW_SUCCESS) return out;
    mark("unpack");
    const RawDecodeHintInput decode_hints = RawDecodeHintsFromLibRaw(*raw);
    const RawSensorClass raw_class =
        ClassifyRawSensor(RawClassificationFromLibRaw(*raw));
    const RawLinearRec2020Policy rec2020_policy =
        LinearRec2020PolicyFor(raw_class);
    const RawDecodeTarget target = raw_class == RawSensorClass::kMonochrome
        ? RawDecodeTarget::kMonochromeIntensityLinear
        : RawDecodeTarget::kCameraNativeLinear;
    if (!RawSensorAllowsTarget(raw_class, target))
        return out;
    // A monochrome capture is light intensity, rather than camera RGB.  Do
    // not even read a camera matrix for it: gamma=1 below preserves RAW's
    // scene-linear samples for the trichrome role plane.
    if (target != RawDecodeTarget::kMonochromeIntensityLinear)
        out.camera_to_xyz_d50 = CameraToXyzD50(*raw, &out.has_camera_to_xyz_d50);

    if(options.cameraToSrgb||options.cameraNeutral){
        // LibRaw overwrites pre_mul with our unity user_mul during processing.
        // Capture metadata before that step. This matrix is applied outside
        // decoding; the linear samples used for CCM fitting are untouched.
        const auto& col=raw->imgdata.color;
        auto valid=[](const float* v){
            return std::all_of(v,v+3,[](float x){return x>0 && std::isfinite(x);});
        };
        const float* gains=valid(col.cam_mul)?col.cam_mul:col.pre_mul;
        std::array<double,9> unused{};
        auto& matrix=options.cameraToSrgb?*options.cameraToSrgb:unused;
        matrix.fill(0);
        if(options.cameraViewScale)*options.cameraViewScale=1.;
        if(valid(gains)){
            const double scale=std::max({gains[0],gains[1],gains[2]});
            if(options.cameraNeutral){
                const double minimum=std::min({gains[0],gains[1],gains[2]});
                for(int c=0;c<3;++c)(*options.cameraNeutral)[c]=minimum/gains[c];
            }
            // The scene-linear TIFF path reserves headroom for the strongest
            // WB gain. Only the source view uses green as the exposure anchor.
            if(options.cameraViewScale)*options.cameraViewScale=scale/gains[1];
            for(int r=0;r<3;++r)
                for(int c=0;c<3;++c)matrix[3*r+c]=col.rgb_cam[r][c]*gains[c]/scale;
            if(!std::all_of(matrix.begin(),matrix.end(),[](double v){return std::isfinite(v);}))
                matrix.fill(0);
        }
    }
    ConfigureRawDecodeParams(raw.get(), decode_mode);

    // Inspect originals before LibRaw mutates black/white levels or interpolates.
    if (decode_mode == DecodeMode::kExport) {
        auto quality = InspectRawSaturation(*raw);
        quality.source = QStringFromPath(path.filename()).toUtf8().toStdString();
        out.raw_quality.push_back(std::move(quality));
        mark("raw_saturation_check");
    }
    if (raw->dcraw_process() != LIBRAW_SUCCESS) return out;
    mark("demosaic_process");
    int err = LIBRAW_SUCCESS;
    std::unique_ptr<libraw_processed_image_t, decltype(&LibRaw::dcraw_clear_mem)> owned_img(
        raw->dcraw_make_mem_image(&err), &LibRaw::dcraw_clear_mem);
    auto* img = owned_img.get();
    if (!img || err != LIBRAW_SUCCESS) return out;
    mark("make_mem_image");

    if (img->type == LIBRAW_IMAGE_BITMAP && img->bits == 16 && img->colors >= 1) {
        const int h = static_cast<int>(img->height);
        const int w = static_cast<int>(img->width);
        const int colors = static_cast<int>(img->colors);
        cv::Mat src16(h, w, CV_MAKETYPE(CV_16U, colors), img->data);
        cv::Mat f32;
        src16.convertTo(f32, CV_32F, 1.0 / 65535.0);
        if (force_mono) {
            if (colors == 1) {
                out.data = std::move(f32);
            } else {
                cv::cvtColor(f32, out.data, cv::COLOR_RGB2GRAY);
            }
        } else {
            if (colors == 1) {
                cv::cvtColor(f32, out.data, cv::COLOR_GRAY2RGB);
            } else if (colors == 3) {
                out.data = std::move(f32);
            } else if (colors > 3) {
                out.data.create(h, w, CV_32FC3);
                const int mapping[] = {0,0, 1,1, 2,2};
                cv::mixChannels(&f32, 1, &out.data, 1, mapping, 3);
            }
        }
        ApplyProcessedRawCropHint(decode_hints, &out.data);
        out.state = ColorState::kCameraLinear;
        out.raw_provenance = MakeRawDecodeProvenance(
            raw_class, RawDecodeModeFor(decode_mode),
            target);
        out.color_space = std::string(RawDecodeTargetColorSpaceName(target)) + "_" +
            RawDecodeModeName(out.raw_provenance.decode_mode) + "_" + RawSensorClassName(raw_class) +
            "_" + RawLinearRec2020PolicyName(rec2020_policy);
    }

    mark("float_output");
    return out;
}

ImageBuf DecodeRawRec2020Image(const std::filesystem::path& path,
                               DecodeMode decode_mode,
                               bool use_camera_wb) {
    ImageBuf out;
    auto raw = std::make_unique<LibRaw>();
    if (OpenLibRawFile(*raw, path) != LIBRAW_SUCCESS) return out;
    if (raw->unpack() != LIBRAW_SUCCESS) return out;
    const RawDecodeHintInput decode_hints = RawDecodeHintsFromLibRaw(*raw);
    const RawSensorClass raw_class =
        ClassifyRawSensor(RawClassificationFromLibRaw(*raw));
    if (!RawSensorAllowsTarget(raw_class, RawDecodeTarget::kLinearRec2020))
        return out;
    ConfigureRawRec2020Params(raw.get(), decode_mode, use_camera_wb);
    ConfigureOpenMpDecode(decode_mode);
    if (raw->dcraw_process() != LIBRAW_SUCCESS) return out;

    int err = LIBRAW_SUCCESS;
    libraw_processed_image_t* img = raw->dcraw_make_mem_image(&err);
    if (!img || err != LIBRAW_SUCCESS) return out;

    if (img->type == LIBRAW_IMAGE_BITMAP && img->bits == 16 && img->colors >= 3) {
        const int h = static_cast<int>(img->height);
        const int w = static_cast<int>(img->width);
        const int colors = static_cast<int>(img->colors);
        cv::Mat src16(h, w, CV_MAKETYPE(CV_16U, colors), img->data);
        cv::Mat f32;
        src16.convertTo(f32, CV_32F, 1.0 / 65535.0);
        std::vector<cv::Mat> channels;
        cv::split(f32, channels);
        cv::merge(std::vector<cv::Mat>{channels[0], channels[1], channels[2]}, out.data);
        ConvertXyzMatToLinearRec2020(&out.data);
        CropRawTherapeeActiveArea(&out.data);
        ApplyProcessedRawCropHint(decode_hints, &out.data);
        out.state = ColorState::kWorkingLinear;
        out.color_space = "rec_2020_linear";
        out.raw_provenance = MakeRawDecodeProvenance(
            raw_class, RawDecodeModeFor(decode_mode),
            RawDecodeTarget::kLinearRec2020);
    }

    LibRaw::dcraw_clear_mem(img);
    return out;
}

}  // namespace

bool LooksLikeRaw(const std::filesystem::path& path) {
    const std::string ext = LowerExt(path);
    for (const char* raw_ext : kRawExts) {
        if (ext == raw_ext) return true;
    }
    return false;
}

bool LibRawRecognizesTiffRaw(const std::filesystem::path& path) {
    const std::string ext = LowerExt(path);
    if (ext != ".tif" && ext != ".tiff") return false;
    LibRaw raw;
    if (OpenLibRawFile(raw, path) != LIBRAW_SUCCESS) return false;
    const auto& sizes = raw.imgdata.sizes;
    const bool recognized =
        raw.imgdata.idata.raw_count > 0 &&
        sizes.raw_width > 0 && sizes.raw_height > 0 &&
        sizes.width > 0 && sizes.height > 0;
    raw.recycle();
    return recognized;
}

bool ShouldDecodeWithLibRaw(const std::filesystem::path& path) {
    return LooksLikeRaw(path) || LibRawRecognizesTiffRaw(path);
}

ImageBuf DecodeLinear(const std::filesystem::path& path,
                      bool force_mono,
                      DecodeMode decode_mode, const DecodeOptions& options) {
    if (ShouldDecodeWithLibRaw(path)) {
        return DecodeRawImage(path, force_mono, decode_mode, options);
    }
    return DecodeRegularImage(path, force_mono);
}

uint64_t EstimateRawDecodeMemory(const std::filesystem::path& path) {
    auto raw = std::make_unique<LibRaw>();
    if (OpenLibRawFile(*raw, path) != LIBRAW_SUCCESS) return 3ull * 1024 * 1024 * 1024;
    // Conservative working-set allowance: unpacked data, demosaic, 16-bit
    // output, float RGB, role plane and OpenMP tile scratch; not a guarantee.
    const uint64_t pixels = uint64_t(raw->imgdata.sizes.raw_width) * raw->imgdata.sizes.raw_height;
    return std::max<uint64_t>(256ull * 1024 * 1024, pixels * 80 + 256ull * 1024 * 1024);
}

ImageBuf DecodeRawToLinearRec2020(const std::filesystem::path& path,
                                  DecodeMode decode_mode,
                                  bool use_camera_wb) {
    if (!ShouldDecodeWithLibRaw(path)) return {};
    return DecodeRawRec2020Image(path, decode_mode, use_camera_wb);
}

RawProvenanceProbeResult ProbeRawProvenance(const std::filesystem::path& path,
                                            DecodeMode decode_mode,
                                            RawDecodeTarget target) {
    RawProvenanceProbeResult result;
    if (!ShouldDecodeWithLibRaw(path)) {
        result.reason = "not_raw_extension";
        return result;
    }
    auto raw = std::make_unique<LibRaw>();
    if (OpenLibRawFile(*raw, path) != LIBRAW_SUCCESS) {
        result.reason = "raw_open_failed";
        return result;
    }
    FillRawProbeMetadata(*raw, &result);
    if (raw->unpack() != LIBRAW_SUCCESS) {
        result.reason = "raw_unpack_failed";
        return result;
    }
    FillRawProbeMetadata(*raw, &result);
    const RawSensorClass raw_class =
        ClassifyRawSensor(RawClassificationFromLibRaw(*raw));
    result.sensor_hints = RawDecodeHintSummary(RawDecodeHintsFromLibRaw(*raw));
    result.provenance = MakeRawDecodeProvenance(
        raw_class, RawDecodeModeFor(decode_mode), target);
    result.reason = RawSensorTargetReason(raw_class, target);
    result.ok = result.reason == "ok";
    return result;
}

}  // namespace softloaf::trichrome::desktop
