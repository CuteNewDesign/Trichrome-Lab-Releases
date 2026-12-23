#pragma once

#include <QString>

#include "softloaf_trichrome/image_buf.hpp"
#include "softloaf_trichrome/source_metadata.hpp"
#include "dcp_pipeline.hpp"

namespace softloaf::trichrome::desktop {

inline bool IsNativeLinearExportFormat(const QString& format) {
    return format == "tiff_native_linear" || format == "dng_native_linear" || format == "dng_dcp";
}

inline bool IsDngExportFormat(const QString& format) {
    return format == "dng" || format == "dng_native_linear" || format == "dng_dcp";
}

// Native modes accept only the pre-CCM Trichrome Native Linear buffer.
// 16-bit, gamma 1, unit scale; TIFF has no ICC, DNG retains required matrix
// metadata with an explicitly named, unmeasured compatibility assumption.
bool WriteNativeLinearExport(const ImageBuf& native_rgb, bool dng,
                             const QString& path, QString* reason,
                             const CompositeMetadata& metadata = {});

bool WriteConfiguredExport(const ImageBuf& image, const QString& format,
                           const QString& output_color_space, int bit_depth,
                           const QString& path, QString* reason,
                           const CompositeMetadata& metadata = {},
                           const DcpSettings& dcp = {}, QImage* preview_out = nullptr);

// Single export boundary: color encoding, integer quantization, ICC tagging,
// and TIFF container I/O all live here (as in SoftLoaf Negative).
bool WriteExport(const ImageBuf& linear_rgb,
                 const QString& output_color_space,
                 int bit_depth,
                 const QString& path,
                 QString* reason, const QString& curve = {},
                 const CompositeMetadata& metadata = {}, bool zip = false);

// Linear DNG 导出 (Adobe DNG 1.1 兼容)。
// 输入与 WriteExport 相同的场景线性数据；写入器显式读取其源色彩空间，
// 转换到 DNG 容器空间后写入 16-bit LinearRaw，色彩由 DNG 内嵌
// ColorMatrix1 声明, Lightroom/ACR 按 raw 文件处理 (白平衡/高光恢复可用)。
// 高光余量: 数据 ×0.5 + BaselineExposure=+1EV, 渲染亮度不变,
// 胶片底以上的超白可在 raw 处理器中找回。
bool WriteExportDng(const ImageBuf& linear_rgb,
                    const QString& path,
                    QString* reason, const CompositeMetadata& metadata = {});

}  // namespace softloaf::trichrome::desktop
