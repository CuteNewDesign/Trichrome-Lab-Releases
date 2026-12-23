#include "ccm_calibration_controller.hpp"

// ============================================================================
//  ccm_calibration_controller.cpp — 实现 (Trichrome Lab 0.2.0)
//
//  定位预览: 单拍用相机矩阵与拍摄白平衡，三拍保留原生通道组合；显示编码为 sRGB。
//  不按图像内容白平衡；不是已校准的颜色预览。
//  预览仅供交互; 采样与求解始终在原始线性数据上进行。
//
//  方向变换: flip_h / flip_v 先于旋转应用; 变换作用于三通道工作副本
//  (original 保留), 采样在变换后的 current 上进行, 与预览所见一致。
// ============================================================================

#include <QBuffer>
#include <QCoreApplication>
#include <QColorSpace>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <vector>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include "desktop_decoder.hpp"
#include "raw_channel_assignment.hpp"
#include "chart_flatfield.hpp"
#include <QThread>
#include <QCollator>
#include <memory>
#include "source_metadata.hpp"
#include "calibration_profile.hpp"
#include "softloaf_trichrome/color_management.hpp"
#include <QSaveFile>
#include <QUuid>

namespace softloaf::trichrome::desktop {

namespace {
constexpr int kPreviewMaxEdge = 1600;

QString ImageToDataUrl(const QImage& img) {
    if (img.isNull()) return {};
    QByteArray bytes;
    QBuffer buf(&bytes);
    buf.open(QIODevice::WriteOnly);
    // 交互预览不需要无损 PNG；JPEG 编码明显更快、数据量也更小。
    if (img.save(&buf, "JPEG", 91)) {
        return QStringLiteral("data:image/jpeg;base64,") +
               QString::fromLatin1(bytes.toBase64());
    }
    bytes.clear();
    buf.close();
    buf.open(QIODevice::WriteOnly);
    img.save(&buf, "PNG");
    return QStringLiteral("data:image/png;base64,") +
           QString::fromLatin1(bytes.toBase64());
}

cv::Mat ApplyOrientation(const cv::Mat& source, bool flip_h, bool flip_v,
                         int rotation_quarters) {
    cv::Mat result = source;
    if (flip_h) {
        cv::Mat transformed;
        cv::flip(result, transformed, 1);
        result = std::move(transformed);
    }
    if (flip_v) {
        cv::Mat transformed;
        cv::flip(result, transformed, 0);
        result = std::move(transformed);
    }
    if (rotation_quarters != 0) {
        cv::Mat transformed;
        const int code = rotation_quarters == 1
                             ? cv::ROTATE_90_CLOCKWISE
                         : rotation_quarters == 2
                             ? cv::ROTATE_180
                             : cv::ROTATE_90_COUNTERCLOCKWISE;
        cv::rotate(result, transformed, code);
        result = std::move(transformed);
    }
    return result;
}

const std::array<uchar, 4096>& PreviewGammaLut() {
    static const std::array<uchar, 4096> lut = [] {
        std::array<uchar, 4096> values{};
        for (size_t i = 0; i < values.size(); ++i) {
            const double linear = double(i) / double(values.size() - 1);
            values[i] = uchar(std::lround(color::EncodeTransfer(linear,color::kSrgb) * 255.0));
        }
        return values;
    }();
    return lut;
}
}  // namespace

CcmCalibrationController::CcmCalibrationController(QObject* parent)
    : QObject(parent) {
    connect(this, &CcmCalibrationController::resultChanged, this, [this] {
        rebuildPreview();
        emit previewChanged();
    });
    setStatus(QStringLiteral("请选择传感器类型并载入色卡定义"));
}

CcmCalibrationController::~CcmCalibrationController() {
    for(auto *thread:findChildren<QThread*>()) if(thread->isRunning()) thread->wait();
}
void CcmCalibrationController::setInputKind(const QString& kind) {
    if(busy_ || kind==input_kind_ || (kind!="tri" && kind!="white" && kind!="mix")) return;
    input_kind_=kind;
    // Reset the complete chart session, even when the sensor did not change.
    sensor_mode_=ccm::SensorMode::kMono;
    setSensorMode("bayer");
    setStatus({});
}

// ---------------------------------------------------------------------------

QString CcmCalibrationController::sensorMode() const {
    return sensor_mode_ == ccm::SensorMode::kBayer ? QStringLiteral("bayer")
                                                   : QStringLiteral("mono");
}

void CcmCalibrationController::setSensorMode(const QString& mode) {
    const ccm::SensorMode m = mode == QLatin1String("bayer")
                                  ? ccm::SensorMode::kBayer
                                  : ccm::SensorMode::kMono;
    if (m == sensor_mode_) return;
    sensor_mode_ = m;
    chart_paths_.clear(); clearFlat(); chart_camera_={};
    for (auto& ch : channels_) ch = ChannelState{};
    emit flatChanged();
    rotation_quarters_ = 0;
    flip_h_ = flip_v_ = false;
    current_mats_dirty_ = true;
    corners_valid_ = false;
    preview_ = {};
    preview_data_url_.clear();
    before_preview_url_.clear(); after_preview_url_.clear();
    solve_result_ = {};
    orientation_hint_.clear();
    emit sensorModeChanged();
    emit channelsChanged();
    emit previewChanged();
    emit cornersChanged();
    emit resultChanged();
    setStatus(m == ccm::SensorMode::kBayer
                  ? QStringLiteral("拜耳模式: 三张拍摄将 demosaic 后提取对应通道")
                  : QStringLiteral("单色模式: 三张拍摄按单通道灰度读取"));
}

void CcmCalibrationController::setAssumeLinearTif(bool v) {
    if (v == assume_linear_tif_) return;
    assume_linear_tif_ = v;
    emit assumeLinearTifChanged();
}

void CcmCalibrationController::setStatus(const QString& s) {
    if (s == status_) return;
    status_ = s;
    emit statusChanged();
}

void CcmCalibrationController::setBusy(bool b) {
    if (b == busy_) return;
    busy_ = b;
    emit busyChanged();
}

std::filesystem::path CcmCalibrationController::ToFsPath(const QString& url_or_path) {
    const QUrl url(url_or_path);
    const QString local = url.isLocalFile() ? url.toLocalFile() : url_or_path;
    return std::filesystem::path(local.toStdU16String());
}

std::filesystem::path CcmCalibrationController::calibrationDir() const {
    const auto *app = QCoreApplication::instance();
    QString base = app ? app->property("studioStatePath").toString() : QString{};
    if (base.isEmpty()) {
        base = QStandardPaths::isTestModeEnabled() && !qEnvironmentVariableIsEmpty("TRICHROME_TEST_STATE")
            ? qEnvironmentVariable("TRICHROME_TEST_STATE")
            : QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    }
    QDir dir(base);
    dir.mkpath(QStringLiteral("ccm"));
    return ToFsPath(dir.filePath(QStringLiteral("ccm")));
}

bool CcmCalibrationController::allChannelsLoaded() const {
    return channels_[0].loaded && channels_[1].loaded && channels_[2].loaded;
}

// ---------------------------------------------------------------------------
// 色卡定义
// ---------------------------------------------------------------------------

// ---------------------------------------------------------------------------
// IT8.7 / CGATS 透射测量数据解析
// ---------------------------------------------------------------------------
// 支持每张色卡随附的实测参考文件 (如 "SoftLoaf 24_000003_d50_2deg_it8.txt"):
//   - BEGIN_DATA_FORMAT 里声明列 (SAMPLE_ID, XYZ_X/Y/Z, LAB_*)
//   - SAMPLE_ID 形如 A1..D6, 字母=行 数字=列 (与卡面印刷一致)
//   - XYZ 为 0..100 标度
//   - ILLUMINATION_NAME D50 时做 Bradford 适配到 D65
//     (管线参考白是 D65, 不适配会引入系统性偏色)
//   - 白块 = Y 最大的块 (透射卡的最亮灰阶)
bool CcmCalibrationController::loadChartFromIt8(const std::filesystem::path& path) {
    QFile f(QString::fromStdU16String(path.u16string()));
    if (!f.open(QIODevice::ReadOnly)) {
        setStatus(QStringLiteral("无法打开 IT8 文件"));
        return false;
    }
    // 换行统一: Windows CRLF / 老 Mac CR → LF。
    // (不依赖 QIODevice::Text 的平台相关行为 — 跨平台读同一份
    //  CRLF 文件必须得到一致结果, "BEGIN_DATA\n" 才能命中)
    const QByteArray reference_bytes = f.readAll();
    QString text = QString::fromUtf8(reference_bytes);
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace(QLatin1Char('\r'), QLatin1Char('\n'));

    // 光源: 仅解析 ILLUMINATION_NAME 行自身的取值。
    // 不能全文搜索 "D65" — DESCRIPTOR/注释里出现该字样会被误判,
    // 静默跳过 Bradford 适配, 产生难以察觉的系统性偏色。
    // 本产品全部色卡按 D50 测量, 缺省即 D50 (做 D50→D65 适配)。
    bool is_d65 = false;
    {
        static const QRegularExpression illum_re(QStringLiteral(
            "(?m)^\\s*ILLUMINATION_NAME\\s+\"?([A-Za-z0-9_]+)\"?"));
        const QRegularExpressionMatch im = illum_re.match(text);
        if (im.hasMatch()) {
            const auto illuminant = im.captured(1).toUpper();
            if (illuminant != "D50" && illuminant != "D65") {
                setStatus(QStringLiteral("仅支持明确的 D50 / D65 XYZ 参考数据，不能猜测其他测量光源。"));
                return false;
            }
            is_d65 = im.captured(1).compare(QLatin1String("D65"),
                                            Qt::CaseInsensitive) == 0;
        }
    }

    // 列格式
    QStringList fields;
    {
        const int fmt_begin = text.indexOf(QLatin1String("BEGIN_DATA_FORMAT"));
        const int fmt_end = text.indexOf(QLatin1String("END_DATA_FORMAT"));
        if (fmt_begin < 0 || fmt_end < fmt_begin) {
            setStatus(QStringLiteral("IT8 文件缺少 DATA_FORMAT 段"));
            return false;
        }
        fields = text.mid(fmt_begin, fmt_end - fmt_begin)
                     .split(QRegularExpression(QStringLiteral("\\s+")),
                            Qt::SkipEmptyParts);
        fields.removeFirst();   // "BEGIN_DATA_FORMAT"
    }
    const int idx_id = int(fields.indexOf(QLatin1String("SAMPLE_ID")));
    const int idx_x = int(fields.indexOf(QLatin1String("XYZ_X")));
    const int idx_y = int(fields.indexOf(QLatin1String("XYZ_Y")));
    const int idx_z = int(fields.indexOf(QLatin1String("XYZ_Z")));
    if (idx_id < 0 || idx_x < 0 || idx_y < 0 || idx_z < 0) {
        setStatus(QStringLiteral("IT8 文件缺少 SAMPLE_ID / XYZ_X/Y/Z 列"));
        return false;
    }

    // 数据行
    struct Entry { int row; int col; std::array<double, 3> xyz; QString id; };
    std::vector<Entry> entries;
    QSet<QString> sample_ids;
    int max_row = 0, max_col = 0;
    // 注意: "END_DATA_FORMAT" 含 "END_DATA" 前缀, 必须从 BEGIN_DATA 之后
    // 搜索且带换行前缀, 否则会错误命中 FORMAT 段结束标记
    const int data_begin = text.indexOf(QLatin1String("BEGIN_DATA\n"));
    const int data_end = text.indexOf(QLatin1String("\nEND_DATA"),
                                      std::max(0, data_begin));
    if (data_begin < 0 || data_end < data_begin) {
        setStatus(QStringLiteral("IT8 文件缺少 DATA 段"));
        return false;
    }
    const QStringList lines =
        text.mid(data_begin, data_end - data_begin).split(QLatin1Char('\n'));
    static const QRegularExpression id_re(
        QStringLiteral("^([A-Za-z])(\\d+)$"));
    for (const QString& raw_line : lines) {
        const QString line = raw_line.trimmed();
        if (line.isEmpty() || line == QLatin1String("BEGIN_DATA") ||
            line.startsWith(QLatin1Char('#')))
            continue;
        const QStringList parts = line.split(
            QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
        if (parts.size() <= std::max({idx_id, idx_x, idx_y, idx_z})) {
            setStatus(QStringLiteral("IT8 数据行列数不足")); return false;
        }
        const QRegularExpressionMatch m = id_re.match(parts[idx_id]);
        if (!m.hasMatch()) { setStatus(QStringLiteral("IT8 色块编号必须为 A1、A2 等行列编号")); return false; }
        Entry e;
        e.id = parts[idx_id].toUpper();
        e.row = e.id.at(0).toLatin1() - 'A';
        e.col = m.captured(2).toInt() - 1;
        if(e.col < 0 || e.col >= 100 || sample_ids.contains(e.id)) {
            setStatus(QStringLiteral("IT8 色块编号重复或超出范围: %1").arg(e.id)); return false;
        }
        sample_ids.insert(e.id);
        const int xyz_fields[3]={idx_x,idx_y,idx_z};
        for(int c=0;c<3;++c) {
            bool ok=false; const double value=parts[xyz_fields[c]].toDouble(&ok);
            if(!ok || !std::isfinite(value) || value<0) {
                setStatus(QStringLiteral("IT8 色块 %1 的 XYZ 数值无效").arg(e.id)); return false;
            }
            e.xyz[c]=value/100.;
        }
        max_row = std::max(max_row, e.row);
        max_col = std::max(max_col, e.col);
        entries.push_back(std::move(e));
    }
    if (entries.empty()) {
        setStatus(QStringLiteral("IT8 文件没有有效的色块数据行"));
        return false;
    }

    const int rows = max_row + 1, cols = max_col + 1;
    const auto declared=QRegularExpression(QStringLiteral("(?m)^\\s*NUMBER_OF_SETS\\s+(\\d+)")).match(text);
    if(declared.hasMatch() && declared.captured(1).toInt()!=int(entries.size())) {
        setStatus(QStringLiteral("IT8 NUMBER_OF_SETS 与实际色块数量不符")); return false;
    }
    if (int(entries.size()) != rows * cols) {
        setStatus(QStringLiteral("IT8 色块数量 %1 与 %2×%3 布局不符")
                      .arg(entries.size()).arg(rows).arg(cols));
        return false;
    }

    ccm::ChartDefinition chart;
    chart.rows = rows;
    chart.cols = cols;
    chart.sample_ratio = 0.20;
    chart.patches.resize(size_t(rows * cols));
    // Bradford D50→D65 (光源为 D65 时恒等)
    const ccm::Mat3d adapt = is_d65
        ? ccm::Mat3d{1,0,0, 0,1,0, 0,0,1}
        : ccm::BradfordAdapt(ccm::kD50, ccm::kD65);
    double best_y = -1.0;
    int white_idx = 0;
    for (const Entry& e : entries) {
        const int i = e.row * cols + e.col;
        ccm::ChartPatch patch;
        patch.name = e.id.toStdString();
        patch.has_spectral = false;
        patch.xyz = ccm::MatMulVec(adapt, {e.xyz[0], e.xyz[1], e.xyz[2]});
        if (patch.xyz[1] > best_y) { best_y = patch.xyz[1]; white_idx = i; }
        chart.patches[size_t(i)] = std::move(patch);
    }
    chart.white_patch_index = white_idx;
    // 名称: 固定系列名 + 从文件名提取卡号 (若有)
    QString card_no;
    static const QRegularExpression no_re(QStringLiteral("(\\d{6})"));
    const QRegularExpressionMatch no_m =
        no_re.match(QFileInfo(QString::fromStdU16String(path.u16string()))
                        .completeBaseName());
    if (no_m.hasMatch()) card_no = QStringLiteral(" · No.") + no_m.captured(1);
    chart.name = (QStringLiteral("Color Transmission Target %1%2")
                      .arg(rows * cols).arg(card_no)).toStdString();

    if (!chart.valid()) {
        setStatus(QStringLiteral("IT8 色卡定义无效"));
        return false;
    }
    chart.sample_mean = chart_.sample_mean; // Keep the user's choice when loading another reference.
    chart_ = std::move(chart);
    chart_reference_bytes_ = reference_bytes;
    chart_reference_name_ = QString::fromStdU16String(path.filename().u16string());
    chart_loaded_ = true;
    solve_result_ = {};
    orientation_hint_.clear();
    emit chartChanged();
    emit cornersChanged();
    emit resultChanged();
    setStatus(QStringLiteral("已载入透射测量数据: %1 (%2×%3, 白块 %4%5)")
                  .arg(chartName()).arg(rows).arg(cols)
                  .arg(QString::fromStdString(
                      chart_.patches[size_t(white_idx)].name))
                  .arg(is_d65 ? QString()
                              : QStringLiteral(", D50→D65 已适配")));
    return true;
}

bool CcmCalibrationController::loadChartDefinition(const QString& file_url_or_path) {
    const std::filesystem::path path = ToFsPath(file_url_or_path);
    // IT8.7 / CGATS 透射测量数据 (每张卡随附的 TXT) 走专用解析
    const QString ext = QFileInfo(
        QString::fromStdU16String(path.u16string())).suffix().toLower();
    if (ext == QLatin1String("txt") || ext == QLatin1String("it8") ||
        ext == QLatin1String("cgats"))
        return loadChartFromIt8(path);
    QFile f(QString::fromStdU16String(path.u16string()));
    if (!f.open(QIODevice::ReadOnly)) {
        setStatus(QStringLiteral("无法打开色卡文件"));
        return false;
    }
    QJsonParseError perr{};
    const QByteArray reference_bytes = f.readAll();
    const QJsonDocument doc = QJsonDocument::fromJson(reference_bytes, &perr);
    if (!doc.isObject()) {
        setStatus(QStringLiteral("色卡 JSON 解析失败: %1").arg(perr.errorString()));
        return false;
    }
    const QJsonObject o = doc.object();
    ccm::ChartDefinition chart;
    chart.name = o.value(QLatin1String("name"))
                     .toString(QStringLiteral("未命名色卡")).toStdString();
    chart.rows = o.value(QLatin1String("rows")).toInt(4);
    chart.cols = o.value(QLatin1String("cols")).toInt(6);
    chart.white_patch_index = o.value(QLatin1String("white_patch_index")).toInt(18);
    chart.sample_ratio = o.value(QLatin1String("sample_ratio")).toDouble(0.20);
    if (o.contains(QLatin1String("patch_area"))) {
        const QJsonObject a = o.value(QLatin1String("patch_area")).toObject();
        chart.patch_area = cv::Rect2d(a.value(QLatin1String("x")).toDouble(0.0),
                                      a.value(QLatin1String("y")).toDouble(0.0),
                                      a.value(QLatin1String("w")).toDouble(1.0),
                                      a.value(QLatin1String("h")).toDouble(1.0));
    }
    const QString ref_type = o.value(QLatin1String("reference_type"))
                                 .toString(QStringLiteral("spectral"));
    for (const QJsonValue& pv : o.value(QLatin1String("patches")).toArray()) {
        const QJsonObject po = pv.toObject();
        ccm::ChartPatch patch;
        patch.name = po.value(QLatin1String("name")).toString().toStdString();
        if (ref_type == QLatin1String("spectral")) {
            for (const QJsonValue& v : po.value(QLatin1String("spectral")).toArray())
                patch.spectral.push_back(v.toDouble());
            patch.has_spectral = !patch.spectral.empty();
        } else {
            const QJsonArray xyz = po.value(QLatin1String("xyz")).toArray();
            if (xyz.size() == 3)
                patch.xyz = {xyz[0].toDouble(), xyz[1].toDouble(), xyz[2].toDouble()};
        }
        chart.patches.push_back(std::move(patch));
    }
    if (!chart.valid()) {
        setStatus(QStringLiteral("色卡定义无效: 色块数量 %1 ≠ %2×%3")
                      .arg(chart.patches.size()).arg(chart.rows).arg(chart.cols));
        return false;
    }
    chart.sample_mean = chart_.sample_mean; // Keep the user's choice when loading another reference.
    chart_ = std::move(chart);
    chart_reference_bytes_ = reference_bytes;
    chart_reference_name_ = QString::fromStdU16String(path.filename().u16string());
    chart_loaded_ = true;
    solve_result_ = {};
    orientation_hint_.clear();
    emit chartChanged();
    emit cornersChanged();
    emit resultChanged();
    setStatus(QStringLiteral("色卡已载入: %1 (%2×%3)")
                  .arg(chartName()).arg(chart_.rows).arg(chart_.cols));
    return true;
}

QStringList CcmCalibrationController::builtinChartFiles() const {
    QStringList result;
    const QStringList candidates = {
        QCoreApplication::applicationDirPath() + QStringLiteral("/charts"),
        QCoreApplication::applicationDirPath() + QStringLiteral("/../Resources/charts"),
    };
    for (const QString& dir_path : candidates) {
        QDir dir(dir_path);
        if (!dir.exists()) continue;
        for (const QFileInfo& fi :
             dir.entryInfoList({QStringLiteral("*.json")}, QDir::Files, QDir::Name)) {
            // chart_template.json is documentation for authoring custom charts,
            // not a complete chart definition.  Do not offer it as the default
            // built-in chart because the UI automatically opens the first item.
            if (fi.completeBaseName().contains(QStringLiteral("template"),
                                                Qt::CaseInsensitive))
                continue;
            // 本产品的透射色卡排在最前, 作为对话框打开时的默认色卡
            if (fi.completeBaseName().contains(QStringLiteral("transmission"),
                                               Qt::CaseInsensitive))
                result.push_front(fi.absoluteFilePath());
            else
                result.push_back(fi.absoluteFilePath());
        }
        if (!result.isEmpty()) break;
    }
    return result;
}

QString CcmCalibrationController::chartName() const {
    return QString::fromStdString(chart_.name);
}

// ---------------------------------------------------------------------------
// 图像载入 (单色/拜耳分支)
// ---------------------------------------------------------------------------

cv::Mat CcmCalibrationController::decodeToMonoLinear(
    const std::filesystem::path& path, int channel, QString* err) const {
    const bool is_raw = LooksLikeRaw(path);

    if (sensor_mode_ == ccm::SensorMode::kMono) {
        if (is_raw) {
            const ImageBuf buf = DecodeLinear(path, /*force_mono=*/true,
                                              DecodeMode::kExport);
            if (buf.empty()) { if (err) *err = QStringLiteral("RAW 解码失败"); return {}; }
            return buf.data;
        }
        if (assume_linear_tif_) {
            // 工业相机线性 TIF: 直读, 不做 sRGB 反变换。
            // QFile→imdecode: Windows 中文路径安全
            QFile imgf(QString::fromStdU16String(path.u16string()));
            if (!imgf.open(QIODevice::ReadOnly)) {
                if (err) *err = QStringLiteral("图像文件无法打开");
                return {};
            }
            const QByteArray bytes = imgf.readAll();
            const cv::Mat raw_bytes(1, int(bytes.size()), CV_8U,
                                    const_cast<char*>(bytes.constData()));
            cv::Mat input = cv::imdecode(raw_bytes, cv::IMREAD_UNCHANGED);
            if (input.empty()) { if (err) *err = QStringLiteral("图像解码失败"); return {}; }
            cv::Mat f32;
            const double scale = input.depth() == CV_8U    ? 1.0 / 255.0
                                 : input.depth() == CV_16U ? 1.0 / 65535.0
                                                           : 1.0;
            input.convertTo(f32, CV_32F, scale);
            if (f32.channels() != 1) {
                if (err) *err = QStringLiteral("单色模式要求单通道图像, 实际 %1 通道")
                                    .arg(f32.channels());
                return {};
            }
            return f32;
        }
        const ImageBuf buf = DecodeLinear(path, /*force_mono=*/true,
                                          DecodeMode::kExport);
        if (buf.empty()) { if (err) *err = QStringLiteral("图像解码失败"); return {}; }
        return buf.data;
    }

    // 拜耳: demosaic RGB 后取该拍摄对应的通道 (与合成管线一致)
    const ImageBuf buf = DecodeLinear(path, /*force_mono=*/false,
                                      DecodeMode::kExport);
    if (buf.empty() || buf.data.channels() != 3) {
        if (err) *err = QStringLiteral("拜耳图像解码失败");
        return {};
    }
    cv::Mat mono;
    cv::extractChannel(buf.data, mono, channel);
    return mono;
}

void CcmCalibrationController::loadTriplet(const QStringList& paths, bool flat, const QString& order) {
    using channel_assignment::namedChannel;
    using channel_assignment::dominantChannel;
    if(busy_ || (flat && !allChannelsLoaded())) return;
    // Repeated failures still need feedback even when statusText is unchanged.
    const auto reject = [this, flat](const QString& reason) {
        setStatus(reason);
        emit captureFailed(flat);
    };
    const bool single=input_kind_!="tri";
    if(single && paths.size()!=1) { reject("请选择一张相机 RAW");return; }
    if(!single && paths.size()!=3) { reject("请一次选中 R、G、B 三张 RAW 文件"); return; }
    QStringList files;
    for(const auto& p:paths) {
        auto file=QFileInfo(QString::fromStdU16String(ToFsPath(p).u16string())).canonicalFilePath();
        if(file.isEmpty() || !LooksLikeRaw(ToFsPath(file)) || files.contains(file) ||
           (flat && chart_paths_.contains(file))) {
            reject(single ? (flat ? "请选择一张光源 RAW，不能使用色卡原图" : "请选择一张相机 RAW")
                          : "请选择三张不同的相机 RAW，光源图不能使用色卡原图"); return;
        }
        files.append(file);
    }
    if(order.isEmpty()) {
        QCollator collator;
        collator.setNumericMode(true);
        std::sort(files.begin(),files.end(),collator);
    } else if(order.size()!=3 || !order.contains('R') || !order.contains('G') || !order.contains('B')) {
        reject("请确认 RGB 顺序"); return;
    }

    struct Batch {
        std::array<ChannelState,3> channels{};
        ccm::Mat3d camera{};
        Fields maps{};
        std::array<QJsonObject,3> metadata{};
        QStringList assigned{"","",""};
        QString error;
        bool ask=false;
        bool nativeFallback=false;
    };
    const auto job=std::make_shared<Batch>();
    const QString mode=sensorMode();
    const QStringList roles{"red","green","blue"};
    QJsonArray refs;
    if(flat) for(int c=0;c<3;++c) {
        auto ref=channels_[c].source_metadata;
        ref["role"]=roles[c];
        // Flat maps contain relative gains, not an exposure reference.
        // Allow shutter bracketing of the empty illuminant only.
        if(flat)ref.remove("exposure_seconds");
        refs.append(ref);
    }
    const auto expected=flat?channels_[0].original.size():cv::Size{};
    setBusy(true);
    setStatus(flat?"正在读取光源图…":"正在读取色卡图…");
    auto worker=QThread::create([job,files,order,flat,mode,refs,roles,expected,single] {
        try {
            const bool mono=mode=="mono";
            auto size=expected;
            cv::Mat singleRGB;
            QJsonObject singleInfo;
            if(single) {
                const auto path=ToFsPath(files.front());
                DecodeOptions opts;
                double viewScale=1.;
                if(!flat){
                    opts.cameraToSrgb=&job->camera;
                    opts.cameraViewScale=&viewScale;
                }
                singleRGB=DecodeLinear(path,false,DecodeMode::kExport,opts).data;
                if(!flat&&cv::norm(cv::Mat(job->camera))<1e-8){
                    // Unknown cameras must still be able to build a measured CCM.
                    job->nativeFallback=true;
                    job->camera={1,0,0,0,1,0,0,0,1};
                    viewScale=1.;
                }
                if(!flat)for(double& v:job->camera)v*=viewScale;
                singleInfo=ReadCaptureJson(path);
            }
            for(int i=0;i<3;++i) {
                const QString& entry=files[single?0:i];
                const auto path=ToFsPath(entry);
                int c=single?i:order.isEmpty()?namedChannel(files[i]):int(QStringLiteral("RGB").indexOf(order[i]));
                if(c==-2 || (mono && c<0)) { job->ask=true; return; }
                cv::Mat plane;
                {
                    ImageBuf image;
                    if(single) image.data=singleRGB;
                    else image=DecodeLinear(path,mono,DecodeMode::kExport);
                    if(image.empty() || image.data.type()!=(mono?CV_32FC1:CV_32FC3)) {
                        job->error="RAW 解码失败，请检查传感器选择："+QFileInfo(entry).fileName(); return;
                    }
                    if(size.empty()) size=image.data.size();
                    if(size!=image.data.size()) { job->error="色卡与光源图的像素尺寸必须一致"; return; }
                    if(!single && order.isEmpty() && !mono) {
                        const int guess=dominantChannel(image.data);
                        if(c<0) c=guess;
                        else if(guess>=0 && guess!=c) { job->ask=true; return; }
                    }
                    if(c<0 || !job->assigned[c].isEmpty()) { job->ask=true; return; }
                    if(mono) plane=image.data;
                    else cv::extractChannel(image.data,plane,c);
                }
                job->assigned[c]=entry;
                job->metadata[c]=single?singleInfo:ReadCaptureJson(path);
                job->metadata[c]["role"]=roles[c];
                if(flat) {
                    job->maps[c]=chartfield::measured(plane);
                    if(job->maps[c].empty()) {
                        cv::Mat overview;
                        cv::resize(plane,overview,{384,256},0,0,cv::INTER_AREA);
                        double lo,hi;cv::minMaxLoc(overview,&lo,&hi);
                        const auto saturation=100.*cv::countNonZero(plane>=.995f)/plane.total();
                        job->error=QStringLiteral("%1 flat rejected · min %2% · max %3% · ≥99.5%: %4%")
                            .arg(QChar("RGB"[c])).arg(lo*100,0,'f',1).arg(hi*100,0,'f',1).arg(saturation,0,'f',3);
                        return;
                    }
                } else {
                    auto& ch=job->channels[c];
                    ch.loaded=true;
                    ch.original=std::move(plane);
                    ch.source_metadata=job->metadata[c];
                    const int edge=std::max(size.width,size.height);
                    if(edge<=kPreviewMaxEdge) ch.preview_source=ch.original;
                    else {
                        const double scale=double(kPreviewMaxEdge)/edge;
                        cv::resize(ch.original,ch.preview_source,{},scale,scale,cv::INTER_AREA);
                    }
                }
            }
            if(flat) {
                QJsonArray captures;
                for(const auto& m:job->metadata) captures.append(m);
                if(!ValidateCalibrationCaptures({{"sensor_mode",mode},{"sources",refs},{"require_roi",true}},captures,mode,&job->error))
                    return;
            } else {
                Fields overview;
                for(int c=0;c<3;++c) overview[c]=job->channels[c].preview_source;
                job->maps=chartfield::estimate(overview);
            }
        } catch(const std::exception& e) {
            job->error=QStringLiteral("读取失败：%1").arg(QString::fromUtf8(e.what()));
        } catch(...) { job->error=single?"读取失败，请重新选择一张 RAW":"读取失败，请重新选择三张 RAW"; }
    });
    worker->setParent(this);
    connect(worker,&QThread::finished,this,[this,job,flat,files,reject] {
        setBusy(false);
        if(job->ask) { setStatus("请确认通道顺序"); emit orderRequired(files,flat); return; }
        if(!job->error.isEmpty()) { reject(job->error); return; }
        if(flat) {
            flat_paths_=job->assigned;
            measured_maps_=std::move(job->maps);
            flat_metadata_=job->metadata;
            flat_mode_="measured";
            refreshFlat();
        } else {
            clearFlat();
            chart_paths_=job->assigned;
            channels_=std::move(job->channels);
            chart_camera_=job->camera;
            estimated_maps_=std::move(job->maps);
            flat_mode_="auto";
            flip_h_=flip_v_=false; rotation_quarters_=0;
            current_mats_dirty_=true;
            resetCorners();
            emit channelsChanged(); emit flatChanged();
        }
        if(job->nativeFallback){
            setStatus("缺少相机颜色矩阵，暂用传感器原色预览，可继续分析");return;
        }
        setStatus(flat ? (input_kind_=="tri"?"已应用 RGB 实拍平场":"已应用实拍平场") : flatActive() ? "已根据外围灯板估算平场" :
                  "外围灯板信息不足，已跳过自动平场。可载入光源图");
    });
    connect(worker,&QThread::finished,worker,&QObject::deleteLater);
    worker->start();
}

bool CcmCalibrationController::loadChannelImage(int channel,
                                                const QString& file_url_or_path) {
    if (channel < 0 || channel > 2) return false;
    if (!LooksLikeRaw(ToFsPath(file_url_or_path))) {
        setStatus(QStringLiteral("三通道色卡校准需要三张相机 RAW 文件，不支持普通 TIFF。"));
        return false;
    }
    setBusy(true);
    QString err;
    cv::Mat mono = decodeToMonoLinear(ToFsPath(file_url_or_path), channel, &err);
    if (mono.empty()) {
        setBusy(false);
        setStatus(QStringLiteral("通道 %1 载入失败: %2")
                      .arg(QChar("RGB"[channel])).arg(err));
        return false;
    }
    // 三张分辨率必须一致 (三色法同机位拍摄)
    for (int i = 0; i < 3; ++i) {
        if (i == channel || !channels_[size_t(i)].loaded) continue;
        if (channels_[size_t(i)].original.size() != mono.size()) {
            setBusy(false);
            setStatus(QStringLiteral(
                "通道 %1 分辨率 %2×%3 与已载入通道不一致, 请确认三张来自同一机位")
                          .arg(QChar("RGB"[channel]))
                          .arg(mono.cols).arg(mono.rows));
            return false;
        }
    }
    chart_paths_.clear(); clearFlat(); emit flatChanged();
    channels_[size_t(channel)].original = std::move(mono);
    channels_[size_t(channel)].loaded = true;
    ChannelState& loaded_channel = channels_[size_t(channel)];
    loaded_channel.source_metadata = ReadCaptureJson(ToFsPath(file_url_or_path));
    const int preview_edge = std::max(loaded_channel.original.cols,
                                      loaded_channel.original.rows);
    if (preview_edge > kPreviewMaxEdge) {
        const double scale = double(kPreviewMaxEdge) / preview_edge;
        cv::resize(loaded_channel.original, loaded_channel.preview_source,
                   cv::Size(std::max(1, int(std::lround(
                                loaded_channel.original.cols * scale))),
                            std::max(1, int(std::lround(
                                loaded_channel.original.rows * scale)))),
                   0, 0, cv::INTER_AREA);
    } else {
        // 共享只读像素，不额外复制；方向操作始终写入独立目标矩阵。
        loaded_channel.preview_source = loaded_channel.original;
    }
    loaded_channel.preview_white = 1.0f; // No image-content channel normalization.
    loaded_channel.current.release();
    current_mats_dirty_ = true;
    solve_result_ = {};
    orientation_hint_.clear();
    rebuildPreview();
    if (allChannelsLoaded() && !corners_valid_) resetCorners();
    setBusy(false);
    emit channelsChanged();
    emit previewChanged();
    emit cornersChanged();
    emit resultChanged();
    setStatus(allChannelsLoaded()
                  ? QStringLiteral("三通道已齐, 请调整方向并对齐角点")
                  : QStringLiteral("通道 %1 已载入").arg(QChar("RGB"[channel])));
    return true;
}

// ---------------------------------------------------------------------------
// 方向变换
// ---------------------------------------------------------------------------

const CcmCalibrationController::Fields& CcmCalibrationController::activeMaps() const {
    if(flat_mode_=="measured" || filmFlatEnabled()) return measured_maps_;
    if(flat_mode_=="auto") return estimated_maps_;
    return no_maps_;
}
void CcmCalibrationController::clearFlat() {
    flat_mode_="off"; estimated_maps_={}; measured_maps_={};
    flat_metadata_={}; flat_paths_.clear();
}
QVariantList CcmCalibrationController::channelFiles() const {
    // List physical captures, not the three colour planes extracted from one RAW.
    QVariantList rows;
    const bool tri=input_kind_=="tri";
    for(int c=0;c<(tri?3:1);++c) {
        rows.append(QVariantMap{
            {"role",tri?QString(QChar("RGB"[c])):input_kind_},
            {"chart",channels_[c].source_metadata["filename"].toString(QFileInfo(chart_paths_.value(c)).fileName())},
            {"flat",flat_metadata_[c]["filename"].toString(QFileInfo(flat_paths_.value(c)).fileName())}
        });
    }
    return rows;
}
void CcmCalibrationController::refreshFlat() {
    for(auto& ch:channels_) ch.current.release();
    current_mats_dirty_=true;
    solve_result_={}; orientation_hint_.clear(); setStatus({});
    emit flatChanged(); emit resultChanged();
}
void CcmCalibrationController::setFlatMode(const QString& mode) {
    if(busy_ || !allChannelsLoaded() || mode==flat_mode_) return;
    const bool measured=mode=="measured" || mode=="measured_film";
    if(mode!="auto" && mode!="off" && !(measured && hasMeasuredFlat())) return;
    if(measured && (flat_mode_=="measured" || filmFlatEnabled())) {
        // Sampling is identical. Only the film side of the comparison changes.
        flat_mode_=mode;
        emit flatChanged();
        rebuildPreview(); emit previewChanged();
        return;
    }
    flat_mode_=mode; refreshFlat();
}

ccm::ChannelSamples CcmCalibrationController::sampleChannel(int c) const {
    if(flatActive()) {
        // Gains below unity must not conceal saturation in a source patch.
        auto check=ccm::SampleChannel(chart_,ApplyOrientation(channels_[c].original,
                                       flip_h_,flip_v_,rotation_quarters_),corners_);
        if(!check.ok) return check;
    }
    return ccm::SampleChannel(chart_,channels_[c].current,corners_);
}

void CcmCalibrationController::rebuildCurrentMats() {
    for (int c=0;c<3;++c) {
        auto& ch=channels_[c];
        if (!ch.loaded) continue;
        ch.current.release();
        ch.current = ApplyOrientation(chartfield::apply(ch.original,activeMaps()[c]), flip_h_, flip_v_,
                                      rotation_quarters_);
    }
    current_mats_dirty_ = false;
}

cv::Size CcmCalibrationController::currentImageSize() const {
    for (const auto& ch : channels_) {
        if (!ch.loaded) continue;
        if ((rotation_quarters_ & 1) != 0)
            return cv::Size(ch.original.rows, ch.original.cols);
        return ch.original.size();
    }
    return {};
}

void CcmCalibrationController::transformChart(ChartTransform action) {
    const cv::Size size = currentImageSize();
    if (busy_ || size.empty()) return;
    const double xmax = size.width - 1, ymax = size.height - 1;
    // Reorder the transformed vertices so A1 stays at the displayed top left.
    // The underlying OpenCV pipeline flips sensor axes BEFORE rotation.
    const auto old = corners_;
    for (int i = 0; corners_valid_ && i < 4; ++i) {
        const auto& p = old[i];
        switch (action) {
        case ChartTransform::CW:  corners_[(i+1)%4] = {ymax-p.y,p.x}; break;
        case ChartTransform::CCW: corners_[(i+3)%4] = {p.y,xmax-p.x}; break;
        case ChartTransform::H:   corners_[i^1] = {xmax-p.x,p.y}; break;
        case ChartTransform::V:   corners_[i^3] = {p.x,ymax-p.y}; break;
        }
    }
    if (action == ChartTransform::CW || action == ChartTransform::CCW)
        rotation_quarters_ = (rotation_quarters_ + (action==ChartTransform::CW ? 1 : 3)) % 4;
    else if ((action==ChartTransform::H) != bool(rotation_quarters_ & 1))
        flip_h_ = !flip_h_;
    else
        flip_v_ = !flip_v_;
    current_mats_dirty_ = true;
    solve_result_ = {};
    orientation_hint_.clear();
    setStatus({});
    emit cornersChanged();
    emit resultChanged(); // Connected once to preview regeneration.
}

void CcmCalibrationController::rotateClockwise() { transformChart(ChartTransform::CW); }
void CcmCalibrationController::rotateCounterClockwise() { transformChart(ChartTransform::CCW); }
void CcmCalibrationController::flipHorizontal() { transformChart(ChartTransform::H); }
void CcmCalibrationController::flipVertical() { transformChart(ChartTransform::V); }

ccm::Vec3d CcmCalibrationController::displayRgb(const ccm::Vec3d& native,bool corrected)const {
    // A fitted profile already includes its balance; never stack camera WB on it.
    if(corrected)return ccm::Evaluate(solve_result_.matrix,solve_result_.roots,native);
    return input_kind_=="tri"?native:ccm::MatMulVec(chart_camera_,native);
}

void CcmCalibrationController::rebuildPreview() {
    // 至少一张时给单/双通道灰度合成; 三张齐给全彩
    const cv::Mat* any = nullptr;
    for (const auto& ch : channels_) {
        if (ch.loaded) { any = &ch.preview_source; break; }
    }
    if (!any) { preview_ = {}; preview_data_url_.clear(); return; }
    const cv::Size full_size = currentImageSize();
    const int full_edge = std::max(full_size.width, full_size.height);
    preview_scale_ = full_edge > kPreviewMaxEdge
                         ? double(kPreviewMaxEdge) / full_edge
                         : 1.0;

    // The chart's pre-fit sample view may show chart-only illumination
    // correction. Once solved, compare the actual OFF and ON film pipelines.
    before_preview_url_.clear();
    after_preview_url_.clear();
    const auto& transfer = PreviewGammaLut();
    for (int side=0; side<(solve_result_.ok ? 2 : 1); ++side) {
        const bool corrected = side==1;
        const bool apply_field = solve_result_.ok ? (corrected && filmFlatEnabled()) : flatActive();
        Fields small;
        cv::Size size;
        for (int c=0;c<3;++c) {
            if (!channels_[c].loaded) continue;
            const auto& source=channels_[c].preview_source;
            small[c]=ApplyOrientation(apply_field ? chartfield::apply(source,activeMaps()[c]) : source,
                                      flip_h_,flip_v_,rotation_quarters_);
            size=small[c].size();
        }
        QImage img(size.width,size.height,QImage::Format_RGB888);
        if (img.isNull()) { preview_={}; preview_data_url_.clear(); return; }
        for (int y=0;y<size.height;++y) {
            auto* dst=img.scanLine(y);
            std::array<const float*,3> rows{};
            for (int c=0;c<3;++c) if(!small[c].empty()) rows[c]=small[c].ptr<float>(y);
            for (int x=0;x<size.width;++x) {
                ccm::Vec3d native{};
                for(int c=0;c<3;++c) if(rows[c]) native[c]=rows[c][x];
                const auto rgb=displayRgb(native,corrected);
                for(int c=0;c<3;++c) {
                    const double v=std::isfinite(rgb[c]) ? std::clamp(rgb[c],0.,1.) : 0.;
                    dst[3*x+c]=transfer[size_t(std::lround(v*(transfer.size()-1)))];
                }
            }
        }
        img.setColorSpace(QColorSpace::SRgb);
        const auto url=ImageToDataUrl(img);
        if(corrected) after_preview_url_=url;
        else before_preview_url_=url;
        if(!solve_result_.ok || corrected==corrected_preview_) {
            preview_=img;
            preview_data_url_=url;
        }
    }
    if(!solve_result_.ok) after_preview_url_=before_preview_url_;
}

// ---------------------------------------------------------------------------
// 角点与色块叠加
// ---------------------------------------------------------------------------

void CcmCalibrationController::resetCorners() {
    const cv::Size size = currentImageSize();
    if (size.empty()) { corners_valid_ = false; return; }
    const double w = size.width, h = size.height;
    corners_ = {cv::Point2d(w * 0.1, h * 0.1), cv::Point2d(w * 0.9, h * 0.1),
                cv::Point2d(w * 0.9, h * 0.9), cv::Point2d(w * 0.1, h * 0.9)};
    corners_valid_ = true;
    solve_result_ = {};
    orientation_hint_.clear();
    emit resultChanged();
    emit cornersChanged();
}

void CcmCalibrationController::setCorner(int corner, double nx, double ny) {
    if(!std::isfinite(nx) || !std::isfinite(ny)) return;
    if (corner < 0 || corner > 3 || !corners_valid_) return;
    const cv::Size size = currentImageSize();
    if (size.empty()) return;
    const cv::Point2d next(std::clamp(nx*size.width,0.0,double(size.width-1)),
                           std::clamp(ny*size.height,0.0,double(size.height-1)));
    if (cv::norm(next-corners_[size_t(corner)]) < 1e-7) return;
    corners_[size_t(corner)]=next;
    // Only invalidate a solved pair once. Subsequent moves update geometry only.
    if (solve_result_.ok) {
        solve_result_={}; orientation_hint_.clear(); setStatus({});
        emit resultChanged();
    }
    emit cornersChanged();
}

// Project grid boundaries with the same unit-square homography as patch centres.
// Endpoints are normalized, so Qt can pan/zoom without recomputing the transform.
QVariantList CcmCalibrationController::gridLines() const {
    QVariantList lines;
    const auto size=currentImageSize();
    if (!chart_loaded_ || !corners_valid_ || size.empty()) return lines;
    const cv::Point2f unit[]={{0,0},{1,0},{1,1},{0,1}};
    cv::Point2f dst[4];
    for(int i=0;i<4;++i) dst[i]=cv::Point2f(corners_[i]);
    const auto H=cv::getPerspectiveTransform(unit,dst);
    const auto& a=chart_.patch_area;
    std::vector<cv::Point2f> points, projected;
    for(int i=0;i<=chart_.cols;++i) {
        const double u=a.x+a.width*i/chart_.cols;
        points.emplace_back(u,a.y); points.emplace_back(u,a.y+a.height);
    }
    for(int i=0;i<=chart_.rows;++i) {
        const double v=a.y+a.height*i/chart_.rows;
        points.emplace_back(a.x,v); points.emplace_back(a.x+a.width,v);
    }
    cv::perspectiveTransform(points,projected,H);
    for(const auto& p:projected) {
        if(!std::isfinite(p.x)||!std::isfinite(p.y)||p.x<-.5||p.y<-.5||
           p.x>size.width+.5||p.y>size.height+.5) return {};
        lines.append(QPointF(p.x/size.width,p.y/size.height));
    }
    return lines;
}

// Sample a tiny native-resolution crop, not the 1600 px overview. Invert rotation
// before flips to avoid building three full-size oriented copies during a drag.
QString CcmCalibrationController::cornerDetail(int corner) const {
    if(!allChannelsLoaded() || !corners_valid_ || corner<0 || corner>=4) return {};
    constexpr int side=81;
    QImage img(side,side,QImage::Format_RGB888);
    img.fill(QColor(33,35,38));
    const auto& origin=corners_[corner];
    const auto& src=channels_[0].original;
    const auto& gamma=PreviewGammaLut();
    const bool corrected=solve_result_.ok&&corrected_preview_;
    const bool field=solve_result_.ok?(corrected&&filmFlatEnabled()):flatActive();
    const auto& maps=activeMaps();
    for(int y=0;y<side;++y) {
        auto* row=img.scanLine(y);
        for(int x=0;x<side;++x) {
            const int u=int(std::lround(origin.x))+x-side/2;
            const int v=int(std::lround(origin.y))+y-side/2;
            int sx=u,sy=v;
            switch(rotation_quarters_) {
                case 1: sx=v; sy=src.rows-1-u; break;
                case 2: sx=src.cols-1-u; sy=src.rows-1-v; break;
                case 3: sx=src.cols-1-v; sy=u; break;
            }
            if(flip_h_) sx=src.cols-1-sx;
            if(flip_v_) sy=src.rows-1-sy;
            if(sx<0||sx>=src.cols||sy<0||sy>=src.rows) continue;
            ccm::Vec3d native{};
            for(int c=0;c<3;++c) {
                native[c]=channels_[c].original.at<float>(sy,sx);
                const auto& map=maps[c];
                if(!field||map.empty())continue;
                // Match resize(INTER_LINEAR)'s pixel centres, without allocating
                // three full-size gain maps every time a corner moves.
                const double u0=std::clamp((sx+.5)*map.cols/src.cols-.5,0.,map.cols-1.);
                const double v0=std::clamp((sy+.5)*map.rows/src.rows-.5,0.,map.rows-1.);
                const int i=int(u0),j=int(v0),next=std::min(i+1,map.cols-1);
                const auto sample=[&](int r){
                    return std::lerp(map.at<float>(r,i),map.at<float>(r,next),u0-i);
                };
                native[c]*=std::lerp(sample(j),sample(std::min(j+1,map.rows-1)),v0-j);
            }
            const auto rgb=displayRgb(native,corrected);
            for(int c=0;c<3;++c){
                const double value=std::isfinite(rgb[c])?std::clamp(rgb[c],0.,1.):0.;
                row[3*x+c]=gamma[size_t(std::lround(value*4095))];
            }
        }
    }
    QByteArray bytes; QBuffer buffer(&bytes); buffer.open(QIODevice::WriteOnly);
    if(!img.save(&buffer,"PNG")) return {};
    return QStringLiteral("data:image/png;base64,")+QString::fromLatin1(bytes.toBase64());
}

QVariantList CcmCalibrationController::cornerPoints() const {
    QVariantList out;
    if (!corners_valid_) return out;
    const cv::Size size = currentImageSize();
    if (size.empty()) return out;
    for (const auto& p : corners_)
        out.push_back(QPointF(p.x / size.width, p.y / size.height));
    return out;
}

QVariantList CcmCalibrationController::cornerLabels() const {
    // 每个角点应对齐的目标色块 (角落最近的块): TL/TR/BR/BL
    QVariantList out;
    if (!chart_loaded_) {
        for (int i = 0; i < 4; ++i) out.push_back(QString());
        return out;
    }
    const int R = chart_.rows, C = chart_.cols;
    const std::array<int, 4> idx = {0, C - 1, R * C - 1, (R - 1) * C};
    for (int corner = 0; corner < 4; ++corner) {
        const int i = idx[size_t(corner)];
        const auto rgb = ccm::PatchDisplaySrgb8(chart_, i);
        QVariantMap m;
        m[QStringLiteral("name")] =
            QString::fromStdString(chart_.patches[size_t(i)].name);
        m[QStringLiteral("color")] = QStringLiteral("#%1%2%3")
            .arg(rgb[0], 2, 16, QLatin1Char('0'))
            .arg(rgb[1], 2, 16, QLatin1Char('0'))
            .arg(rgb[2], 2, 16, QLatin1Char('0'));
        out.push_back(m);
    }
    return out;
}

// 采样窗口大小: 叠加方块实时反映实际采样区域。
// 修改后旧的分析结果作废 (采样范围变了)。
void CcmCalibrationController::setSampleRatio(double v) {
    if(!std::isfinite(v)) return;
    const double clamped = std::clamp(v, 0.10, 0.80);
    if (std::abs(clamped - chart_.sample_ratio) < 1e-4) return;
    chart_.sample_ratio = clamped;
    solve_result_ = {};
    orientation_hint_.clear();
    emit cornersChanged();
    emit resultChanged();
}

void CcmCalibrationController::setCalibrationMode(int mode) {
    if(busy_ || mode<0 || mode>2 || mode==calibrationMode()) return;
    fit_mode_=static_cast<ccm::FitMode>(mode);
    solve_result_={};
    orientation_hint_.clear();
    setStatus({});
    emit calibrationModeChanged();
    emit resultChanged();
}

void CcmCalibrationController::setSampleMean(bool enabled) {
    if(chart_.sample_mean==enabled) return;
    chart_.sample_mean=enabled; solve_result_={}; orientation_hint_.clear();
    emit cornersChanged(); emit resultChanged();
}

void CcmCalibrationController::setLightReference(const QString& value) {
    if(value!="blank_light" && value!="orange_base_light" && value!="custom") return;
    if(light_reference_==value) return;
    light_reference_=value;
    emit setupNotesChanged();
}

QVariantList CcmCalibrationController::patchOverlay() const {
    // 24 块: 归一化中心 + 参考显示色 (半透明叠加用) + 名称
    QVariantList out;
    if (!chart_loaded_ || !corners_valid_) return out;
    const cv::Size size = currentImageSize();
    if (size.empty()) return out;
    const auto centers = ccm::PatchCentersFromCorners(chart_, corners_);
    const double pitch = ccm::MinPatchPitchPx(chart_, centers);
    for (int i = 0; i < chart_.patch_count(); ++i) {
        const auto rgb = ccm::PatchDisplaySrgb8(chart_, i);
        QVariantMap m;
        const int half=std::max(1,int(pitch*std::clamp(chart_.sample_ratio,0.1,0.9)*.5));
        m[QStringLiteral("x")] = (std::lround(centers[size_t(i)].x)+.5) / size.width;
        m[QStringLiteral("y")] = (std::lround(centers[size_t(i)].y)+.5) / size.height;
        m[QStringLiteral("sizeN")] = double(2*half+1)/size.width;
        m[QStringLiteral("color")] = QStringLiteral("#%1%2%3")
            .arg(rgb[0], 2, 16, QLatin1Char('0'))
            .arg(rgb[1], 2, 16, QLatin1Char('0'))
            .arg(rgb[2], 2, 16, QLatin1Char('0'));
        m[QStringLiteral("name")] =
            QString::fromStdString(chart_.patches[size_t(i)].name);
        out.push_back(m);
    }
    return out;
}

// ---------------------------------------------------------------------------
// 分析
// ---------------------------------------------------------------------------

bool CcmCalibrationController::solve(const QString& target) {
    solve_result_ = {};
    emit resultChanged();
    if (!chart_loaded_) { setStatus(QStringLiteral("请先载入色卡定义")); return false; }
    if (!allChannelsLoaded()) {
        setStatus(input_kind_=="tri"?"请先载入全部三个通道":"请先载入一张色卡 RAW");
        return false;
    }
    if (!corners_valid_) { setStatus(QStringLiteral("请先对齐角点")); return false; }
    if(target!="linear_srgb_d65") {
        setStatus(QStringLiteral("本校准工作流要求 linear_srgb_d65 连接空间；导出时再转换到目标色域。")); return false;
    }
    const auto& first=channels_[0].source_metadata;
    for(const auto& channel:channels_) {
        if(!channel.source_metadata["available"].toBool()) {
            setStatus(input_kind_=="tri"?"无法确认三张 RAW 的拍摄元数据":"无法确认色卡 RAW 的拍摄元数据"); return false;
        }
        for(const char* key:{"make","model","body_serial","lens_model"}) {
            if(!first[key].toString().isEmpty() && first[key]!=channel.source_metadata[key]) {
                setStatus(QStringLiteral("三张色卡的相机或镜头不一致: %1").arg(key)); return false;
            }
        }
    }
    setBusy(true);
    if (current_mats_dirty_) rebuildCurrentMats();
    const ccm::CcmTargetSpace t = target == QLatin1String("acescg_linear")
                                      ? ccm::CcmTargetSpace::kAcesCgD60
                                      : ccm::CcmTargetSpace::kLinearSrgbD65;
    std::array<ccm::ChannelSamples, 3> samples;
    for (int i = 0; i < 3; ++i) {
        samples[size_t(i)] = sampleChannel(i);
        if (!samples[size_t(i)].ok) {
            setBusy(false);
            setStatus(QStringLiteral("通道 %1，第 %2 色块采样失败: %3")
                          .arg(QChar("RGB"[i]))
                          .arg(samples[size_t(i)].failed_patch+1)
                          .arg(QString::fromStdString(samples[size_t(i)].reason)));
            return false;
        }
    }
    // 方向检测: G 通道亮度 (最接近视觉亮度) 与参考亮度做朝向相关性
    const auto ori = ccm::CheckChartOrientation(chart_, samples[1].values);
    orientation_hint_ = ori.current_is_best
        ? QString()
        : QStringLiteral("⚠ 色卡方向疑似不正确 (相关性差 %1), 请检查旋转/翻转设置")
              .arg(ori.confidence, 0, 'f', 2);

    solve_result_ = ccm::SolveCcm(chart_, samples[0], samples[1], samples[2], t,fit_mode_);
    last_samples_ = samples;
    setBusy(false);
    emit resultChanged();
    if (!solve_result_.ok) {
        setStatus(QStringLiteral("求解失败: %1")
                      .arg(QString::fromStdString(solve_result_.reason)));
        return false;
    }
    setStatus({});
    return true;
}

QVariantList CcmCalibrationController::deltaEPerPatch() const {
    QVariantList out;
    for (double v : solve_result_.delta_e) out.push_back(v);
    return out;
}

void CcmCalibrationController::setCorrectedPreview(bool enabled) {
    if(corrected_preview_==enabled) return;
    corrected_preview_=enabled;
    preview_data_url_=enabled?after_preview_url_:before_preview_url_;
    emit previewChanged();
}

QString CcmCalibrationController::qualityWarning() const {
    if(!solve_result_.ok) return {};
    QStringList warnings;
    if(solve_result_.delta_e_mean>3 || solve_result_.delta_e_max>8)
        warnings << QStringLiteral("拟合误差较大：检查色卡编号、方向、条纹和曝光；请同时查看明度与颜色误差。");
    int uneven=0;
    for(int i=0;i<chart_.patch_count();++i) {
        bool flagged=false;
        for(const auto& s:last_samples_) if(size_t(i)<s.relative_spread.size() && s.values[i]>.01 && s.relative_spread[i]>.15) flagged=true;
        if(flagged) ++uneven;
    }
    if(uneven) warnings << QStringLiteral("%1 个色块采样区亮度不均（P90−P10 超过中位值 15%）：可能是照明、条纹、灰尘或框选位置。仅作诊断，不自动改数据。").arg(uneven);
    return warnings.join(' ');
}

// ---------------------------------------------------------------------------
// 保存 / 列举
// ---------------------------------------------------------------------------

QString CcmCalibrationController::saveCalibration(const QString& user_name) {
    if (!solve_result_.ok) {
        setStatus(QStringLiteral("尚无可保存的校准结果"));
        return {};
    }
    QString safe = user_name.trimmed();
    if (safe.isEmpty()) safe = QStringLiteral("calibration");
    static const QRegularExpression bad(QStringLiteral("[\\\\/:*?\"<>|]"));
    safe.replace(bad, QStringLiteral("_"));

    QJsonObject o;
    const bool rpcc=solve_result_.mode!=ccm::FitMode::Standard;
    o[QLatin1String("version")] = rpcc ? 4 : (filmFlatEnabled() ? 3 : 2);
    o["workflow_revision"] = "ccm-film-3.14";
    if(filmFlatEnabled())
        o["film_flat"]=PackFilmFlat(measured_maps_,channels_[0].original.size());
    QJsonArray flatSources;
    if(flat_mode_=="measured" || filmFlatEnabled()) for(int c=0;c<3;++c) flatSources.append(flat_metadata_[c]);
    o["chart_flat_field"]=QJsonObject{{"requested",flat_mode_},
        {"used",filmFlatEnabled()?QStringLiteral("measured"):(flatActive()?flat_mode_:QStringLiteral("off"))},
        {"scope",filmFlatEnabled()?"chart_and_film":"chart_only"},
        {"method","centre_relative_v1"},{"sources",flatSources}};
    o["light_reference"] = light_reference_;
    o["light_reference_contract"] = "Light ratios only. Reference target captured without extra orange base; no digital base removal or inversion.";
    o["input_kind"]=input_kind_;
    o["capture_count"]=input_kind_=="tri"?3:1;
    o["pipeline"] = input_kind_=="tri"?kCalibrationPipeline:kSinglePipeline;
    // One physical file in single mode; sources records the provenance of each RGB plane.
    o["workflow_revision"]="studio-0.5";
    o["matrix_input"] = "trichrome_native_linear";
    o["normalization"] = "fixed gains folded into matrix; reference divided by reference_white_scale";
    o["solver"] = "perceptual_ciede2000_white_constrained_v1";
    o["solver_objective"] = "mean_squared_CIEDE2000; exact reference-white XYZ; no LUT";
    if(rpcc) {
        const bool negative=solve_result_.mode==ccm::FitMode::Negative;
        o["solver"]="rpcc2_white_v1";
        o["film_mode"]=negative?"negative":"positive";
        o["solver_objective"]=negative?"CIEDE2000 chroma and hue; lock standard CCM XYZ Y":"CIEDE2000 including L; exact reference-white XYZ";
        o["root_order"]="RG,GB,BR";
        QJsonArray roots;
        for(double v:solve_result_.normalized_roots) roots.append(v);
        o["normalized_roots"]=roots;
        o["normalization"]="linear coefficients include fixed gains; scale root columns by geometric means of paired gains";
    }
    o["mean_abs_delta_l"]=solve_result_.mean_abs_delta_l;
    o["mean_delta_e00_without_l"]=solve_result_.mean_chroma_error;
    o["reference_white_scale"] = solve_result_.reference_white_scale;
    QJsonArray gains, white, normalized, sources;
    for (double v : solve_result_.fixed_channel_gains) gains.append(v);
    for (double v : solve_result_.measured_white) white.append(v);
    for (double v : solve_result_.normalized_matrix) normalized.append(v);
    for (int i = 0; i < 3; ++i) {
        auto source = channels_[i].source_metadata;
        source["role"] = QStringList{"red", "green", "blue"}[i];
        sources.append(source);
    }
    o["fixed_channel_gains"] = gains; o["measured_white"] = white;
    o["normalized_matrix"] = normalized; o["sources"] = sources;
    o["setup_notes"] = setup_notes_.trimmed();
    o["reference_filename"] = chart_reference_name_;
    o["reference_sha256"] = QString::fromLatin1(QCryptographicHash::hash(
        chart_reference_bytes_, QCryptographicHash::Sha256).toHex());
    o["reference_base64"] = QString::fromLatin1(chart_reference_bytes_.toBase64());
    o["sample_ratio"] = chart_.sample_ratio;
    o["sample_estimator"] = chart_.sample_mean ? "mean" : "median_3x3_smoothed";
    o["reference_white_patch_index"] = chart_.white_patch_index;
    o["rotation_quarters"] = rotation_quarters_; o["flip_h"] = flip_h_; o["flip_v"] = flip_v_;
    QJsonArray corners;
    for (const auto& p : corners_) corners.append(QJsonArray{p.x, p.y});
    o["sample_corners_pixels"] = corners;
    const auto image_size=currentImageSize();
    o["sample_image_size"]=QJsonArray{image_size.width,image_size.height};
    QJsonArray normalized_corners,diagnostics;
    for(const auto& p:corners_) normalized_corners.append(QJsonArray{p.x/image_size.width,p.y/image_size.height});
    o["sample_corners_normalized"]=normalized_corners;
    for(int i=0;i<chart_.patch_count();++i) {
        QJsonArray rgb,spread;
        for(const auto& s:last_samples_) {
            rgb.append(s.values[i]); spread.append(s.relative_spread[i]);
        }
        QJsonObject patch{{"id",QString::fromStdString(chart_.patches[i].name)},
            {"native_rgb",rgb},{"relative_spread_p90_p10",spread},{"delta_e_00",solve_result_.delta_e[i]}};
        if(size_t(i)<solve_result_.delta_e_loo.size()) patch["loo_delta_e_00"]=solve_result_.delta_e_loo[i];
        diagnostics.append(patch);
    }
    o["patch_diagnostics"]=diagnostics;
    o["condition_number"]=solve_result_.condition_number;
    o["loo_delta_e_mean"]=solve_result_.delta_e_loo_mean;
    o["loo_delta_e_max"]=solve_result_.delta_e_loo_max;
    o["quality_warning"]=qualityWarning();
    o["validation"] = "training patches only; independent capture validation required";
    o["delta_e_before_mean"] = solve_result_.delta_e_before_mean;
    o[QLatin1String("name")] = user_name;
    o[QLatin1String("sensor_mode")] = sensorMode();
    o[QLatin1String("chart")] = chartName();
    o[QLatin1String("target_color_space")] =
        QString::fromLatin1(ccm::CcmTargetSpaceName(solve_result_.target));
    QJsonArray m;
    for (double v : solve_result_.matrix) m.push_back(v);
    o[QLatin1String("matrix_3x3_row_major")] = m;
    o[QLatin1String("delta_e_mean")] = solve_result_.delta_e_mean;
    o[QLatin1String("delta_e_max")] = solve_result_.delta_e_max;
    o[QLatin1String("created")] = QDateTime::currentDateTime().toString(Qt::ISODate);

    const QString file_path =
        QString::fromStdU16String(calibrationDir().u16string()) +
        QStringLiteral("/") + safe + "-" + QUuid::createUuid().toString(QUuid::WithoutBraces).left(8) + QStringLiteral(".ccm.json");
    std::array<double, 9> checked;
    QString validation_error;
    if (!ReadCalibrationMatrix(o, &checked, &validation_error)) {
        setStatus(validation_error); return {};
    }
    QSaveFile f(file_path);
    if (!f.open(QIODevice::WriteOnly)) {
        setStatus(QStringLiteral("无法写入校准文件"));
        return {};
    }
    const auto serialized = QJsonDocument(o).toJson(QJsonDocument::Indented);
    if (f.write(serialized) != serialized.size() || !f.commit()) {
        setStatus(QStringLiteral("校准保存失败，未提交文件")); return {};
    }
    setStatus(QStringLiteral("校准已保存: %1").arg(user_name));
    emit calibrationSaved(file_path);
    return file_path;
}

bool CcmCalibrationController::validateCalibration(const QString& file_url_or_path) {
    if (!chart_loaded_ || !allChannelsLoaded() || !corners_valid_) {
        setStatus(QStringLiteral("验证前请载入另一组色卡 RAW、同一参考数据并对齐角点。")); return false;
    }
    QFile f(QString::fromStdU16String(ToFsPath(file_url_or_path).u16string()));
    if (!f.open(QIODevice::ReadOnly)) { setStatus(QStringLiteral("无法打开校准文件")); return false; }
    const auto profile = QJsonDocument::fromJson(f.readAll()).object();
    std::array<double,9> matrix;
    QString error;
    FilmFlat savedFlat;
    ccm::Mat3d savedRoots{};
    if (!ReadCalibrationMatrix(profile, &matrix, &error, &savedFlat, &savedRoots)) { setStatus(error); return false; }
    if(profile["input_kind"].toString("tri")!=input_kind_) { setStatus("Calibration input mismatch");return false; }
    if (profile["reference_sha256"].toString() != QString::fromLatin1(
        QCryptographicHash::hash(chart_reference_bytes_, QCryptographicHash::Sha256).toHex())) {
        setStatus(QStringLiteral("参考文件与保存校准时不同，请载入同一份色卡参考数据。")); return false;
    }
    QJsonArray captures;
    if (profile["sources"].toArray().size()!=3) {
        setStatus(input_kind_=="tri"?"校准文件缺少三通道拍摄记录":"校准文件缺少色卡拍摄记录"); return false;
    }
    if(!savedFlat.active() && profile["chart_flat_field"].toObject()["used"].toString("off") !=
       (filmFlatEnabled()?QStringLiteral("measured"):(flatActive()?flat_mode_:QStringLiteral("off")))) {
        setStatus("请使用与保存预设时相同的平场模式"); return false;
    }
    bool different_names = false;
    for (int c=0;c<3;++c) {
        auto m=channels_[c].source_metadata;
        m["role"]=QStringList{"red","green","blue"}[c]; captures.append(m);
        if (m["filename"] != profile["sources"].toArray()[c].toObject()["filename"]) different_names=true;
    }
    if (!ValidateCalibrationCaptures(profile, captures, sensorMode(), &error)) { setStatus(error); return false; }
    const auto estimator = profile["sample_estimator"].toString();
    if ((!estimator.isEmpty() && (estimator=="mean") != chart_.sample_mean) ||
        std::abs(profile["sample_ratio"].toDouble(chart_.sample_ratio)-chart_.sample_ratio) > 0.0001) {
        setStatus("请使用预设保存时的采样方式和采样比例"); return false;
    }
    if (savedFlat.active() && channels_[0].original.size()!=savedFlat.full) {
        setStatus("平场与当前图像尺寸不匹配"); return false;
    }
    if (!savedFlat.active() && current_mats_dirty_) rebuildCurrentMats();
    std::array<ccm::ChannelSamples,3> samples;
    for (int c=0;c<3;++c) {
        if(savedFlat.active()) {
            // Validate what the saved preset would do, not a fresh chart estimate.
            const auto& plane=channels_[c].original;
            samples[c]=ccm::SampleChannel(chart_,ApplyOrientation(plane,flip_h_,flip_v_,rotation_quarters_),corners_);
            if(samples[c].ok)
                samples[c]=ccm::SampleChannel(chart_,ApplyOrientation(chartfield::apply(plane,savedFlat.gain[c]),
                         flip_h_,flip_v_,rotation_quarters_),corners_);
        } else samples[c]=sampleChannel(c);
        if (!samples[c].ok) { setStatus(QStringLiteral("验证采样失败，请检查角点")); return false; }
    }
    const double scale=profile["reference_white_scale"].toDouble();
    if (!std::isfinite(scale) || scale<=0) { setStatus(QStringLiteral("参考归一化尺度无效")); return false; }
    const auto target=ccm::CcmTargetSpace::kLinearSrgbD65;
    const auto reference=ccm::ChartReferenceInTarget(chart_,target);
    double sum=0, maximum=0;
    for (int i=0;i<chart_.patch_count();++i) {
        ccm::Vec3d measured{samples[0].values[i],samples[1].values[i],samples[2].values[i]};
        for (double v : measured) if (!std::isfinite(v) || v < 0 || v >= .995) {
            setStatus(QStringLiteral("验证色块过曝或数据无效，请重新拍摄")); return false;
        }
        auto expected=reference[i]; for (auto& v:expected) v/=scale;
        const auto predicted=ccm::Evaluate(matrix,savedRoots,measured);
        const auto toLab=[&](const ccm::Vec3d& v) { return ccm::XyzToLab(
            ccm::MatMulVec(ccm::TargetToXyz(target),v),ccm::TargetLabWhite(target)); };
        const double delta=ccm::DeltaE2000(toLab(predicted),toLab(expected));
        sum+=delta; maximum=std::max(maximum,delta);
    }
    setStatus(QStringLiteral("%1：ΔE00 平均 %2，最大 %3")
        .arg(different_names ? QStringLiteral("预设验证") : QStringLiteral("同名文件复核"))
        .arg(sum/chart_.patch_count(),0,'f',2).arg(maximum,0,'f',2));
    return true;
}

bool CcmCalibrationController::deleteCalibration(const QString& path) {
    // 只允许删除校准目录内的 .ccm.json, 防止误传路径删到无关文件
    const QFileInfo fi(path);
    const QString dir_path = QString::fromStdU16String(calibrationDir().u16string());
    if (fi.absolutePath() != QDir(dir_path).absolutePath() ||
        !fi.fileName().endsWith(QLatin1String(".ccm.json"))) {
        setStatus(QStringLiteral("删除被拒绝: 路径不在校准目录内"));
        return false;
    }
    if (!fi.exists()) {
        setStatus(QStringLiteral("配置文件不存在, 可能已被删除"));
        emit calibrationDeleted(path);   // 仍触发刷新, 让列表与磁盘同步
        return false;
    }
    const QString display_name = calibrationDisplayName(path);
    if (!QFile::remove(path)) {
        setStatus(QStringLiteral("删除失败: %1").arg(display_name));
        return false;
    }
    setStatus(QStringLiteral("已删除校准配置: %1").arg(display_name));
    emit calibrationDeleted(path);
    return true;
}

QStringList CcmCalibrationController::savedCalibrations() const {
    QStringList out;
    const QDir dir(QString::fromStdU16String(calibrationDir().u16string()));
    for (const QFileInfo& fi :
         dir.entryInfoList({QStringLiteral("*.ccm.json")}, QDir::Files, QDir::Time))
        out.push_back(fi.absoluteFilePath());
    return out;
}

QString CcmCalibrationController::importCalibration(const QString& file_url_or_path) {
    QFile input(QString::fromStdU16String(ToFsPath(file_url_or_path).u16string()));
    if(!input.open(QIODevice::ReadOnly) || input.size()>8*1024*1024) {
        setStatus(QStringLiteral("无法读取校准文件（上限 8 MB）")); return {};
    }
    const auto bytes=input.readAll();
    const auto profile=QJsonDocument::fromJson(bytes).object();
    std::array<double,9> checked; QString error;
    if(!ReadCalibrationMatrix(profile,&checked,&error)) {setStatus(error);return {};}
    if(profile["sources"].toArray().size()!=3 || profile["reference_sha256"].toString().isEmpty()) {
        setStatus(QStringLiteral("校准文件缺少源图或参考文件记录")); return {};
    }
    const auto reference=QByteArray::fromBase64(profile["reference_base64"].toString().toLatin1());
    if(QString::fromLatin1(QCryptographicHash::hash(reference,QCryptographicHash::Sha256).toHex())!=profile["reference_sha256"].toString()) {
        setStatus(QStringLiteral("校准文件的内嵌参考数据校验失败")); return {};
    }
    const auto destination=QString::fromStdU16String(calibrationDir().u16string())+
        "/imported-"+QUuid::createUuid().toString(QUuid::WithoutBraces)+".ccm.json";
    QSaveFile output(destination);
    if(!output.open(QIODevice::WriteOnly) || output.write(bytes)!=bytes.size() || !output.commit()) {
        setStatus(QStringLiteral("导入校准失败")); return {};
    }
    emit calibrationSaved(destination);
    setStatus(QStringLiteral("校准已导入；应用前请确认相同的光源调光方式、预设与曝光。"));
    return destination;
}

bool CcmCalibrationController::exportCalibration(const QString& source,const QString& destination) {
    QFile input(QString::fromStdU16String(ToFsPath(source).u16string()));
    if(!input.open(QIODevice::ReadOnly) || input.size()>8*1024*1024) {
        setStatus(QStringLiteral("无法读取校准文件（上限 8 MB）")); return false;
    }
    const auto bytes=input.readAll(); std::array<double,9> checked; QString error;
    if(!ReadCalibrationMatrix(QJsonDocument::fromJson(bytes).object(),&checked,&error)) {setStatus(error);return false;}
    QSaveFile output(QString::fromStdU16String(ToFsPath(destination).u16string()));
    if(!output.open(QIODevice::WriteOnly) || output.write(bytes)!=bytes.size() || !output.commit()) {
        setStatus(QStringLiteral("导出校准文件失败")); return false;
    }
    setStatus(QStringLiteral("校准已导出：包含参考数据、采样位置、矩阵与诊断，不包含原始 RAW。")); return true;
}

QString CcmCalibrationController::calibrationDisplayName(const QString& path) const {
    QFile f(path);
    if (f.open(QIODevice::ReadOnly)) {
        const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
        const QString name = doc.object().value(QLatin1String("name")).toString();
        if (!name.isEmpty()) return name;
    }
    return QFileInfo(path).completeBaseName();
}

}  // namespace softloaf::trichrome::desktop
