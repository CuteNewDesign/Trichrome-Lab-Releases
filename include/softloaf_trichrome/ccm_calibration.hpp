#pragma once

// ============================================================================
//  ccm_calibration.hpp — 光谱校准核心库 (单色 / 拜耳共用)
//
//  功能:
//    1. 色卡定义 (ChartDefinition): 行列布局、白块索引、光谱或XYZ参考数据
//    2. 参考值计算: 光谱反射率 × D65 × CIE1931 CMF → XYZ(D65) → 目标色彩空间
//    3. 角点对齐: 用户标定4个角点 → 单应变换 → 24色块中心自动定位
//    4. 色块采样: 每块取中心区域中位数 (抗噪、抗灰尘)
//    5. CCM求解: 白块归一化后 SVD，固定增益折入原生输入矩阵
//    6. 验证: CIEDE2000 色差, 输出每块/平均/最大 ΔE
//
//  设计说明 (重要):
//    - CCM 目标空间默认 kLinearSrgbD65:
//        输出矩阵把 [扫描仪RGB] 映射到 [linear sRGB(D65)]。
//        这样 CCM 之后的管线 (LinearSrgbToAcesMatrix / Qt QColorSpace 显示转换)
//        全部保持不变, 整条链路只有一次 Bradford 适配 (在 sRGB→ACES 内部)。
//        ※ 不要把 CCM 解到 ACEScg 再叠加 sRGB→ACES 矩阵, 会造成双重适配偏色。
//    - kAcesCgD60 目标空间供扫描系统直出 ACEScg 使用 (跳过后级 sRGB→ACES)。
//    - 白点归一化只发生在校准求解内部: 测量值按色卡白块归一,
//        参考值按目标空间白块最大分量归一。曝光/LED改变后必须重新校准。
//        主合成、预览与导出管线不再按图像内容估计或归一白点。
//
//  依赖: C++17 标准库 + OpenCV core/imgproc。无 Qt 依赖 (便于单元测试)。
//  平台: Windows / macOS / Linux 通用, 无平台特定 API。
//
//  !! 色域无损铁律 !!
//  "linear sRGB" 在本管线中是【坐标系/连接空间】而非色域墙:
//  CCM 校准后, 超出 sRGB 色域的高饱和色以【负分量】存在于浮点数据中,
//  后级 3×3 矩阵 (sRGB→AP1 / sRGB→ProPhoto) 会把它们精确映射回
//  广色域的正值区间 — 一点不丢。丢色只发生在一种情况:
//  在 sRGB 坐标系里做 clamp(0,1) 或整数量化。
//  因此: CCM 之后到最终文件量化之间, 任何环节【禁止 clamp、禁止转
//  整数】, 必须保持 CV_32F 浮点直通; clamp 只允许出现在
//  (a) 屏幕预览编码 (b) 已转换到最终广色域之后的量化。
// ============================================================================

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/core/optim.hpp>
#include <opencv2/imgproc.hpp>
#if CV_VERSION_MAJOR >= 5
#include <opencv2/geometry/2d.hpp>
#endif

// MSVC 默认不暴露 M_PI (需 _USE_MATH_DEFINES), 此处兜底保证跨平台零配置
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

namespace softloaf::trichrome::ccm {

// ---------------------------------------------------------------------------
// 基础类型
// ---------------------------------------------------------------------------

using Mat3d = std::array<double, 9>;    // 行主序 3×3 矩阵
using Vec3d = std::array<double, 3>;

// CCM 目标色彩空间
enum class CcmTargetSpace {
    kLinearSrgbD65,   // 默认: 解到 linear sRGB(D65), 无缝接入现有合成管线
    kAcesCgD60,       // 直出 ACEScg(AP1, D60), 供扫描系统内置矩阵使用
};

inline const char* CcmTargetSpaceName(CcmTargetSpace s) {
    return s == CcmTargetSpace::kAcesCgD60 ? "acescg_linear" : "linear_srgb_d65";
}

// 传感器模式 (决定通道提取方式, 其余流程共用)
enum class SensorMode {
    kMono,    // 单色相机: 每张校准图是单通道灰度
    kBayer,   // 拜耳相机: 每张校准图 demosaic 后取对应通道
};

// ---------------------------------------------------------------------------
// 3×3 矩阵运算 (自包含, 不依赖外部)
// ---------------------------------------------------------------------------

inline Mat3d MatMul(const Mat3d& a, const Mat3d& b) {
    Mat3d out{};
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c)
            for (int k = 0; k < 3; ++k)
                out[size_t(r * 3 + c)] += a[size_t(r * 3 + k)] * b[size_t(k * 3 + c)];
    return out;
}

inline Vec3d MatMulVec(const Mat3d& m, const Vec3d& v) {
    return {m[0] * v[0] + m[1] * v[1] + m[2] * v[2],
            m[3] * v[0] + m[4] * v[1] + m[5] * v[2],
            m[6] * v[0] + m[7] * v[1] + m[8] * v[2]};
}

inline Mat3d MatInvert(const Mat3d& m) {
    const double det = m[0] * (m[4] * m[8] - m[5] * m[7]) -
                       m[1] * (m[3] * m[8] - m[5] * m[6]) +
                       m[2] * (m[3] * m[7] - m[4] * m[6]);
    if (std::abs(det) < 1e-14) return {};
    const double id = 1.0 / det;
    return {(m[4] * m[8] - m[5] * m[7]) * id, (m[2] * m[7] - m[1] * m[8]) * id,
            (m[1] * m[5] - m[2] * m[4]) * id, (m[5] * m[6] - m[3] * m[8]) * id,
            (m[0] * m[8] - m[2] * m[6]) * id, (m[2] * m[3] - m[0] * m[5]) * id,
            (m[3] * m[7] - m[4] * m[6]) * id, (m[1] * m[6] - m[0] * m[7]) * id,
            (m[0] * m[4] - m[1] * m[3]) * id};
}

// ---------------------------------------------------------------------------
// 色度学常量与标准矩阵
// ---------------------------------------------------------------------------

struct XyChroma { double x = 0.0, y = 0.0; };

inline Vec3d XyzFromXy(XyChroma p) {
    if (std::abs(p.y) < 1e-12) return {0, 0, 0};
    return {p.x / p.y, 1.0, (1.0 - p.x - p.y) / p.y};
}

// 由三原色 + 白点构造 RGB→XYZ 矩阵 (与主程序 RgbToXyzMatrix 相同算法)
inline Mat3d RgbToXyzFromPrimaries(XyChroma white, XyChroma red,
                                   XyChroma green, XyChroma blue) {
    const Vec3d r = XyzFromXy(red), g = XyzFromXy(green),
                b = XyzFromXy(blue), w = XyzFromXy(white);
    const Mat3d P = {r[0], g[0], b[0], r[1], g[1], b[1], r[2], g[2], b[2]};
    const Vec3d s = MatMulVec(MatInvert(P), w);
    return {r[0] * s[0], g[0] * s[1], b[0] * s[2],
            r[1] * s[0], g[1] * s[1], b[1] * s[2],
            r[2] * s[0], g[2] * s[1], b[2] * s[2]};
}

