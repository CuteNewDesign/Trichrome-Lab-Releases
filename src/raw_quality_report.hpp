#pragma once
#include <QFileInfo>
#include <QStringList>
#include "softloaf_trichrome/image_buf.hpp"

namespace softloaf::trichrome::desktop {
// Keep saturation warnings in the UI without writing diagnostic files next to exports.
inline QString FormatRawQualityWarning(const ImageBuf& image, const QString& output) {
    if (image.raw_quality.empty()) return {};
    QStringList warnings;
    for (const auto& q : image.raw_quality) {
        const auto samples = q.selectedSamples(), saturated = q.selectedClipped();
        const double percent = samples ? 100.0 * saturated / samples : 0.0;
        const QString label = QString::fromStdString(q.source) + " [" + QString::fromStdString(q.role) + "]";
        if (!q.checked)
            warnings << label + ": RAW check unavailable (" + QString::fromStdString(q.status) + ")";
        else if (saturated)
            warnings << label + QString(": %1% (%2/%3 RAW sensels)")
                .arg(percent, 0, 'f', 4).arg(qulonglong(saturated)).arg(qulonglong(samples));
    }
    if (warnings.isEmpty()) return {};
    return QFileInfo(output).fileName() + "\n" + warnings.join('\n');
}
} // namespace softloaf::trichrome::desktop
