#pragma once

// ============================================================================
//  dng_writer.hpp — Linear DNG 写入器 (Adobe DNG 标准兼容)
//
//  输出规格:
//    - DNG 1.1 兼容 (DNGVersion 1.4, BackwardVersion 1.1)
//    - Linear DNG: PhotometricInterpretation = 34892 (LinearRaw)
//      SamplesPerPixel = 3, BitsPerSample = 16, 无 CFA — 即"已去马赛克"
//      的线性 raw, Adobe Camera Raw / Lightroom 按 raw 文件处理,
//      白平衡 / 曝光 / 高光恢复全部可用
//    - 标准模式默认 ProPhoto/D50 容器和 γ1.8 存储 + LinearizationTable。
//      可选 sRGB/D65 或 Native Linear；Native 不转换像素，要求调用方
//      明确提供 ColorMatrix1 元数据且使用 gamma=1、scale=1、EV=0。
//    - AsShotNeutral = [1,1,1]: 中性白平衡占位；不能将其解释为已经实测
//      校准或对胶片底做过归一化。本软件不会按图像内容暗中归一化通道。
//    - 高光余量: 数据默认乘 0.5 写入并声明 BaselineExposure = +1.0EV,
//      ACR 渲染亮度不变, 但 1.0~2.0 的超白数据 (胶片底以上的高光,
//      如灯芯 / 镜头眩光) 得以保留, 可用高光滑块找回。
//      不需要余量时 scale=1.0 / baseline_exposure=0 即为纯 clamp 模式。
//    - 无压缩单条带 (Compression=1): 兼容性最大化, LibRaw / ACR /
//      darktable / RawTherapee 全部可读
//
//  实现方式:
//    手写 TIFF 小端结构 (II)，可选 IFD0 缩略图 + RAW/预览 SubIFD。
//    根据公开 DNG 规范实现；不等同 Adobe SDK 验证或所有软件兼容认证。
//    不依赖 libtiff / Adobe DNG SDK — 双平台 (Windows/macOS) 零配置,
//    避免 DNG SDK + XMP SDK 的沉重构建链。
//
//  依赖: C++17 标准库 + OpenCV core (仅用 cv::Mat 作为输入容器)
//  平台: 无平台专有 API; std::ofstream(std::filesystem::path)
//        在 Windows 上按宽字符打开, 中文路径安全
// ============================================================================

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

#include <opencv2/core.hpp>
#include "source_metadata.hpp"

namespace softloaf::trichrome::dng {

// ---------------------------------------------------------------------------
// 写入参数
// ---------------------------------------------------------------------------

// DNG 容器色彩空间 (数据写入前的原色转换 + ColorMatrix1 声明)
enum class DngPrimaries {
    kProPhotoD50,   // 默认: ProPhoto RGB (ROMM), D50 白点。
                    // 广色域容器 — CCM 校准后 / 负片反转后的高饱和色
                    // 不会像 sRGB 容器那样被裁剪丢失, 符合胶片扫描惯例
    kSrgbD65,       // linear sRGB 容器 (与 0.2.0 首版 DNG 行为一致)
    kNativeLinear,  // No pixel color transform; requires explicit XYZ→native metadata.
};

struct DngWriteOptions {
    // 相机型号标识 (ACR 用于配置档案匹配; 任意唯一字符串即可)
    std::string unique_camera_model = "Trichrome Lab Linear";
    std::string software = "Trichrome Lab";

    // 数据缩放与曝光声明 (见文件头说明):
    //   写入值 = clamp(linear * scale, 0, 1), 再经 storage_gamma 编码量化
    //   baseline_exposure 告知 ACR 渲染时补偿的 EV 数
    // 默认 0.5 / +1.0EV = 保留一档高光余量且显示亮度不变
    double scale = 0.5;
    double baseline_exposure = 1.0;

    // 容器色彩空间。默认 ProPhoto(D50): 数据写入前由 linear sRGB
    // 经 Bradford(D65→D50) 转到 linear ProPhoto, ColorMatrix1 /
    // CalibrationIlluminant1 相应声明为 XYZ(D50)→ProPhoto / D50
    DngPrimaries primaries = DngPrimaries::kProPhotoD50;

    // 存储 gamma。1.8 = 像素按 1.8 gamma 编码存储 (暗部量化更细,
    // 符合扫描件 ProPhoto γ1.8 惯例), 同时写入 DNG 规范的
    // LinearizationTable (tag 50712), raw 处理器读取时自动还原线性 —
    // 对 Lightroom/ACR 的处理行为与纯线性存储完全等价。
    // 1.0 = 纯线性存储, 不写线性化表。
    double storage_gamma = 1.8;