// Bradford 色适应矩阵 (src白点 → dst白点)
inline Mat3d BradfordAdapt(XyChroma src_white, XyChroma dst_white) {
    constexpr Mat3d kB = {0.8951, 0.2664, -0.1614,
                          -0.7502, 1.7135, 0.0367,
                          0.0389, -0.0685, 1.0296};
    constexpr Mat3d kBInv = {0.9869929, -0.1470543, 0.1599627,
                             0.4323053, 0.5183603, 0.0492912,
                             -0.0085287, 0.0400428, 0.9684867};
    const Vec3d s = MatMulVec(kB, XyzFromXy(src_white));
    const Vec3d d = MatMulVec(kB, XyzFromXy(dst_white));
    const Mat3d scale = {d[0] / s[0], 0, 0, 0, d[1] / s[1], 0, 0, 0, d[2] / s[2]};
    return MatMul(kBInv, MatMul(scale, kB));
}

inline constexpr XyChroma kD65{0.3127, 0.3290};
inline constexpr XyChroma kD60{0.32168, 0.33767};
inline constexpr XyChroma kD50{0.3457, 0.3585};   // IT8 透射测量常用基准白
inline constexpr XyChroma kSrgbR{0.6400, 0.3300};
inline constexpr XyChroma kSrgbG{0.3000, 0.6000};
inline constexpr XyChroma kSrgbB{0.1500, 0.0600};
inline constexpr XyChroma kAp1R{0.7130, 0.2930};
inline constexpr XyChroma kAp1G{0.1650, 0.8300};
inline constexpr XyChroma kAp1B{0.1280, 0.0440};

// XYZ(D65) → 目标空间 的变换矩阵
inline Mat3d XyzD65ToTarget(CcmTargetSpace target) {
    if (target == CcmTargetSpace::kAcesCgD60) {
        // XYZ(D65) → Bradford → XYZ(D60) → AP1
        const Mat3d ap1_to_xyz = RgbToXyzFromPrimaries(kD60, kAp1R, kAp1G, kAp1B);
        return MatMul(MatInvert(ap1_to_xyz), BradfordAdapt(kD65, kD60));
    }
    // XYZ(D65) → linear sRGB(D65), 无需适配
    return MatInvert(RgbToXyzFromPrimaries(kD65, kSrgbR, kSrgbG, kSrgbB));
}

// 目标空间 → XYZ (用于 ΔE 验证时转 Lab)
inline Mat3d TargetToXyz(CcmTargetSpace target) {
    if (target == CcmTargetSpace::kAcesCgD60)
        return RgbToXyzFromPrimaries(kD60, kAp1R, kAp1G, kAp1B);   // → XYZ(D60)
    return RgbToXyzFromPrimaries(kD65, kSrgbR, kSrgbG, kSrgbB);    // → XYZ(D65)
}

// 目标空间对应的 Lab 参考白 (XYZ, Y=1)
inline Vec3d TargetLabWhite(CcmTargetSpace target) {
    return XyzFromXy(target == CcmTargetSpace::kAcesCgD60 ? kD60 : kD65);
}

// ---------------------------------------------------------------------------
// CIE 1931 2° 色匹配函数 + D65 光谱功率分布 (380–730nm, 10nm, 36点)
// 用于把色卡光谱反射/透射率积分为 XYZ 参考值
// ---------------------------------------------------------------------------

inline constexpr int kSpectralCount = 36;
inline constexpr int kSpectralStartNm = 380;
inline constexpr int kSpectralStepNm = 10;

inline constexpr std::array<double, kSpectralCount> kCieX = {
    0.001368, 0.004243, 0.014310, 0.043510, 0.134380, 0.283900, 0.348280,
    0.336200, 0.290800, 0.195360, 0.095640, 0.032010, 0.004900, 0.009300,
    0.063270, 0.165500, 0.290400, 0.433450, 0.594500, 0.762100, 0.916300,
    1.026300, 1.062200, 1.002600, 0.854450, 0.642400, 0.447900, 0.283500,
    0.164900, 0.087400, 0.046770, 0.022700, 0.011359, 0.005790, 0.002899,
    0.001440};
inline constexpr std::array<double, kSpectralCount> kCieY = {
    0.000039, 0.000120, 0.000396, 0.001210, 0.004000, 0.011600, 0.023000,
    0.038000, 0.060000, 0.090980, 0.139020, 0.208020, 0.323000, 0.503000,
    0.710000, 0.862000, 0.954000, 0.994950, 0.995000, 0.952000, 0.870000,
    0.757000, 0.631000, 0.503000, 0.381000, 0.265000, 0.175000, 0.107000,
    0.061000, 0.032000, 0.017000, 0.008210, 0.004102, 0.002091, 0.001047,
    0.000520};
inline constexpr std::array<double, kSpectralCount> kCieZ = {
    0.006450, 0.020050, 0.067850, 0.207400, 0.645600, 1.385600, 1.747060,
    1.772110, 1.669200, 1.287640, 0.812950, 0.465180, 0.272000, 0.158200,
    0.078250, 0.042160, 0.020300, 0.008750, 0.003900, 0.002100, 0.001650,
    0.001100, 0.000800, 0.000340, 0.000190, 0.000050, 0.000020, 0.000000,
    0.000000, 0.000000, 0.000000, 0.000000, 0.000000, 0.000000, 0.000000,
    0.000000};
inline constexpr std::array<double, kSpectralCount> kD65Spd = {
    49.98, 54.65, 82.75, 91.49, 93.43, 86.68, 104.86, 117.01, 117.81,
    114.86, 115.92, 108.81, 109.35, 107.80, 104.79, 107.69, 104.41, 104.05,
    100.00, 96.33, 95.79, 88.69, 90.01, 89.60, 87.70, 83.29, 83.70,
    80.03, 80.21, 82.28, 78.28, 69.72, 71.61, 74.35, 61.60, 69.89};

// 光谱反射/透射率 (36点, 0..1) → XYZ(D65), 完全漫反射白归一到 Y=1
inline Vec3d SpectralToXyzD65(const std::vector<double>& reflectance) {
    double X = 0, Y = 0, Z = 0, k = 0;
    const int n = std::min<int>(kSpectralCount, static_cast<int>(reflectance.size()));
    for (int i = 0; i < kSpectralCount; ++i) k += kD65Spd[size_t(i)] * kCieY[size_t(i)];
    if (k < 1e-12) return {0, 0, 0};
    for (int i = 0; i < n; ++i) {
        const double s = reflectance[size_t(i)] * kD65Spd[size_t(i)];
        X += s * kCieX[size_t(i)];
        Y += s * kCieY[size_t(i)];
        Z += s * kCieZ[size_t(i)];
    }
    return {X / k, Y / k, Z / k};
}

// ---------------------------------------------------------------------------
// 色卡定义
// ---------------------------------------------------------------------------

// 单个色块的参考数据: 光谱 (推荐) 或直接 XYZ(D65)
struct ChartPatch {
    std::string name;
    std::vector<double> spectral;   // 36 点反射/透射率, 空则使用 xyz
    Vec3d xyz{0, 0, 0};             // XYZ(D65), Y 以完全白=1 归一
    bool has_spectral = false;
};

