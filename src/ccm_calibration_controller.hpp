#pragma once

// ============================================================================
//  ccm_calibration_controller.hpp — 光谱校准 QML 控制器 (Trichrome Lab 0.2.0)
//
//  用户流程:
//    选传感器类型 → 载入色卡定义 → 载入 R/G/B 三张拍摄
//    → [自动合成一张彩色预览] → 旋转/翻转调整方向
//    → 拖 4 角点对齐 (角点带目标色块标注, 24 格半透明参考色叠加)
//    → 分析色卡 (ΔE00 逐块/平均/最大 + 方向疑似颠倒提示)
//    → 命名保存 → 主界面选择器载入生效
//
//  与旧版 (0.1.0 时期) 的差异:
//    - 三通道合成为一张彩色预览, 单套角点 (三张拍摄机位不动的前提)
//    - 新增旋转 90°/翻转操作, 作用于三通道与采样
//    - 角点标注对齐目标色块名; 24 格叠加半透明参考色
//    - 采样后自动做方向相关性检测, 疑似颠倒时状态栏提示
//
//  跨平台: 仅 Qt6 + OpenCV + 核心库; 路径 toStdU16String, 中文安全
// ============================================================================

#include <array>
#include <filesystem>

#include <QImage>
#include <QObject>
#include <QPointF>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QJsonObject>
#include <QtQml/qqmlregistration.h>

#include <opencv2/core.hpp>

#include "softloaf_trichrome/ccm_calibration.hpp"

