#pragma once
#include <array>
#include <cmath>
#include <QJsonObject>
#include <QJsonArray>
#include <QString>
#include "film_flat.hpp"
#include "softloaf_trichrome/ccm_calibration.hpp"

namespace softloaf::trichrome::desktop {
struct CalibrationTransform {
    std::array<double, 9> matrix{1,0,0, 0,1,0, 0,0,1};
    QJsonObject context;
    FilmFlat flat;
    ccm::Mat3d roots{};
    bool highPrecision() const { return context["version"].toInt()==4; }

    // Replace native RGB with linear sRGB once, before the usual sRGB→XYZ boundary.
    void applyRpcc(cv::Mat& rgb) const {
        CV_Assert(rgb.type()==CV_32FC3);
        cv::parallel_for_(cv::Range(0,rgb.rows),[&](const cv::Range& range) {
            for(int y=range.start;y<range.end;++y) {
                auto* row=rgb.ptr<cv::Vec3f>(y);
                for(int x=0;x<rgb.cols;++x) {
                    const auto p=row[x];
                    const auto q=ccm::Evaluate(matrix,roots,{p[0],p[1],p[2]});
                    row[x]=cv::Vec3f(float(q[0]),float(q[1]),float(q[2]));
                }
            }
        });
    }
};
inline constexpr auto kSinglePipeline="single-camera-rgb-v1";
inline constexpr auto kCalibrationPipeline = "sensor-linear-extract-v1";
// All consumers validate the same schema; v1 cannot be migrated because its
// white measurements were discarded. Never silently interpret v1 as native.
inline bool ReadCalibrationMatrix(const QJsonObject& o, std::array<double, 9>* matrix,
                                  QString* error, FilmFlat* flat = nullptr, ccm::Mat3d* roots=nullptr) {
    auto fail = [&](const char* message) { if (error) *error = QString::fromUtf8(message); return false; };
    const int version=o["version"].toInt();
    if ((version!=2 && version!=3 && version!=4) || o["matrix_input"].toString() != "trichrome_native_linear")
        return fail("校准格式不兼容，请重新分析色卡并保存。");
    const auto kind=o["input_kind"].toString("tri");
    if ((kind!="tri" && kind!="white" && kind!="mix") ||
        (kind!="tri" && (o["capture_count"]!=1 || o["sensor_mode"]!="bayer")) ||
        o["pipeline"].toString() != (kind=="tri"?kCalibrationPipeline:kSinglePipeline) ||
        o["target_color_space"].toString() != "linear_srgb_d65")
        return fail("校准处理流程或目标空间不兼容。");
    const auto m = o["matrix_3x3_row_major"].toArray();
    const auto normalized = o["normalized_matrix"].toArray();
    const auto gains = o["fixed_channel_gains"].toArray();
    if (m.size() != 9 || normalized.size() != 9 || gains.size() != 3)
        return fail("校准矩阵或固定通道增益缺失。");
    std::array<double, 9> candidate{};
    for (int i = 0; i < 9; ++i) {
        const auto g = gains[i % 3];
        if (!g.isDouble() || !std::isfinite(g.toDouble()) || g.toDouble() <= 0 ||
            !m[i].isDouble() || !normalized[i].isDouble()) return fail("校准数值无效。");
        const double v = m[i].toDouble(), expected = normalized[i].toDouble() * g.toDouble();
        if (!std::isfinite(v) || !std::isfinite(expected) ||
            std::abs(v - expected) > 1e-9 * std::max(1., std::abs(v)))
            return fail("校准矩阵与通道增益不一致。");
        candidate[i] = v;
    }
    ccm::Mat3d cross{};
    if(version==4) {
        const auto coeff=o["normalized_roots"].toArray();
        const auto mode=o["film_mode"].toString();
        if(o["solver"]!="rpcc2_white_v1" || coeff.size()!=9 ||
           (mode!="negative" && mode!="positive") ||
           o["root_order"]!="RG,GB,BR")
            return fail("Invalid RPCC preset");
        const auto factors=ccm::RootFeatures({gains[0].toDouble(),gains[1].toDouble(),gains[2].toDouble()});
        for(int i=0;i<9;++i) {
            cross[i]=coeff[i].toDouble()*factors[i%3];
            if(!coeff[i].isDouble() || !std::isfinite(cross[i])) return fail("Invalid RPCC coefficients");
        }
    } else if(o.contains("normalized_roots") || o["solver"]=="rpcc2_white_v1")
        return fail("Invalid RPCC preset version");
    const auto& a = candidate;
    const double det = a[0]*(a[4]*a[8]-a[5]*a[7])-a[1]*(a[3]*a[8]-a[5]*a[6])+a[2]*(a[3]*a[7]-a[4]*a[6]);
    double scale = 0; for (double v : a) scale = std::max(scale, std::abs(v));
    if (!std::isfinite(det) || std::abs(det) < 1e-10 * scale * scale * scale || scale == 0)
        return fail("校准矩阵退化，请检查色卡、曝光和采样位置。");
    FilmFlat decoded;
    const auto scope=o["chart_flat_field"].toObject()["scope"].toString();
    const bool requiresFlat=version==3 || (version==4 && scope=="chart_and_film");
    if ((version==4 && scope!="chart_only" && scope!="chart_and_film") ||
        (requiresFlat && !UnpackFilmFlat(o,decoded)) ||
        (!requiresFlat && (o.contains("film_flat") || scope=="chart_and_film")))
        return fail("平场预设损坏或尺寸不匹配，请重新保存预设");
    if(flat) *flat=std::move(decoded);
    if(roots) *roots=cross;
    *matrix = candidate;
    return true;
}
}