// 色卡几何 + 参考数据。角点标记定义: 用户在图像上拖动 4 个角点
// (顺序: 左上→右上→右下→左下), 对应色卡实物上的 4 个基准标记。
// patch_area 描述色块阵列在"角点矩形"归一化坐标系 [0,1]² 内的位置,
// 用于兼容基准标记在色块区域外侧的色卡。
struct ChartDefinition {
    std::string name = "ColorChecker 24";
    int rows = 4;
    int cols = 6;
    int white_patch_index = 18;       // 标准 ColorChecker 白块 = 第19块 (0-based 18)
    double sample_ratio = 0.20;       // centre square width / patch pitch (20% means 4% area)
    bool sample_mean = false;         // default: median of smoothed samples
    cv::Rect2d patch_area{0.0, 0.0, 1.0, 1.0};  // 色块阵列在角点矩形内的归一化范围
    std::vector<ChartPatch> patches;  // 长度 = rows*cols, 行主序

    [[nodiscard]] int patch_count() const { return rows * cols; }
    [[nodiscard]] bool valid() const {
        return rows > 0 && cols > 0 && rows <= 256 && cols <= 256 && rows*cols <= 4096 &&
               std::isfinite(sample_ratio) && sample_ratio > 0 && sample_ratio <= 1 &&
               std::isfinite(patch_area.x) && std::isfinite(patch_area.y) &&
               std::isfinite(patch_area.width) && std::isfinite(patch_area.height) &&
               patch_area.x >= 0 && patch_area.y >= 0 && patch_area.width > 0 && patch_area.height > 0 &&
               patch_area.x+patch_area.width <= 1 && patch_area.y+patch_area.height <= 1 &&
               static_cast<int>(patches.size()) == patch_count() &&
               white_patch_index >= 0 && white_patch_index < patch_count();
    }
};

// 计算色卡全部色块在目标空间的参考值 (求解 CCM 用的"标准答案")
inline std::vector<Vec3d> ChartReferenceInTarget(const ChartDefinition& chart,
                                                 CcmTargetSpace target) {
    const Mat3d xyz_to_target = XyzD65ToTarget(target);
    std::vector<Vec3d> out;
    out.reserve(chart.patches.size());
    for (const ChartPatch& p : chart.patches) {
        const Vec3d xyz = p.has_spectral ? SpectralToXyzD65(p.spectral) : p.xyz;
        out.push_back(MatMulVec(xyz_to_target, xyz));
    }
    return out;
}

// ---------------------------------------------------------------------------
// 角点对齐 → 色块中心定位
// ---------------------------------------------------------------------------

// 由用户标定的 4 个角点 (图像像素坐标, 顺序 TL,TR,BR,BL) 计算
// 每个色块中心的图像坐标。内部通过单应变换把归一化色卡坐标映射到图像。
inline std::vector<cv::Point2d> PatchCentersFromCorners(
    const ChartDefinition& chart, const std::array<cv::Point2d, 4>& corners) {
    // 单应: 单位正方形 → 用户角点
    const std::array<cv::Point2f, 4> src = {cv::Point2f(0, 0), cv::Point2f(1, 0),
                                            cv::Point2f(1, 1), cv::Point2f(0, 1)};
    std::array<cv::Point2f, 4> dst;
    for (int i = 0; i < 4; ++i)
        dst[size_t(i)] = cv::Point2f(static_cast<float>(corners[size_t(i)].x),
                                     static_cast<float>(corners[size_t(i)].y));
    const cv::Mat H = cv::getPerspectiveTransform(src.data(), dst.data());

    std::vector<cv::Point2d> centers;
    centers.reserve(size_t(chart.patch_count()));
    const cv::Rect2d& a = chart.patch_area;
    for (int r = 0; r < chart.rows; ++r) {
        for (int c = 0; c < chart.cols; ++c) {
            // 色块中心在角点矩形归一化坐标系中的位置
            const double u = a.x + a.width * ((c + 0.5) / chart.cols);
            const double v = a.y + a.height * ((r + 0.5) / chart.rows);
            std::vector<cv::Point2f> in = {cv::Point2f(float(u), float(v))}, outp;
            cv::perspectiveTransform(in, outp, H);
            centers.emplace_back(outp[0].x, outp[0].y);
        }
    }
    return centers;
}

// 相邻色块中心间距的最小值 (决定采样窗口大小)
inline double MinPatchPitchPx(const ChartDefinition& chart,
                              const std::vector<cv::Point2d>& centers) {
    double min_d = 1e18;
    auto at = [&](int r, int c) { return centers[size_t(r * chart.cols + c)]; };
    for (int r = 0; r < chart.rows; ++r)
        for (int c = 0; c < chart.cols; ++c) {
            if (c + 1 < chart.cols) min_d = std::min(min_d, cv::norm(at(r, c) - at(r, c + 1)));
            if (r + 1 < chart.rows) min_d = std::min(min_d, cv::norm(at(r, c) - at(r + 1, c)));
        }
    return min_d < 1e17 ? min_d : 0.0;
}

// ---------------------------------------------------------------------------
// 色块采样
// ---------------------------------------------------------------------------

// 在单通道 float 图像上, 以 center 为中心取边长 = pitch*sample_ratio 的
// 正方形区域, 返回区域内有限值的中位数。中位数对灰尘/划痕/热像素鲁棒。
// 采样失败 (完全出界/无有效像素) 返回 NaN。
inline double SamplePatchMedian(const cv::Mat& mono, cv::Point2d center,
                                double window_px) {
    if (mono.empty() || mono.type() != CV_32FC1) return std::nan("");
    const int half = std::max(1, int(window_px * 0.5));
    const int x0 = std::max(0, int(std::lround(center.x)) - half);
    const int x1 = std::min(mono.cols - 1, int(std::lround(center.x)) + half);
    const int y0 = std::max(0, int(std::lround(center.y)) - half);
    const int y1 = std::min(mono.rows - 1, int(std::lround(center.y)) + half);
    if (x1 < x0 || y1 < y0) return std::nan("");
    // 降噪: 区域先做 3×3 均值滤波 (抑制传感器噪声与印刷网点),
    // 再取中位数 (抵抗灰尘/划痕/热像素等离群值)。两级结合:
    // 均值处理高频噪声, 中位数处理离群点。
    const cv::Mat region = mono(cv::Range(y0, y1 + 1), cv::Range(x0, x1 + 1));
    cv::Mat smoothed;
    cv::blur(region, smoothed, cv::Size(3, 3));
    std::vector<float> vals;
    vals.reserve(size_t(smoothed.total()));
    for (int y = 0; y < smoothed.rows; ++y) {
        const float* row = smoothed.ptr<float>(y);
        for (int x = 0; x < smoothed.cols; ++x)
            if (std::isfinite(row[x])) vals.push_back(row[x]);
    }
    if (vals.empty()) return std::nan("");
    const size_t mid = vals.size() / 2;
    std::nth_element(vals.begin(), vals.begin() + ptrdiff_t(mid), vals.end());
    return double(vals[mid]);
}