    // ColorMatrix1 (XYZ→相机空间, 行主序 9 元素)。
    // 默认空 = 按 primaries 使用内置矩阵。
    // 若合成前已应用自定义 CCM 且目标不是 linear sRGB, 可在此覆盖。
    std::array<double, 9> color_matrix_xyz_to_cam{};
    bool has_custom_color_matrix = false;
    std::string image_description;
    std::string processing_description;
    // Display-only, RGB byte order, encoded sRGB. Never used as RAW input.
    cv::Mat thumbnail_rgb8;
    cv::Mat preview_rgb8;
    std::vector<uint8_t> preview_icc;
    CompositeMetadata source_metadata;
};

// ---------------------------------------------------------------------------
// 内部: TIFF 结构编码
// ---------------------------------------------------------------------------

namespace detail {

// TIFF 数据类型编号
enum : uint16_t {
    kTByte = 1, kTAscii = 2, kTShort = 3, kTLong = 4,
    kTRational = 5, kTUndefined = 7, kTSRational = 10,
};

// 一个 IFD 条目 (含外置数据)
struct IfdEntry {
    uint16_t tag = 0;
    uint16_t type = 0;
    uint32_t count = 0;
    std::vector<uint8_t> payload;   // 原始字节 (按类型编码好)

    [[nodiscard]] uint32_t payload_size() const {
        return static_cast<uint32_t>(payload.size());
    }
};

inline void PutU16(std::vector<uint8_t>& v, uint16_t x) {
    v.push_back(uint8_t(x & 0xFF));
    v.push_back(uint8_t(x >> 8));
}
inline void PutU32(std::vector<uint8_t>& v, uint32_t x) {
    v.push_back(uint8_t(x & 0xFF));
    v.push_back(uint8_t((x >> 8) & 0xFF));
    v.push_back(uint8_t((x >> 16) & 0xFF));
    v.push_back(uint8_t((x >> 24) & 0xFF));
}
inline void PutI32(std::vector<uint8_t>& v, int32_t x) {
    PutU32(v, static_cast<uint32_t>(x));
}

inline IfdEntry MakeShort(uint16_t tag, std::vector<uint16_t> vals) {
    IfdEntry e;
    e.tag = tag; e.type = kTShort; e.count = uint32_t(vals.size());
    for (uint16_t v : vals) PutU16(e.payload, v);
    return e;
}
inline IfdEntry MakeLong(uint16_t tag, std::vector<uint32_t> vals) {
    IfdEntry e;
    e.tag = tag; e.type = kTLong; e.count = uint32_t(vals.size());
    for (uint32_t v : vals) PutU32(e.payload, v);
    return e;
}
inline IfdEntry MakeByte(uint16_t tag, std::vector<uint8_t> vals) {
    IfdEntry e;
    e.tag = tag; e.type = kTByte; e.count = uint32_t(vals.size());
    e.payload = std::move(vals);
    return e;
}
inline IfdEntry MakeAscii(uint16_t tag, const std::string& s) {
    IfdEntry e;
    e.tag = tag; e.type = kTAscii;
    e.payload.assign(s.begin(), s.end());
    e.payload.push_back(0);   // NUL 结尾
    e.count = uint32_t(e.payload.size());
    return e;
}
// 有理数: 用分母 1e6 保留 6 位小数精度 (DNG 常规做法)
inline IfdEntry MakeRational(uint16_t tag, std::vector<double> vals) {
    IfdEntry e;
    e.tag = tag; e.type = kTRational; e.count = uint32_t(vals.size());
    for (double v : vals) {
        PutU32(e.payload, uint32_t(v * 1000000.0 + 0.5));
        PutU32(e.payload, 1000000u);
    }
    return e;
}
inline IfdEntry MakeSRational(uint16_t tag, std::vector<double> vals) {
    IfdEntry e;
    e.tag = tag; e.type = kTSRational; e.count = uint32_t(vals.size());
    for (double v : vals) {
        PutI32(e.payload, int32_t(v * 1000000.0 + (v >= 0 ? 0.5 : -0.5)));
        PutI32(e.payload, 1000000);
    }
    return e;
}

inline std::string XmlText(const std::string& value) {
    std::string out;
    for (unsigned char c : value) {
        if (c == '&') out += "&amp;";
        else if (c == '<') out += "&lt;";
        else if (c == '>') out += "&gt;";
        else if (c >= 32 || c == '\n' || c == '\r' || c == '\t') out += char(c);
    }
    return out;
}

inline std::string MetadataXmp(const DngWriteOptions& opt) {
    return "<?xpacket begin=\"\xEF\xBB\xBF\" id=\"W5M0MpCehiHzreSzNTczkc9d\"?>"
        "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\"><rdf:RDF "
        "xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">"
        "<rdf:Description rdf:about=\"\" xmlns:tri=\"urn:trichrome-lab:metadata:1.0/\">"
        "<tri:ProcessingDescription>" + XmlText(opt.processing_description) +
        "</tri:ProcessingDescription><tri:ProvenanceJSON>" +
        XmlText(opt.source_metadata.provenance_json) +
        "</tri:ProvenanceJSON><tri:PreviewRendering>"
        "Display-only sRGB; no content-based channel normalization; "
        "native preview uses legacy_srgb_assumption_v1, not measured calibration."
        "</tri:PreviewRendering></rdf:Description></rdf:RDF></x:xmpmeta>"
        "<?xpacket end=\"w\"?>";
}

// Keep raw samples separate from the two display images. All directories are
// SubIFDs (not chained top-level pages); offsets are checked before narrowing.
inline bool WritePreviewTree(std::vector<IfdEntry> raw,
                             std::vector<IfdEntry> exif,
                             const std::vector<uint8_t>& pixels,
                             const DngWriteOptions& opt,
                             const std::filesystem::path& path, std::string* err) {
    struct Block {
        std::vector<IfdEntry> entries;
        uint32_t offset = 0;
        std::vector<uint32_t> external;
    };
    const auto previewEntries = [&](const cv::Mat& image) {
        auto icc = MakeByte(34675, opt.preview_icc);
        icc.type = kTUndefined; // TIFF ICCProfile is UNDEFINED, not BYTE.
        return std::vector<IfdEntry>{
            MakeLong(254, {1}), MakeLong(256, {uint32_t(image.cols)}),
            MakeLong(257, {uint32_t(image.rows)}), MakeShort(258, {8,8,8}),
            MakeShort(259, {1}), MakeShort(262, {2}), MakeLong(273, {0}),
            MakeShort(274, {1}), MakeShort(277, {3}),
            MakeLong(278, {uint32_t(image.rows)}),
            MakeLong(279, {uint32_t(image.total() * 3)}), MakeShort(284, {1}),
            std::move(icc), MakeLong(50970, {2}) // sRGB
        };
    };
    std::vector<Block> blocks(4); // thumbnail, RAW, large preview, EXIF
    blocks[0].entries = previewEntries(opt.thumbnail_rgb8);
    blocks[2].entries = previewEntries(opt.preview_rgb8);
    blocks[3].entries = std::move(exif);
    for (auto& e : raw) {
        switch (e.tag) {
        case 270: case 271: case 272: case 305: case 700: case 34665:
        case 50706: case 50708: case 50721: case 50728: case 50730: case 50778:
            blocks[0].entries.push_back(std::move(e)); break;
        case 50707:
            blocks[0].entries.push_back(MakeByte(50707, {1,2,0,0})); break;
        default: blocks[1].entries.push_back(std::move(e)); break;
        }
    }
    blocks[0].entries.push_back(MakeLong(330, {0,0}));
    uint64_t cursor = 8;
    const auto align = [&] { cursor = (cursor + 1) & ~uint64_t(1); };
    for (auto& block : blocks) {
        if (block.entries.empty()) continue;
        std::sort(block.entries.begin(), block.entries.end(),
                  [](const auto& a, const auto& b) { return a.tag < b.tag; });
        align();
        block.offset = uint32_t(cursor);
        cursor += 2 + 12 * block.entries.size() + 4;
        for (const auto& e : block.entries) {
            align();
            block.external.push_back(e.payload.size() > 4 ? uint32_t(cursor) : 0);
            if (e.payload.size() > 4) cursor += e.payload.size();
            if (cursor > UINT32_MAX) {
                if (err) *err = "dng_exceeds_classic_tiff_4gb";
                return false;
            }
        }
    }
    align();
    const uint64_t header_size = cursor;
    const uint64_t thumb_offset = cursor;
    cursor += opt.thumbnail_rgb8.total() * 3;
    align();
    const uint64_t raw_offset = cursor;
    cursor += pixels.size();
    align();
    const uint64_t preview_offset = cursor;
    cursor += opt.preview_rgb8.total() * 3;
    if (cursor > std::numeric_limits<uint32_t>::max()) {
        if (err) *err = "dng_exceeds_classic_tiff_4gb";
        return false;
    }
    const uint32_t strips[] = {uint32_t(thumb_offset), uint32_t(raw_offset),
                               uint32_t(preview_offset)};
    for (size_t b = 0; b < blocks.size(); ++b)
        for (auto& e : blocks[b].entries) {
            if (e.tag == 273 && b < 3) e = MakeLong(273, {strips[b]});
            if (e.tag == 330) e = MakeLong(330, {blocks[1].offset, blocks[2].offset});
            if (e.tag == 34665) e = MakeLong(34665, {blocks[3].offset});
        }
    std::vector<uint8_t> head{'I','I'};
    PutU16(head, 42); PutU32(head, 8);
    for (const auto& block : blocks) {
        if (block.entries.empty()) continue;
        head.resize(block.offset, 0);
        PutU16(head, uint16_t(block.entries.size()));
        for (size_t i = 0; i < block.entries.size(); ++i) {
            const auto& e = block.entries[i];
            PutU16(head, e.tag); PutU16(head, e.type); PutU32(head, e.count);
            if (e.payload.size() > 4) PutU32(head, block.external[i]);
            else for (size_t j = 0; j < 4; ++j)
                head.push_back(j < e.payload.size() ? e.payload[j] : 0);
        }
        PutU32(head, 0);
        for (size_t i = 0; i < block.entries.size(); ++i) {
            if (!block.external[i]) continue;
            head.resize(block.external[i], 0);
            const auto& data = block.entries[i].payload;
            head.insert(head.end(), data.begin(), data.end());
        }
    }
    head.resize(size_t(header_size), 0);
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) { if (err) *err = "cannot_open_output_file"; return false; }
    f.write(reinterpret_cast<const char*>(head.data()), std::streamsize(head.size()));
    const auto writeImage = [&](const cv::Mat& image) {
        for (int y = 0; y < image.rows; ++y)
            f.write(reinterpret_cast<const char*>(image.ptr(y)), image.cols * 3);
    };
    writeImage(opt.thumbnail_rgb8);
    if ((thumb_offset + opt.thumbnail_rgb8.total() * 3) & 1) f.put(0);
    f.write(reinterpret_cast<const char*>(pixels.data()), std::streamsize(pixels.size()));
    if ((raw_offset + pixels.size()) & 1) f.put(0);
    writeImage(opt.preview_rgb8);
    f.close();
    if (!f) { if (err) *err = "write_failed_disk_full_or_io_error"; return false; }
    return true;
}

// ---- 色度学小工具 (自包含) ----

struct Xy { double x, y; };
using M3 = std::array<double, 9>;
using V3 = std::array<double, 3>;

inline V3 XyzOfXy(Xy p) {
    return {p.x / p.y, 1.0, (1.0 - p.x - p.y) / p.y};
}
inline V3 Mul(const M3& m, const V3& v) {
    return {m[0]*v[0]+m[1]*v[1]+m[2]*v[2],
            m[3]*v[0]+m[4]*v[1]+m[5]*v[2],
            m[6]*v[0]+m[7]*v[1]+m[8]*v[2]};
}
inline M3 Mul(const M3& a, const M3& b) {
    M3 o{};
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c)
            for (int k = 0; k < 3; ++k)
                o[size_t(r*3+c)] += a[size_t(r*3+k)] * b[size_t(k*3+c)];
    return o;
}
inline M3 Inv(const M3& m) {
    const double det = m[0]*(m[4]*m[8]-m[5]*m[7]) - m[1]*(m[3]*m[8]-m[5]*m[6]) +
                       m[2]*(m[3]*m[7]-m[4]*m[6]);
    const double id = 1.0 / det;
    return {(m[4]*m[8]-m[5]*m[7])*id, (m[2]*m[7]-m[1]*m[8])*id, (m[1]*m[5]-m[2]*m[4])*id,
            (m[5]*m[6]-m[3]*m[8])*id, (m[0]*m[8]-m[2]*m[6])*id, (m[2]*m[3]-m[0]*m[5])*id,
            (m[3]*m[7]-m[4]*m[6])*id, (m[1]*m[6]-m[0]*m[7])*id, (m[0]*m[4]-m[1]*m[3])*id};
}
// RGB→XYZ 由原色 + 白点构造
inline M3 RgbToXyz(Xy w, Xy r, Xy g, Xy b) {
    const V3 R = XyzOfXy(r), G = XyzOfXy(g), B = XyzOfXy(b), W = XyzOfXy(w);
    const M3 P = {R[0],G[0],B[0], R[1],G[1],B[1], R[2],G[2],B[2]};
    const V3 s = Mul(Inv(P), W);
    return {R[0]*s[0],G[0]*s[1],B[0]*s[2],
            R[1]*s[0],G[1]*s[1],B[1]*s[2],
            R[2]*s[0],G[2]*s[1],B[2]*s[2]};
}
inline M3 Bradford(Xy from, Xy to) {
    constexpr M3 kB = {0.8951,0.2664,-0.1614, -0.7502,1.7135,0.0367,
                       0.0389,-0.0685,1.0296};
    constexpr M3 kBi = {0.9869929,-0.1470543,0.1599627, 0.4323053,0.5183603,0.0492912,
                        -0.0085287,0.0400428,0.9684867};
    const V3 s = Mul(kB, XyzOfXy(from)), d = Mul(kB, XyzOfXy(to));
    const M3 sc = {d[0]/s[0],0,0, 0,d[1]/s[1],0, 0,0,d[2]/s[2]};
    return Mul(kBi, Mul(sc, kB));
}
inline constexpr Xy kD65{0.3127, 0.3290};
inline constexpr Xy kD50{0.3457, 0.3585};
inline constexpr Xy kSR{0.6400, 0.3300}, kSG{0.3000, 0.6000}, kSB{0.1500, 0.0600};
// ProPhoto (ROMM RGB) 原色
inline constexpr Xy kPR{0.7347, 0.2653}, kPG{0.1596, 0.8404}, kPB{0.0366, 0.0001};

}  // namespace detail