namespace softloaf::trichrome::desktop {

class CcmCalibrationController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString inputKind READ inputKind WRITE setInputKind NOTIFY sensorModeChanged)
    Q_PROPERTY(QString sensorMode READ sensorMode WRITE setSensorMode NOTIFY sensorModeChanged)
    Q_PROPERTY(QString chartName READ chartName NOTIFY chartChanged)
    Q_PROPERTY(bool chartLoaded READ chartLoaded NOTIFY chartChanged)
    Q_PROPERTY(int chartRows READ chartRows NOTIFY chartChanged)
    Q_PROPERTY(int chartCols READ chartCols NOTIFY chartChanged)
    Q_PROPERTY(bool assumeLinearTif READ assumeLinearTif WRITE setAssumeLinearTif
                   NOTIFY assumeLinearTifChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY statusChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    // 三通道载入状态
    Q_PROPERTY(bool channelRLoaded READ channelRLoaded NOTIFY channelsChanged)
    Q_PROPERTY(bool channelGLoaded READ channelGLoaded NOTIFY channelsChanged)
    Q_PROPERTY(bool channelBLoaded READ channelBLoaded NOTIFY channelsChanged)
    Q_PROPERTY(bool allChannelsLoaded READ allChannelsLoaded NOTIFY channelsChanged)
    // 合成彩色预览
    Q_PROPERTY(QString flatMode READ flatMode WRITE setFlatMode NOTIFY flatChanged)
    Q_PROPERTY(bool hasMeasuredFlat READ hasMeasuredFlat NOTIFY flatChanged)
    Q_PROPERTY(bool flatActive READ flatActive NOTIFY flatChanged)
    Q_PROPERTY(QVariantList channelFiles READ channelFiles NOTIFY flatChanged)
    Q_PROPERTY(QString referenceFile READ referenceFile NOTIFY chartChanged)
    Q_PROPERTY(QString previewDataUrl READ previewDataUrl NOTIFY previewChanged)
    Q_PROPERTY(QString beforePreviewDataUrl READ beforePreviewDataUrl NOTIFY previewChanged)
    Q_PROPERTY(QString afterPreviewDataUrl READ afterPreviewDataUrl NOTIFY previewChanged)
    Q_PROPERTY(int previewWidth READ previewWidth NOTIFY previewChanged)
    Q_PROPERTY(int previewHeight READ previewHeight NOTIFY previewChanged)
    // 角点 (归一化) 与色块叠加
    Q_PROPERTY(int imageWidth READ imageWidth NOTIFY previewChanged)
    Q_PROPERTY(int imageHeight READ imageHeight NOTIFY previewChanged)
    Q_PROPERTY(QVariantList gridLines READ gridLines NOTIFY cornersChanged)
    Q_PROPERTY(QVariantList cornerPoints READ cornerPoints NOTIFY cornersChanged)
    Q_PROPERTY(QVariantList cornerLabels READ cornerLabels NOTIFY chartChanged)
    Q_PROPERTY(QVariantList patchOverlay READ patchOverlay NOTIFY cornersChanged)
    // 采样窗口大小 (色块间距的比例)。叠加方块 = 实际采样区域;
    // 嵌套式设计的色卡 (内外双色块) 需要缩小窗口避免跨区采样
    Q_PROPERTY(double sampleRatio READ sampleRatio WRITE setSampleRatio NOTIFY cornersChanged)
    Q_PROPERTY(int calibrationMode READ calibrationMode WRITE setCalibrationMode NOTIFY calibrationModeChanged)
    Q_PROPERTY(double meanDeltaL READ meanDeltaL NOTIFY resultChanged)
    Q_PROPERTY(double colorError READ colorError NOTIFY resultChanged)
    Q_PROPERTY(bool sampleMean READ sampleMean WRITE setSampleMean NOTIFY cornersChanged)
    Q_PROPERTY(QString lightReference READ lightReference WRITE setLightReference NOTIFY setupNotesChanged)
    // 结果
    Q_PROPERTY(bool solved READ solved NOTIFY resultChanged)
    Q_PROPERTY(QVariantList previewGains READ previewGains NOTIFY resultChanged)
    Q_PROPERTY(double deltaEMean READ deltaEMean NOTIFY resultChanged)
    Q_PROPERTY(double deltaEBefore READ deltaEBefore NOTIFY resultChanged)
    Q_PROPERTY(double deltaELoo READ deltaELoo NOTIFY resultChanged)
    Q_PROPERTY(QString qualityWarning READ qualityWarning NOTIFY resultChanged)
    Q_PROPERTY(bool correctedPreview READ correctedPreview WRITE setCorrectedPreview NOTIFY previewChanged)
    Q_PROPERTY(QString setupNotes MEMBER setup_notes_ NOTIFY setupNotesChanged)
    Q_PROPERTY(double deltaEMax READ deltaEMax NOTIFY resultChanged)
    Q_PROPERTY(int worstPatchIndex READ worstPatchIndex NOTIFY resultChanged)
    Q_PROPERTY(QVariantList deltaEPerPatch READ deltaEPerPatch NOTIFY resultChanged)
    Q_PROPERTY(QString orientationHint READ orientationHint NOTIFY resultChanged)

public:
    explicit CcmCalibrationController(QObject* parent = nullptr);
    ~CcmCalibrationController() override;

    // ---- 色卡 ----
    Q_INVOKABLE bool loadChartDefinition(const QString& file_url_or_path);
    Q_INVOKABLE QStringList builtinChartFiles() const;   // 随应用打包 charts/*.json

    // ---- 通道图像 ----
    /// channel: 0=R 1=G 2=B。三张齐后自动生成合成彩色预览。
    Q_INVOKABLE bool loadChannelImage(int channel, const QString& file_url_or_path);

    Q_INVOKABLE void loadTriplet(const QStringList& paths, bool flat, const QString& order);
    QString flatMode() const {return flat_mode_;}
    void setFlatMode(const QString& mode);
    bool hasMeasuredFlat() const {return !measured_maps_[0].empty();}
    bool filmFlatEnabled() const { return flat_mode_=="measured_film"; }
    bool flatActive() const {return !activeMaps()[0].empty();}
    QVariantList channelFiles() const;
    QString referenceFile() const { return chart_reference_name_; }

    // ---- 方向调整 (作用于三通道整体) ----
    Q_INVOKABLE void rotateClockwise();
    Q_INVOKABLE void rotateCounterClockwise();
    Q_INVOKABLE void flipHorizontal();
    Q_INVOKABLE void flipVertical();

    // ---- 角点 ----
    [[nodiscard]] int imageWidth() const { return currentImageSize().width; }
    [[nodiscard]] int imageHeight() const { return currentImageSize().height; }
    [[nodiscard]] QVariantList gridLines() const;
    Q_INVOKABLE QString cornerDetail(int corner) const;
    Q_INVOKABLE void setCorner(int corner, double nx, double ny);   // 0..3, 归一化
    Q_INVOKABLE void resetCorners();

    // ---- 分析 / 保存 / 载入 ----
    /// target: "linear_srgb_d65" (合成软件默认) / "acescg_linear" (扫描系统直出)
    Q_INVOKABLE bool solve(const QString& target = QStringLiteral("linear_srgb_d65"));
    Q_INVOKABLE QString saveCalibration(const QString& user_name);
    Q_INVOKABLE bool validateCalibration(const QString& file_url_or_path);
    Q_INVOKABLE QStringList savedCalibrations() const;   // 文件路径列表 (供设置页/主界面)
    // 删除一个已保存的校准配置文件。成功返回 true 并发出
    // calibrationDeleted 信号 (调用方据此刷新列表; 若被删的正是当前
    // 激活配置, 调用方需自行把 activeCalibration 切回空)。
    Q_INVOKABLE bool deleteCalibration(const QString& path);
    Q_INVOKABLE QString importCalibration(const QString& file_url_or_path);
    Q_INVOKABLE bool exportCalibration(const QString& source, const QString& destination);
    Q_INVOKABLE QString calibrationDisplayName(const QString& path) const;

    // ---- 属性 ----
    [[nodiscard]] QString sensorMode() const;
    void setSensorMode(const QString& mode);
    QString inputKind() const {return input_kind_;}
    void setInputKind(const QString& kind);
    [[nodiscard]] QString chartName() const;
    [[nodiscard]] bool chartLoaded() const { return chart_loaded_; }
    [[nodiscard]] int chartRows() const { return chart_.rows; }
    [[nodiscard]] int chartCols() const { return chart_.cols; }
    [[nodiscard]] bool assumeLinearTif() const { return assume_linear_tif_; }
    void setAssumeLinearTif(bool v);
    [[nodiscard]] QString statusText() const { return status_; }
    [[nodiscard]] bool busy() const { return busy_; }
    [[nodiscard]] bool channelRLoaded() const { return channels_[0].loaded; }
    [[nodiscard]] bool channelGLoaded() const { return channels_[1].loaded; }
    [[nodiscard]] bool channelBLoaded() const { return channels_[2].loaded; }
    [[nodiscard]] bool allChannelsLoaded() const;
    [[nodiscard]] QString previewDataUrl() const { return preview_data_url_; }
    [[nodiscard]] QString beforePreviewDataUrl() const { return before_preview_url_; }
    [[nodiscard]] QString afterPreviewDataUrl() const { return after_preview_url_; }
    [[nodiscard]] int previewWidth() const { return preview_.width(); }
    [[nodiscard]] int previewHeight() const { return preview_.height(); }
    [[nodiscard]] QVariantList cornerPoints() const;
    [[nodiscard]] QVariantList cornerLabels() const;
    [[nodiscard]] QVariantList patchOverlay() const;
    [[nodiscard]] double sampleRatio() const { return chart_.sample_ratio; }
    void setSampleRatio(double v);
    bool sampleMean() const { return chart_.sample_mean; }
    void setSampleMean(bool enabled);
    int calibrationMode() const { return static_cast<int>(fit_mode_); }
    void setCalibrationMode(int mode);
    double meanDeltaL() const { return solve_result_.mean_abs_delta_l; }
    double colorError() const { return solve_result_.mean_chroma_error; }
    QString lightReference() const { return light_reference_; }
    void setLightReference(const QString& value);
    QVariantList previewGains() const {
        const auto& gains = solve_result_.fixed_channel_gains;
        return {gains[0],gains[1],gains[2]};
    }
    [[nodiscard]] bool solved() const { return solve_result_.ok; }
    [[nodiscard]] double deltaEMean() const { return solve_result_.delta_e_mean; }
    [[nodiscard]] double deltaEBefore() const { return solve_result_.delta_e_before_mean; }
    [[nodiscard]] double deltaELoo() const { return solve_result_.delta_e_loo_mean; }
    [[nodiscard]] QString qualityWarning() const;
    [[nodiscard]] bool correctedPreview() const { return corrected_preview_; }
    void setCorrectedPreview(bool enabled);
    [[nodiscard]] double deltaEMax() const { return solve_result_.delta_e_max; }
    [[nodiscard]] int worstPatchIndex() const { return solve_result_.worst_patch_index; }
    [[nodiscard]] QVariantList deltaEPerPatch() const;
    [[nodiscard]] QString orientationHint() const { return orientation_hint_; }

signals:
    void sensorModeChanged();
    void chartChanged();
    void assumeLinearTifChanged();
    void statusChanged();
    void busyChanged();
    void channelsChanged();
    void flatChanged();
    void orderRequired(QStringList paths, bool flat);
    void captureFailed(bool flat);
    void previewChanged();
    void cornersChanged();
    void resultChanged();
    void calibrationModeChanged();
    void setupNotesChanged();
    void calibrationSaved(const QString& path);   // 主界面选择器刷新用
    void calibrationDeleted(const QString& path);  // 主界面选择器刷新用

private:
    struct ChannelState {
        cv::Mat original;   // 载入原始 (提取后单通道线性 float)
        cv::Mat current;    // 分析时按需生成的全分辨率方向变换副本
        cv::Mat preview_source;  // 载入时生成一次的轻量预览缓存
        float preview_white = 1.0f;
        bool loaded = false;
        QJsonObject source_metadata;
    };

    void setStatus(const QString& s);
    void setBusy(bool b);
    using Fields=std::array<cv::Mat,3>;
    Fields estimated_maps_{}, measured_maps_{}, no_maps_{};
    std::array<QJsonObject,3> flat_metadata_{};
    QStringList chart_paths_, flat_paths_;
    QString flat_mode_="off";
    const Fields& activeMaps() const;
    void clearFlat();
    void refreshFlat();
    ccm::ChannelSamples sampleChannel(int c) const;
    enum class ChartTransform { CW, CCW, H, V };
    void transformChart(ChartTransform action);
    void rebuildCurrentMats();
    void rebuildPreview();
    [[nodiscard]] cv::Size currentImageSize() const;
    bool loadChartFromIt8(const std::filesystem::path& path);
    [[nodiscard]] cv::Mat decodeToMonoLinear(const std::filesystem::path& path,
                                             int channel, QString* err) const;
    [[nodiscard]] std::filesystem::path calibrationDir() const;
    static std::filesystem::path ToFsPath(const QString& url_or_path);

    ccm::SensorMode sensor_mode_ = ccm::SensorMode::kBayer;
    ccm::ChartDefinition chart_;
    bool chart_loaded_ = false;
    bool assume_linear_tif_ = true;
    QString status_;
    bool busy_ = false;
    std::array<ChannelState, 3> channels_;
    // As-shot white balance + camera colour matrix, for single-file viewing only.
    ccm::Mat3d chart_camera_{};
    ccm::Vec3d displayRgb(const ccm::Vec3d& native, bool corrected) const;
    // 方向: 0/1/2/3 = 旋转 0/90/180/270 (顺时针), flip_h 在旋转之前应用
    int rotation_quarters_ = 0;
    bool flip_h_ = false;
    bool flip_v_ = false;
    bool current_mats_dirty_ = true;
    std::array<cv::Point2d, 4> corners_{};   // 全分辨率像素坐标 (current 域)
    bool corners_valid_ = false;
    QImage preview_;
    QString preview_data_url_;
    QString before_preview_url_, after_preview_url_;
    double preview_scale_ = 1.0;
    QString input_kind_="tri";
    ccm::FitMode fit_mode_=ccm::FitMode::Negative;
    ccm::CcmSolveResult solve_result_;
    std::array<ccm::ChannelSamples,3> last_samples_;
    bool corrected_preview_ = true;
    QString orientation_hint_;
    QString setup_notes_;
    QString light_reference_ = QStringLiteral("blank_light");
    QByteArray chart_reference_bytes_;
    QString chart_reference_name_;
};

}  // namespace softloaf::trichrome::desktop