inline double SamplePatchMean(const cv::Mat& mono, cv::Point2d center, double window_px) {
    if(mono.empty() || mono.type()!=CV_32FC1) return std::nan("");
    const int half=std::max(1,int(window_px*.5));
    const int x=int(std::lround(center.x)), y=int(std::lround(center.y));
    if(x-half<0 || y-half<0 || x+half>=mono.cols || y+half>=mono.rows) return std::nan("");
    double sum=0; size_t count=0;
    for(int yy=y-half;yy<=y+half;++yy) for(int xx=x-half;xx<=x+half;++xx) {
        const auto v=mono.at<float>(yy,xx);
        if(std::isfinite(v)) { sum+=v; ++count; }
    }
    return count?sum/count:std::nan("");
}

// 单个通道 (一张校准图) 上全部色块的采样结果
struct ChannelSamples {
    std::vector<double> values;   // 长度 = patch_count, NaN 表示该块采样失败
    std::vector<double> relative_spread; // (P90-P10)/median, diagnostic only
    int failed_patch = -1;
    bool ok = false;
    std::string reason = "not_sampled";
};

// 对一张校准图像 (已提取为单通道线性 float) 采样全部色块。
// corners 为该图上用户标定的 4 角点。三个通道各自独立标定角点,
// 允许三张拍摄之间有轻微位移 (RGB 顺序拍摄常见)。
inline ChannelSamples SampleChannel(const ChartDefinition& chart,
                                    const cv::Mat& mono_linear,
                                    const std::array<cv::Point2d, 4>& corners) {
    ChannelSamples out;
    if (!chart.valid()) { out.reason = "chart_invalid"; return out; }
    if (mono_linear.empty() || mono_linear.type() != CV_32FC1) {
        out.reason = "image_empty_or_not_mono_f32";
        return out;
    }
    // Reject crossed, concave, non-finite and collapsed quadrilaterals before
    // getPerspectiveTransform. A finite centre alone does not prove valid ROI.
    double sign = 0;
    for (int i = 0; i < 4; ++i) {
        const auto a = corners[i], b = corners[(i+1)%4], c = corners[(i+2)%4];
        const double cross = (b.x-a.x)*(c.y-b.y)-(b.y-a.y)*(c.x-b.x);
        if (!std::isfinite(a.x) || !std::isfinite(a.y) || !std::isfinite(cross) ||
            std::abs(cross) < 1 || (i > 0 && cross*sign <= 0)) {
            out.reason = "corners_crossed_or_degenerate"; return out;
        }
        sign = cross;
    }
    const auto centers = PatchCentersFromCorners(chart, corners);
    const double pitch = MinPatchPitchPx(chart, centers);
    if (pitch < 4.0) { out.reason = "corners_too_small_or_degenerate"; return out; }
    const double window = pitch * std::clamp(chart.sample_ratio, 0.1, 0.9);
    out.values.reserve(centers.size());
    int bad = 0;
    for (const auto& c : centers) {
        out.failed_patch = int(out.values.size());
        if (!std::isfinite(c.x) || !std::isfinite(c.y)) {
            out.reason = "invalid_patch_position"; return out;
        }
        const int half = std::max(1, int(window * .5));
        const int x = int(std::lround(c.x)), y = int(std::lround(c.y));
        if (x-half < 0 || y-half < 0 || x+half >= mono_linear.cols || y+half >= mono_linear.rows) {
            out.reason = "sampling_window_out_of_image"; return out;
        }
        int clipped = 0, invalid = 0;
        std::vector<float> distribution;
        for (int yy=y-half; yy<=y+half; ++yy) {
            const auto* row = mono_linear.ptr<float>(yy);
            for (int xx=x-half; xx<=x+half; ++xx) {
                if (!std::isfinite(row[xx])) ++invalid;
                else {
                    if (row[xx] >= .995f) ++clipped;
                    distribution.push_back(row[xx]);
                }
            }
        }
        const double pixels = double(2*half+1)*(2*half+1);
        if (invalid > .01*pixels) { out.reason = "non_finite_patch_pixels"; return out; }
        if (clipped > .01*pixels) { out.reason = "patch_clipped_reduce_exposure"; return out; }
        const double v = chart.sample_mean ? SamplePatchMean(mono_linear, c, window)
                                            : SamplePatchMedian(mono_linear, c, window);
        if (!distribution.empty()) {
            const auto quantile = [&](double q) {
                const auto k = size_t(q * (distribution.size()-1));
                std::nth_element(distribution.begin(), distribution.begin()+k, distribution.end());
                return double(distribution[k]);
            };
            const double lo=quantile(.1), hi=quantile(.9), median=quantile(.5);
            out.relative_spread.push_back((hi-lo)/std::max(median,1e-6));
        } else out.relative_spread.push_back(0);
        if (!std::isfinite(v)) ++bad;
        out.values.push_back(v);
    }
    if (bad > 0) { out.reason = "some_patches_out_of_image"; return out; }
    out.ok = true;
    out.failed_patch = -1;
    out.reason = "ok";
    return out;
}

// ---------------------------------------------------------------------------
// CCM 求解与验证
// ---------------------------------------------------------------------------

enum class FitMode { Standard, Negative, Positive };

struct CcmSolveResult {
    FitMode mode=FitMode::Standard;
    Mat3d normalized_roots{}, roots{};
    double mean_abs_delta_l=0, mean_chroma_error=0;
    bool ok = false;
    std::string reason = "not_solved";
    Mat3d matrix{};                    // 3×3 CCM: target = M × measured
    CcmTargetSpace target = CcmTargetSpace::kLinearSrgbD65;
    std::vector<double> delta_e;       // 每块 CIEDE2000
    double delta_e_mean = 0.0;
    double delta_e_max = 0.0;
    int worst_patch_index = -1;
    Vec3d measured_white{1, 1, 1};     // 求解时使用的白块测量值 (记录用)
    Mat3d normalized_matrix{};
    Vec3d fixed_channel_gains{1, 1, 1};
    double reference_white_scale = 1.0;
    double delta_e_before_mean = 0.0;
    double condition_number = 0.0;
    std::vector<double> delta_e_loo; // leave-one-patch-out; NOT independent capture validation
    double delta_e_loo_mean = 0.0;
    double delta_e_loo_max = 0.0;
};

// XYZ → CIELAB (white = 参考白 XYZ, Y=1)
inline Vec3d XyzToLab(const Vec3d& xyz, const Vec3d& white) {
    auto f = [](double t) {
        constexpr double d = 6.0 / 29.0;
        return t > d * d * d ? std::cbrt(t) : t / (3 * d * d) + 4.0 / 29.0;
    };
    const double fx = f(xyz[0] / std::max(1e-12, white[0]));
    const double fy = f(xyz[1] / std::max(1e-12, white[1]));
    const double fz = f(xyz[2] / std::max(1e-12, white[2]));
    return {116.0 * fy - 16.0, 500.0 * (fx - fy), 200.0 * (fy - fz)};
}