// ---------------------------------------------------------------------------
// 写入接口
// ---------------------------------------------------------------------------

// 把线性 RGB float 图像 (CV_32FC3, 通道顺序 RGB, 数值 0..1+, 未 gamma 编码,
// 未做显示色彩空间转换) 写为 Linear DNG。
// 返回 true 成功; 失败时 *err (可为 nullptr) 给出原因。
//
// !! 除 kNativeLinear（原生通道直写）外，输入必须是 linear sRGB 场景线性数据。上层导出器负责从声明的
//    Linear Rec.2020 工作空间显式转换；不要传入已 gamma 编码的 QImage 内容。
inline bool WriteLinearDng(const cv::Mat& linear_rgb,
                           const std::filesystem::path& out_path,
                           const DngWriteOptions& opt = {},
                           std::string* err = nullptr) {
    using namespace detail;
    if (linear_rgb.empty() || linear_rgb.type() != CV_32FC3) {
        if (err) *err = "input_must_be_cv32fc3_linear_rgb";
        return false;
    }
    if (opt.primaries == DngPrimaries::kNativeLinear &&
        (!opt.has_custom_color_matrix || opt.storage_gamma != 1.0 ||
         opt.scale != 1.0 || opt.baseline_exposure != 0.0)) {
        if (err) *err = "native_dng_requires_matrix_and_unscaled_linear_storage";
        return false;
    }
    if (!cv::checkRange(linear_rgb, true, nullptr,
                        -std::numeric_limits<double>::max(),
                        std::numeric_limits<double>::max())) {
        if (err) *err = "non_finite_pixel";
        return false;
    }
    const uint32_t width = uint32_t(linear_rgb.cols);
    const uint32_t height = uint32_t(linear_rgb.rows);
    const bool previews = !opt.thumbnail_rgb8.empty() || !opt.preview_rgb8.empty();
    if (previews && (opt.thumbnail_rgb8.type() != CV_8UC3 ||
        opt.preview_rgb8.type() != CV_8UC3 || opt.thumbnail_rgb8.empty() ||
        opt.preview_rgb8.empty() || opt.thumbnail_rgb8.cols > 256 ||
        opt.thumbnail_rgb8.rows > 256 || opt.preview_rgb8.cols > 1600 ||
        opt.preview_rgb8.rows > 1600 || opt.preview_icc.size() < 128)) {
        if (err) *err = "invalid_srgb_previews";
        return false;
    }
    if (uint64_t(width) * height * 6 > uint64_t(UINT32_MAX) - 16 * 1024 * 1024) {
        if (err) *err = "dng_exceeds_classic_tiff_4gb";
        return false;
    }

    // --- 1a. 容器色彩空间准备 ---
    // ProPhoto 模式: 像素由 linear sRGB(D65) 经 Bradford(D65→D50)
    // 转到 linear ProPhoto(D50); ColorMatrix1 = XYZ(D50)→ProPhoto。
    // sRGB 模式: 不转换; ColorMatrix1 = XYZ(D65)→sRGB。
    const bool prophoto = opt.primaries == DngPrimaries::kProPhotoD50;
    const detail::M3 srgb_to_xyz_d65 =
        detail::RgbToXyz(detail::kD65, detail::kSR, detail::kSG, detail::kSB);
    const detail::M3 prophoto_to_xyz_d50 =
        detail::RgbToXyz(detail::kD50, detail::kPR, detail::kPG, detail::kPB);
    const detail::M3 srgb_to_prophoto = detail::Mul(
        detail::Inv(prophoto_to_xyz_d50),
        detail::Mul(detail::Bradford(detail::kD65, detail::kD50), srgb_to_xyz_d65));
    const detail::M3 xyz_to_cam_builtin =
        prophoto ? detail::Inv(prophoto_to_xyz_d50) : detail::Inv(srgb_to_xyz_d65);

    // --- 1b. 存储 gamma (LinearizationTable 机制) ---
    // storage_gamma > 1 时像素按 v^(1/γ) 编码存储 (暗部量化更细,
    // 符合扫描件 ProPhoto γ1.8 惯例), 同时写 LinearizationTable
    // 供 raw 处理器还原线性 — 对 ACR 的处理行为与线性存储等价。
    const double g = opt.storage_gamma >= 1.0 ? opt.storage_gamma : 1.0;
    const bool use_gamma = g > 1.0 + 1e-9;
    const double inv_g = 1.0 / g;

    // --- 1c. 像素数据: (可选原色转换) → 高光余量缩放 → gamma 编码 → 16-bit ---
    const double scale = opt.scale > 0 ? opt.scale : 1.0;
    std::vector<uint8_t> pixels;
    pixels.reserve(size_t(width) * height * 3 * 2);
    for (uint32_t y = 0; y < height; ++y) {
        const cv::Vec3f* row = linear_rgb.ptr<cv::Vec3f>(int(y));
        for (uint32_t x = 0; x < width; ++x) {
            detail::V3 v = {double(row[x][0]), double(row[x][1]), double(row[x][2])};
            if (prophoto) v = detail::Mul(srgb_to_prophoto, v);
            for (int c = 0; c < 3; ++c) {
                double p = v[size_t(c)] * scale;
                p = p < 0.0 ? 0.0 : (p > 1.0 ? 1.0 : p);
                if (use_gamma) p = std::pow(p, inv_g);
                const uint16_t q = uint16_t(p * 65535.0 + 0.5);
                pixels.push_back(uint8_t(q & 0xFF));
                pixels.push_back(uint8_t(q >> 8));
            }
        }
    }

    // --- 2. ColorMatrix1: XYZ(参考白) → 容器空间 ---
    const std::array<double, 9>& cm =
        opt.has_custom_color_matrix ? opt.color_matrix_xyz_to_cam
                                    : xyz_to_cam_builtin;

    // --- 3. 组装 IFD 条目 (TIFF 要求按 tag 升序) ---
    std::vector<IfdEntry> entries;
    entries.push_back(MakeLong(254, {0}));                     // NewSubfileType: 主图
    entries.push_back(MakeLong(256, {width}));                 // ImageWidth
    entries.push_back(MakeLong(257, {height}));                // ImageLength
    entries.push_back(MakeShort(258, {16, 16, 16}));           // BitsPerSample
    entries.push_back(MakeShort(259, {1}));                    // Compression: 无
    entries.push_back(MakeShort(262, {34892}));                // Photometric: LinearRaw
    if (!opt.image_description.empty())
        entries.push_back(MakeAscii(270, opt.image_description));
    const auto& capture = opt.source_metadata.representative;
    if (!capture.make.empty()) entries.push_back(MakeAscii(271, capture.make));
    entries.push_back(MakeAscii(272, capture.model.empty() ? opt.unique_camera_model : capture.model));
    IfdEntry strip_offsets = MakeLong(273, {0});               // StripOffsets: 占位, 稍后回填
    entries.push_back(strip_offsets);
    entries.push_back(MakeShort(274, {1}));                    // Orientation
    entries.push_back(MakeShort(277, {3}));                    // SamplesPerPixel
    entries.push_back(MakeLong(278, {height}));                // RowsPerStrip: 单条带
    entries.push_back(MakeLong(279, {uint32_t(pixels.size())})); // StripByteCounts
    entries.push_back(MakeShort(284, {1}));                    // PlanarConfig: 交错
    entries.push_back(MakeAscii(305, opt.software));           // Software
    entries.push_back(MakeByte(50706, {1, 4, 0, 0}));          // DNGVersion 1.4
    entries.push_back(MakeByte(50707, {1, 1, 0, 0}));          // DNGBackwardVersion 1.1
    entries.push_back(MakeAscii(50708, opt.unique_camera_model)); // UniqueCameraModel
    if (use_gamma) {
        // LinearizationTable (DNG 1.0 起): 存储值 → 线性值 的查找表。
        // table[i] = 65535 * (i/65535)^γ, raw 处理器读取时自动应用,
        // 之后的 BlackLevel/WhiteLevel 均以线性化后的值域为准。
        std::vector<uint16_t> table(65536);
        for (int i = 0; i < 65536; ++i) {
            const double lin = std::pow(double(i) / 65535.0, g);
            table[size_t(i)] = uint16_t(lin * 65535.0 + 0.5);
        }
        entries.push_back(MakeShort(50712, std::move(table)));  // LinearizationTable
    }
    entries.push_back(MakeShort(50714, {0, 0, 0}));            // BlackLevel
    entries.push_back(MakeLong(50717, {65535, 65535, 65535})); // WhiteLevel
    entries.push_back(MakeSRational(50721,                     // ColorMatrix1
        {cm[0], cm[1], cm[2], cm[3], cm[4], cm[5], cm[6], cm[7], cm[8]}));
    entries.push_back(MakeRational(50728, {1.0, 1.0, 1.0}));   // AsShotNeutral
    entries.push_back(MakeSRational(50730, {opt.baseline_exposure})); // BaselineExposure
    entries.push_back(MakeShort(50778,                         // CalibrationIlluminant1
        {uint16_t(prophoto ? 23 : 21)}));                      // 23=D50(ProPhoto) 21=D65(sRGB)

    // EXIF is a separate IFD, not a flat list in the image IFD. Shared display
    // fields describe the green capture, not fictitious combined exposure.
    std::vector<IfdEntry> exif;
    if (capture.shutter > 0 && capture.shutter < 4294)
        exif.push_back(MakeRational(33434, {capture.shutter}));
    if (capture.aperture > 0 && capture.aperture < 1000)
        exif.push_back(MakeRational(33437, {capture.aperture}));
    if (capture.iso > 0) {
        exif.push_back(MakeShort(34855, {uint16_t(std::min(capture.iso, 65535u))}));
        exif.push_back(MakeShort(34864, {3})); // ISO speed sensitivity
        exif.push_back(MakeLong(34867, {capture.iso}));
    }
    if (!capture.date_time_original.empty())
        exif.push_back(MakeAscii(36867, capture.date_time_original));
    if (capture.focal_length > 0 && capture.focal_length < 4000)
        exif.push_back(MakeRational(37386, {capture.focal_length}));
    if (!capture.body_serial.empty()) exif.push_back(MakeAscii(42033, capture.body_serial));
    if (!capture.lens_make.empty()) exif.push_back(MakeAscii(42035, capture.lens_make));
    if (!capture.lens_model.empty()) exif.push_back(MakeAscii(42036, capture.lens_model));
    if (!capture.lens_serial.empty()) exif.push_back(MakeAscii(42037, capture.lens_serial));
    if (!exif.empty()) entries.push_back(MakeLong(34665, {0}));
    const auto xmp = MetadataXmp(opt);
    entries.push_back(MakeByte(700, std::vector<uint8_t>(xmp.begin(), xmp.end())));
    if (previews)
        return WritePreviewTree(std::move(entries), std::move(exif), pixels, opt, out_path, err);
    const auto sort_tag = [](const IfdEntry& a, const IfdEntry& b) { return a.tag < b.tag; };
    std::sort(entries.begin(), entries.end(), sort_tag);
    std::sort(exif.begin(), exif.end(), sort_tag);

    // --- 4. 布局计算 ---
    // 文件结构: [8B header][IFD][外置数据区][像素条带]
    const uint32_t ifd_offset = 8;
    const uint32_t ifd_size = 2 + uint32_t(entries.size()) * 12 + 4;
    uint32_t extern_cursor = ifd_offset + ifd_size;
    // 先给每个 >4 字节的 payload 分配外置偏移 (2 字节对齐, TIFF 建议)
    std::vector<uint32_t> extern_offsets(entries.size(), 0);
    for (size_t i = 0; i < entries.size(); ++i) {
        if (entries[i].payload_size() > 4) {
            if (extern_cursor & 1) ++extern_cursor;
            extern_offsets[i] = extern_cursor;
            extern_cursor += entries[i].payload_size();
        }
    }
    if (extern_cursor & 1) ++extern_cursor;
    const uint32_t exif_offset = extern_cursor;
    std::vector<uint32_t> exif_offsets(exif.size(), 0);
    if (!exif.empty()) {
        extern_cursor += 2 + uint32_t(exif.size()) * 12 + 4;
        for (size_t i = 0; i < exif.size(); ++i) {
            if (exif[i].payload_size() <= 4) continue;
            if (extern_cursor & 1) ++extern_cursor;
            exif_offsets[i] = extern_cursor;
            extern_cursor += exif[i].payload_size();
        }
        if (extern_cursor & 1) ++extern_cursor;
    }
    const uint32_t strip_offset = extern_cursor;
    // 回填 StripOffsets 的值
    for (auto& e : entries) {
        if (e.tag == 273) { e.payload.clear(); PutU32(e.payload, strip_offset); }
        if (e.tag == 34665) { e.payload.clear(); PutU32(e.payload, exif_offset); }
    }

    // --- 5. 序列化 ---
    std::vector<uint8_t> head;
    head.reserve(strip_offset);
    // TIFF 头: 小端 "II", magic 42, 首 IFD 偏移
    head.push_back('I'); head.push_back('I');
    PutU16(head, 42);
    PutU32(head, ifd_offset);
    // IFD: 条目数 + 条目 + 下一 IFD 偏移(0)
    PutU16(head, uint16_t(entries.size()));
    for (size_t i = 0; i < entries.size(); ++i) {
        const IfdEntry& e = entries[i];
        PutU16(head, e.tag);
        PutU16(head, e.type);
        PutU32(head, e.count);
        if (e.payload_size() <= 4) {
            // 内联: 左对齐补零
            for (uint32_t b = 0; b < 4; ++b)
                head.push_back(b < e.payload_size() ? e.payload[b] : 0);
        } else {
            PutU32(head, extern_offsets[i]);
        }
    }
    PutU32(head, 0);   // 无下一 IFD
    // 外置数据区
    for (size_t i = 0; i < entries.size(); ++i) {
        if (entries[i].payload_size() > 4) {
            while (head.size() < extern_offsets[i]) head.push_back(0);
            head.insert(head.end(), entries[i].payload.begin(),
                        entries[i].payload.end());
        }
    }
    if (!exif.empty()) {
        while (head.size() < exif_offset) head.push_back(0);
        PutU16(head, uint16_t(exif.size()));
        for (size_t i = 0; i < exif.size(); ++i) {
            const auto& e = exif[i];
            PutU16(head, e.tag); PutU16(head, e.type); PutU32(head, e.count);
            if (e.payload_size() <= 4) {
                for (uint32_t b = 0; b < 4; ++b)
                    head.push_back(b < e.payload_size() ? e.payload[b] : 0);
            } else PutU32(head, exif_offsets[i]);
        }
        PutU32(head, 0);
        for (size_t i = 0; i < exif.size(); ++i) {
            if (exif[i].payload_size() <= 4) continue;
            while (head.size() < exif_offsets[i]) head.push_back(0);
            head.insert(head.end(), exif[i].payload.begin(), exif[i].payload.end());
        }
    }
    while (head.size() < strip_offset) head.push_back(0);

    // --- 6. 写文件 (std::filesystem::path: Windows 宽字符路径安全) ---
    std::ofstream f(out_path, std::ios::binary | std::ios::trunc);
    if (!f) { if (err) *err = "cannot_open_output_file"; return false; }
    f.write(reinterpret_cast<const char*>(head.data()),
            std::streamsize(head.size()));
    f.write(reinterpret_cast<const char*>(pixels.data()),
            std::streamsize(pixels.size()));
    f.close();
    if (!f) { if (err) *err = "write_failed_disk_full_or_io_error"; return false; }
    return true;
}

}  // namespace softloaf::trichrome::dng