// CIEDE2000 色差 (完整实现)
inline double DeltaE2000(const Vec3d& lab1, const Vec3d& lab2, Vec3d* residual=nullptr) {
    const double L1 = lab1[0], a1 = lab1[1], b1 = lab1[2];
    const double L2 = lab2[0], a2 = lab2[1], b2 = lab2[2];
    const double C1 = std::hypot(a1, b1), C2 = std::hypot(a2, b2);
    const double Cm = 0.5 * (C1 + C2);
    const double Cm7 = std::pow(Cm, 7.0);
    const double G = 0.5 * (1.0 - std::sqrt(Cm7 / (Cm7 + std::pow(25.0, 7.0))));
    const double ap1 = a1 * (1 + G), ap2 = a2 * (1 + G);
    const double Cp1 = std::hypot(ap1, b1), Cp2 = std::hypot(ap2, b2);
    auto hp = [](double a, double b) {
        if (a == 0 && b == 0) return 0.0;
        double h = std::atan2(b, a) * 180.0 / M_PI;
        return h < 0 ? h + 360.0 : h;
    };
    const double hp1 = hp(ap1, b1), hp2 = hp(ap2, b2);
    const double dL = L2 - L1, dC = Cp2 - Cp1;
    double dh = 0;
    if (Cp1 * Cp2 != 0) {
        dh = hp2 - hp1;
        if (dh > 180) dh -= 360;
        else if (dh < -180) dh += 360;
    }
    const double dH = 2.0 * std::sqrt(Cp1 * Cp2) * std::sin(dh * M_PI / 360.0);
    const double Lm = 0.5 * (L1 + L2), Cpm = 0.5 * (Cp1 + Cp2);
    double hpm = hp1 + hp2;
    if (Cp1 * Cp2 != 0) {
        if (std::abs(hp1 - hp2) > 180) hpm += (hpm < 360 ? 360 : -360);
        hpm *= 0.5;
    }
    const double T = 1 - 0.17 * std::cos((hpm - 30) * M_PI / 180) +
                     0.24 * std::cos(2 * hpm * M_PI / 180) +
                     0.32 * std::cos((3 * hpm + 6) * M_PI / 180) -
                     0.20 * std::cos((4 * hpm - 63) * M_PI / 180);
    const double dTheta = 30 * std::exp(-std::pow((hpm - 275) / 25.0, 2.0));
    const double Cpm7 = std::pow(Cpm, 7.0);
    const double Rc = 2 * std::sqrt(Cpm7 / (Cpm7 + std::pow(25.0, 7.0)));
    const double Lm50 = (Lm - 50) * (Lm - 50);
    const double Sl = 1 + 0.015 * Lm50 / std::sqrt(20 + Lm50);
    const double Sc = 1 + 0.045 * Cpm;
    const double Sh = 1 + 0.015 * Cpm * T;
    const double Rt = -std::sin(2 * dTheta * M_PI / 180) * Rc;
    const double tL = dL / Sl, tC = dC / Sc, tH = dH / Sh;
    // Cholesky decomposition of the CIEDE2000 chroma/hue cross term.
    if(residual) *residual={tL,tC+.5*Rt*tH,std::sqrt(std::max(0.,1-.25*Rt*Rt))*tH};
    return std::sqrt(tL * tL + tC * tC + tH * tH + Rt * tC * tH);
}

// 求解 CCM。
//   measured_r/g/b: 三个通道的采样结果 (SampleChannel 输出)
//   chart:          色卡定义 (提供参考数据与白块索引)
//   target:         目标色彩空间
// 流程:
//   1. 固定白块增益，参考值除以目标RGB参考白块最大分量
//   2. 精确参考白约束的感知优化，最小化平均CIEDE2000平方
//   3. 用 CCM 回算全部色块 → 与参考值算 CIEDE2000
// Six-parameter, exact reference-white preserving fit. No LUT or intercept.
// X is returned in the same row-vector target-space convention as cv::solve.
inline bool FitPerceptualWhite(const cv::Mat& input, const cv::Mat& reference,
                              CcmTargetSpace target, int anchor, cv::Mat& X) {
    const Mat3d to_xyz = TargetToXyz(target), from_xyz = MatInvert(to_xyz);
    const Vec3d lab_white = TargetLabWhite(target);
    struct Objective final : cv::MinProblemSolver::Function {
        std::vector<Vec3d> input, lab;
        Vec3d white{}, lab_white{};
        int getDims() const override { return 6; }
        double calc(const double* p) const override {
            double sum=0;
            for(size_t i=0;i<input.size();++i) {
                Vec3d xyz{};
                for(int c=0;c<3;++c)
                    xyz[c]=p[c*2]*input[i][0]+p[c*2+1]*input[i][1]
                        +(white[c]-p[c*2]-p[c*2+1])*input[i][2];
                const double d=DeltaE2000(XyzToLab(xyz,lab_white),lab[i]);
                if(!std::isfinite(d)) return 1e100;
                sum+=d*d;
            }
            return sum/input.size();
        }
    };
    auto f=cv::makePtr<Objective>(); f->lab_white=lab_white;
    Vec3d gain{};
    for(int c=0;c<3;++c) {
        const double w=input.at<double>(anchor,c);
        if(!std::isfinite(w)||w<1e-9) return false;
        gain[c]=1/w;
    }
    cv::Mat diff(input.rows,2,CV_64F), rhs(input.rows,3,CV_64F);
    f->white=MatMulVec(to_xyz,{reference.at<double>(anchor,0),reference.at<double>(anchor,1),reference.at<double>(anchor,2)});
    for(int i=0;i<input.rows;++i) {
        Vec3d v{},r{};
        for(int c=0;c<3;++c) {v[c]=input.at<double>(i,c)*gain[c];r[c]=reference.at<double>(i,c);}
        r=MatMulVec(to_xyz,r);
        f->input.push_back(v); f->lab.push_back(XyzToLab(r,lab_white));
        diff.at<double>(i,0)=v[0]-v[2]; diff.at<double>(i,1)=v[1]-v[2];
        for(int c=0;c<3;++c) rhs.at<double>(i,c)=r[c]-v[2]*f->white[c];
    }
    cv::Mat initial; if(!cv::solve(diff,rhs,initial,cv::DECOMP_SVD)) return false;
    cv::Mat best; double cost=1e100;
    for(int start=0;start<2;++start) {
        cv::Mat p(1,6,CV_64F),step(1,6,CV_64F,cv::Scalar(.025));
        for(int c=0;c<3;++c) for(int j=0;j<2;++j)
            p.at<double>(0,c*2+j)=start==0?initial.at<double>(j,c):(c==j?f->white[c]:0);
        // Keep the exact constrained linear seed if numerical optimization
        // cannot improve it, especially for exactly linear reference data.
        const double seed=f->calc(p.ptr<double>());
        if(std::isfinite(seed)&&seed<cost){cost=seed;best=p.clone();}
        auto solver=cv::DownhillSolver::create(f,step,
            cv::TermCriteria(cv::TermCriteria::MAX_ITER|cv::TermCriteria::EPS,20000,1e-10));
        solver->minimize(p);
        const double value=f->calc(p.ptr<double>());
        if(std::isfinite(value)&&value<cost) {cost=value;best=p.clone();}
    }
    if(best.empty()||cost>=1e99) return false;
    Mat3d xyz{};
    for(int c=0;c<3;++c) {
        xyz[c*3]=best.at<double>(0,c*2);
        xyz[c*3+1]=best.at<double>(0,c*2+1);
        xyz[c*3+2]=f->white[c]-xyz[c*3]-xyz[c*3+1];
    }
    const auto matrix=MatMul(from_xyz,xyz);
    X.create(3,3,CV_64F);
    for(int c=0;c<3;++c) for(int j=0;j<3;++j) X.at<double>(j,c)=matrix[c*3+j]*gain[j];
    return true;
}

// All six features scale linearly with exposure. The columns are R,G,B,
// sqrt(RG), sqrt(GB), sqrt(BR); no offset, per-image normalization or LUT.
inline Vec3d RootFeatures(const Vec3d& v) {
    const double r=std::max(0.,v[0]),g=std::max(0.,v[1]),b=std::max(0.,v[2]);
    return {std::sqrt(r*g),std::sqrt(g*b),std::sqrt(b*r)};
}
inline Vec3d Evaluate(const Mat3d& linear, const Mat3d& roots, const Vec3d& rgb) {
    auto value=MatMulVec(linear,rgb);
    const auto correction=MatMulVec(roots,RootFeatures(rgb));
    for(int c=0;c<3;++c) value[c]+=correction[c];
    return value;
}

// Refine the standard white-constrained fit. A white anchor eliminates B's
// coefficient. Negative mode freezes the entire XYZ Y row, including zeros
// for all nonlinear terms, and optimizes only the chromatic residuals.
inline bool FitModel(const cv::Mat& input,const cv::Mat& reference,CcmTargetSpace target,
                     int anchor,FitMode mode,cv::Mat& fit) {
    if(!FitPerceptualWhite(input,reference,target,anchor,fit)) return false;
    if(mode==FitMode::Standard) return true;
    const bool lockY=mode==FitMode::Negative;
    const Mat3d toXYZ=TargetToXyz(target), fromXYZ=MatInvert(toXYZ);
    const auto white=TargetLabWhite(target);
    auto row=[](const cv::Mat& m,int i)->Vec3d {
        return {m.at<double>(i,0),m.at<double>(i,1),m.at<double>(i,2)};
    };
    const auto w=row(input,anchor), wr=RootFeatures(w);
    const auto goal=MatMulVec(toXYZ,row(reference,anchor));
    const int n=input.rows, count=lockY?10:15;
    if(n<6) return false;
    cv::Mat design(n,5,CV_64F), params=cv::Mat::zeros(count,1,CV_64F);
    std::vector<Vec3d> center(n), lab(n);
    for(int i=0;i<n;++i) {
        Vec3d a=row(input,i);
        for(int c=0;c<3;++c) a[c]/=w[c];
        const auto extra=RootFeatures(a);
        design.at<double>(i,0)=a[0]-a[2];
        design.at<double>(i,1)=a[1]-a[2];
        for(int c=0;c<3;++c) {
            design.at<double>(i,2+c)=extra[c]-a[2];
            center[i][c]=goal[c]*a[2];
        }
        lab[i]=XyzToLab(MatMulVec(toXYZ,row(reference,i)),white);
    }
    cv::Mat sv;
    cv::SVD::compute(design,sv);
    if(sv.at<double>(4)<=sv.at<double>(0)*1e-7) return false;
    // Parameter order X, Z, then optional Y.
    constexpr int axes[3]={0,2,1};
    Vec3d start[2];
    for(int j=0;j<2;++j) {
        start[j]=MatMulVec(toXYZ,row(fit,j));
        for(double& v:start[j]) v*=w[j];
        for(int a=0;a<count/5;++a) params.at<double>(5*a+j)=start[j][axes[a]];
        if(lockY) for(int i=0;i<n;++i) center[i][1]+=start[j][1]*design.at<double>(i,j);
    }
    auto residual=[&](int i,const Vec3d& xyz) {
        Vec3d out{};
        DeltaE2000(XyzToLab(xyz,white),lab[i],&out);
        if(lockY) out[0]=0;
        return out;
    };
    auto evaluate=[&](const cv::Mat& p,cv::Mat* J,cv::Mat* r) {
        double loss=0;
        for(int i=0;i<n;++i) {
            Vec3d xyz=center[i];
            for(int k=0;k<count;++k)
                xyz[axes[k/5]]+=p.at<double>(k)*design.at<double>(i,k%5);
            const auto e=residual(i,xyz);
            for(int c=0;c<3;++c) {
                loss+=e[c]*e[c];
                if(r) r->at<double>(3*i+c)=e[c];
            }
            if(!J) continue;
            constexpr double h=1e-7;
            for(int a=0;a<count/5;++a) {
                Vec3d hi=xyz,lo=xyz;
                hi[axes[a]]+=h; lo[axes[a]]-=h;
                const auto eh=residual(i,hi),el=residual(i,lo);
                for(int c=0;c<3;++c) for(int j=0;j<5;++j)
                    J->at<double>(3*i+c,5*a+j)=(eh[c]-el[c])/(2*h)*design.at<double>(i,j);
            }
        }
        return loss;
    };
    cv::Mat J(3*n,count,CV_64F),r(3*n,1,CV_64F);
    double lambda=1e-3;
    for(int iter=0;iter<80;++iter) {
        const double loss=evaluate(params,&J,&r);
        if(!std::isfinite(loss)) return false;
        if(loss<1e-16) break;
        cv::Mat normal=J.t()*J, grad=J.t()*r, delta;
        bool improved=false;
        for(int attempt=0;attempt<12;++attempt) {
            cv::Mat A=normal.clone();
            for(int j=0;j<count;++j) A.at<double>(j,j)+=lambda*std::max(1.,normal.at<double>(j,j));
            if(cv::solve(A,grad,delta,cv::DECOMP_CHOLESKY)) {
                cv::Mat next=params-delta;
                const double trial=evaluate(next,nullptr,nullptr);
                if(trial<loss) {
                    params=next;
                    lambda=std::max(1e-12,lambda*.25);
                    improved=loss-trial>1e-10*(1+loss);
                    break;
                }
            }
            lambda*=10;
        }
        if(!improved) break;
    }
    Vec3d coeff[6]{};
    if(lockY) for(int j=0;j<2;++j) coeff[j][1]=start[j][1];
    for(int k=0;k<count;++k) {
        const int j=k%5;
        coeff[j<2?j:j+1][axes[k/5]]=params.at<double>(k);
    }
    coeff[2]=goal;
    for(int i:{0,1,3,4,5}) for(int c=0;c<3;++c) coeff[2][c]-=coeff[i][c];
    fit.create(6,3,CV_64F);
    for(int j=0;j<6;++j) {
        const auto out=MatMulVec(fromXYZ,coeff[j]);
        for(int c=0;c<3;++c) fit.at<double>(j,c)=out[c]/(j<3?w[j]:wr[j-3]);
    }
    return cv::checkRange(fit);
}

inline CcmSolveResult SolveCcm(const ChartDefinition& chart,
                               const ChannelSamples& measured_r,
                               const ChannelSamples& measured_g,
                               const ChannelSamples& measured_b,
                               CcmTargetSpace target, FitMode mode=FitMode::Standard) {
    CcmSolveResult res;
    res.mode=mode;
    res.target = target;
    if (!chart.valid()) { res.reason = "chart_invalid"; return res; }
    if (!measured_r.ok || !measured_g.ok || !measured_b.ok) {
        res.reason = "samples_incomplete";
        return res;
    }
    const int n = chart.patch_count();
    if (int(measured_r.values.size()) != n || int(measured_g.values.size()) != n ||
        int(measured_b.values.size()) != n) {
        res.reason = "sample_count_mismatch";
        return res;
    }

    // --- 1. 白点归一化 ---
    const int wi = chart.white_patch_index;
    const Vec3d white_meas = {measured_r.values[size_t(wi)],
                              measured_g.values[size_t(wi)],
                              measured_b.values[size_t(wi)]};
    res.measured_white = white_meas;
    for (double w : white_meas)
        if (!std::isfinite(w) || w < 1e-6) { res.reason = "white_patch_invalid"; return res; }

    std::vector<Vec3d> reference = ChartReferenceInTarget(chart, target);
    for (const auto& p : reference) for (double v : p)
        if (!std::isfinite(v)) { res.reason="invalid_reference"; return res; }
    // 参考白块的亮度 (target 空间中白块的最大分量), 用于把参考也归一,
    // 确保 CCM 把"白=1,1,1"映射到接近参考白的颜色而非全局缩放漂移
    const Vec3d ref_white = reference[size_t(wi)];
    const double ref_white_scale =
        std::max({ref_white[0], ref_white[1], ref_white[2], 1e-9});
    res.reference_white_scale = ref_white_scale;
    for (int c = 0; c < 3; ++c) res.fixed_channel_gains[c] = 1.0 / white_meas[c];

    cv::Mat M(n, 3, CV_64F), R(n, 3, CV_64F);
    for (int i = 0; i < n; ++i) {
        for (double v : {measured_r.values[size_t(i)], measured_g.values[size_t(i)],
                         measured_b.values[size_t(i)]}) {
            if (!std::isfinite(v) || v < 0) { res.reason = "invalid_patch_sample"; return res; }
            if (v >= 0.995) { res.reason = "patch_clipped_reduce_exposure"; return res; }
        }
        M.at<double>(i, 0) = measured_r.values[size_t(i)] / white_meas[0];
        M.at<double>(i, 1) = measured_g.values[size_t(i)] / white_meas[1];
        M.at<double>(i, 2) = measured_b.values[size_t(i)] / white_meas[2];
        for (int c = 0; c < 3; ++c)
            R.at<double>(i, c) = reference[size_t(i)][size_t(c)] / ref_white_scale;
    }

    // --- 2. 最小二乘: M · X ≈ R, CCM = Xᵀ ---
    cv::Mat singular;
    cv::SVD::compute(M, singular);
    if (singular.total() < 3 || singular.at<double>(2) < singular.at<double>(0) * 1e-6) {
        res.reason = "rank_deficient_samples"; return res;
    }
    res.condition_number = singular.at<double>(0)/singular.at<double>(2);
    cv::Mat X;
    if (!FitModel(M, R, target, wi, mode, X)) { res.reason = "solve_failed"; return res; }
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c)
        {
            const auto index = size_t(r * 3 + c);
            res.normalized_matrix[index] = X.at<double>(c, r);
            // Fixed calibration gains are folded exactly once. The exported
            // matrix accepts NATIVE samples, not per-image white-normalized RGB.
            res.matrix[index] = X.at<double>(c, r) * res.fixed_channel_gains[c];
            if (!std::isfinite(res.matrix[index])) { res.reason = "invalid_matrix"; return res; }
        }

    if(mode!=FitMode::Standard) {
        const auto rg=RootFeatures(res.fixed_channel_gains);
        for(int i=0;i<9;++i) {
            res.normalized_roots[i]=X.at<double>(3+i%3,i/3);
            res.roots[i]=res.normalized_roots[i]*rg[i%3];
            if(!std::isfinite(res.roots[i])) { res.reason="invalid_matrix"; return res; }
        }
    }
    // --- 3. ΔE2000 验证 ---
    const Mat3d target_to_xyz = TargetToXyz(target);
    const Vec3d lab_white = TargetLabWhite(target);
    res.delta_e.reserve(size_t(n));
    double sum = 0;
    for (int i = 0; i < n; ++i) {
        const Vec3d meas = {measured_r.values[size_t(i)], measured_g.values[size_t(i)],
                            measured_b.values[size_t(i)]};
        const Vec3d pred = Evaluate(res.matrix,res.roots,meas);
        const Vec3d ref = {R.at<double>(i, 0), R.at<double>(i, 1), R.at<double>(i, 2)};
        const Vec3d lab_p = XyzToLab(MatMulVec(target_to_xyz, pred), lab_white);
        const Vec3d lab_r = XyzToLab(MatMulVec(target_to_xyz, ref), lab_white);
        const Vec3d before{M.at<double>(i, 0), M.at<double>(i, 1), M.at<double>(i, 2)};
        res.delta_e_before_mean += DeltaE2000(
            XyzToLab(MatMulVec(target_to_xyz, before), lab_white), lab_r) / n;
        Vec3d error{};
        const double de = DeltaE2000(lab_p, lab_r,&error);
        res.mean_abs_delta_l+=std::abs(lab_p[0]-lab_r[0])/n;
        res.mean_chroma_error+=std::hypot(error[1],error[2])/n;
        res.delta_e.push_back(de);
        sum += de;
        if (de > res.delta_e_max) { res.delta_e_max = de; res.worst_patch_index = i; }
    }
    res.delta_e_mean = sum / std::max(1, n);
    // Refit all parameters, choosing the white anchor only from training rows.
    // Keep reference exposure fixed. This is not independent-capture validation.
    if (n >= 6) {
        for (int held=0; held<n; ++held) {
            cv::Mat train_m(n-1,3,CV_64F), train_r(n-1,3,CV_64F), fit, sv;
            for (int i=0,j=0; i<n; ++i) if (i!=held) {
                M.row(i).copyTo(train_m.row(j)); R.row(i).copyTo(train_r.row(j)); ++j;
            }
            cv::SVD::compute(train_m,sv);
            int anchor=0; double max_y=-1;
            for(int j=0;j<n-1;++j) {
                auto xyz=MatMulVec(target_to_xyz,{train_r.at<double>(j,0),train_r.at<double>(j,1),train_r.at<double>(j,2)});
                if(xyz[1]>max_y) {max_y=xyz[1];anchor=j;}
            }
            if (sv.at<double>(2)<sv.at<double>(0)*1e-6 ||
                !FitModel(train_m,train_r,target,anchor,mode,fit)) {
                res.reason="unstable_leave_one_out_fit"; return res;
            }
            cv::Mat features=M.row(held);
            if(fit.rows==6) {
                const auto extra=RootFeatures({features.at<double>(0,0),features.at<double>(0,1),features.at<double>(0,2)});
                cv::Mat all(1,6,CV_64F);
                features.copyTo(all.colRange(0,3));
                for(int c=0;c<3;++c) all.at<double>(0,3+c)=extra[c];
                features=all;
            }
            cv::Mat predicted=features*fit;
            Vec3d p{},r{};
            for(int c=0;c<3;++c) { p[c]=predicted.at<double>(0,c); r[c]=R.at<double>(held,c); }
            const double de=DeltaE2000(XyzToLab(MatMulVec(target_to_xyz,p),lab_white),
                                       XyzToLab(MatMulVec(target_to_xyz,r),lab_white));
            res.delta_e_loo.push_back(de);
            res.delta_e_loo_mean+=de/n;
            res.delta_e_loo_max=std::max(res.delta_e_loo_max,de);
        }
    }
    res.ok = true;
    res.reason = "ok";
    return res;
}

// ---------------------------------------------------------------------------
// CCM 应用工具
// ---------------------------------------------------------------------------

// 就地把 CCM 应用到 CV_32FC3 图像 (通道顺序 RGB, 线性)。
// 新主管线通过 TrichromeCalibration 的 Native→XYZ 边界接入矩阵；
// 此就地函数保留给校准工具和兼容调用。
// 应用后语义: 若 target=kLinearSrgbD65, 图像仍标记 linear_srgb, 管线其余不变;
//             若 target=kAcesCgD60, 图像已是 ACEScg, 导出需跳过 sRGB→ACES。
inline bool ApplyCcmInPlace(cv::Mat* rgb, const Mat3d& m) {
    if (!rgb || rgb->empty() || rgb->type() != CV_32FC3) return false;
    const float m00 = float(m[0]), m01 = float(m[1]), m02 = float(m[2]);
    const float m10 = float(m[3]), m11 = float(m[4]), m12 = float(m[5]);
    const float m20 = float(m[6]), m21 = float(m[7]), m22 = float(m[8]);
    for (int y = 0; y < rgb->rows; ++y) {
        cv::Vec3f* row = rgb->ptr<cv::Vec3f>(y);
        for (int x = 0; x < rgb->cols; ++x) {
            const float r = row[x][0], g = row[x][1], b = row[x][2];
            row[x][0] = m00 * r + m01 * g + m02 * b;
            row[x][1] = m10 * r + m11 * g + m12 * b;
            row[x][2] = m20 * r + m21 * g + m22 * b;
        }
    }
    return true;
}


// ---------------------------------------------------------------------------
// UI 辅助: 参考色显示与方向检测
// ---------------------------------------------------------------------------

// 单块参考色 → 显示用 sRGB (gamma 编码, 0..255)。供校准界面在色块
// 位置叠加"半透明参考色"— 用户方向摆错时叠加色与实际色对不上,
// 一眼可见。超出 sRGB 色域的参考色 clamp 后显示 (仅供参考, 不参与计算)。
inline std::array<int, 3> PatchDisplaySrgb8(const ChartDefinition& chart,
                                            int patch_index) {
    if (patch_index < 0 || patch_index >= chart.patch_count()) return {128, 128, 128};
    const ChartPatch& p = chart.patches[size_t(patch_index)];
    Vec3d xyz = p.has_spectral ? SpectralToXyzD65(p.spectral) : p.xyz;
    // 按白块亮度归一显示: 与合成预览的通道白平衡观感一致
    // (透射卡最亮块绝对透射率可能只有 ~56%, 不归一会整体偏暗)
    if (chart.white_patch_index >= 0 &&
        chart.white_patch_index < chart.patch_count()) {
        const ChartPatch& w = chart.patches[size_t(chart.white_patch_index)];
        const double wy = (w.has_spectral ? SpectralToXyzD65(w.spectral) : w.xyz)[1];
        if (wy > 1e-6) for (auto& v : xyz) v /= wy;
    }
    const Mat3d xyz_to_srgb =
        MatInvert(RgbToXyzFromPrimaries(kD65, kSrgbR, kSrgbG, kSrgbB));
    const Vec3d lin = MatMulVec(xyz_to_srgb, xyz);
    std::array<int, 3> out{};
    for (int c = 0; c < 3; ++c) {
        double v = std::clamp(lin[size_t(c)], 0.0, 1.0);
        v = v <= 0.0031308 ? v * 12.92 : 1.055 * std::pow(v, 1.0 / 2.4) - 0.055;
        out[size_t(c)] = int(std::lround(v * 255.0));
    }
    return out;
}

// 方向检测: 把采样得到的 24 块亮度与色卡参考亮度在 8 种朝向
// (4 旋转 × 是否镜像) 下做相关性比较。返回最优朝向编号
// (0=当前即最优) 与置信度 (最优相关 - 当前相关)。
// 仅用于状态栏提示, 不强制 — 自定义色卡数据不准时提示可忽略。
struct OrientationCheck {
    int best_variant = 0;      // 0=不变 1=旋90 2=旋180 3=旋270 4..7=镜像后再旋
    double confidence = 0.0;   // 最优与当前的相关系数差, >0.15 才值得提示
    bool current_is_best = true;
};

inline OrientationCheck CheckChartOrientation(const ChartDefinition& chart,
                                              const std::vector<double>& sampled_luma) {
    OrientationCheck res;
    const int R = chart.rows, C = chart.cols, n = R * C;
    if (int(sampled_luma.size()) != n || n < 4) return res;
    // 参考亮度 (Y)
    std::vector<double> ref(static_cast<size_t>(n), 0.0);
    for (int i = 0; i < n; ++i) {
        const ChartPatch& p = chart.patches[size_t(i)];
        ref[size_t(i)] = p.has_spectral ? SpectralToXyzD65(p.spectral)[1] : p.xyz[1];
    }
    auto corr = [n](const std::vector<double>& a, const std::vector<double>& b) {
        double ma = 0, mb = 0;
        for (int i = 0; i < n; ++i) { ma += a[size_t(i)]; mb += b[size_t(i)]; }
        ma /= n; mb /= n;
        double num = 0, da = 0, db = 0;
        for (int i = 0; i < n; ++i) {
            const double x = a[size_t(i)] - ma, y = b[size_t(i)] - mb;
            num += x * y; da += x * x; db += y * y;
        }
        return da > 1e-12 && db > 1e-12 ? num / std::sqrt(da * db) : 0.0;
    };
    // 8 种朝向的索引重排: variant v 作用在 (r,c) 上
    auto remap = [R, C](int v, int r, int c) -> std::pair<int, int> {
        if (v >= 4) { c = C - 1 - c; v -= 4; }          // 先镜像
        switch (v) {
            case 1: return {c, R - 1 - r};              // 旋90 (仅方阵语义, 非方阵仅180有效)
            case 2: return {R - 1 - r, C - 1 - c};      // 旋180
            case 3: return {C - 1 - c, r};
            default: return {r, c};
        }
    };
    double best = -2, cur = -2;
    for (int v = 0; v < 8; ++v) {
        // 非方阵 (如 4×6) 旋 90/270 后行列不匹配, 跳过
        if ((v % 4 == 1 || v % 4 == 3) && R != C) continue;
        std::vector<double> re(size_t(R * C));
        for (int r = 0; r < R; ++r)
            for (int c = 0; c < C; ++c) {
                const auto [rr, cc] = remap(v, r, c);
                re[size_t(r * C + c)] = sampled_luma[size_t(rr * C + cc)];
            }
        const double cv = corr(re, ref);
        if (v == 0) cur = cv;
        if (cv > best) { best = cv; res.best_variant = v; }
    }
    res.confidence = best - cur;
    res.current_is_best = res.best_variant == 0 || res.confidence < 0.15;
    return res;
}

}  // namespace softloaf::trichrome::ccm
