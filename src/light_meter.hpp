#pragma once

#include <QImage>
#include <QRectF>
#include <QString>
#include <QVariantMap>

namespace softloaf::trichrome::desktop {

struct LightReading {
    QVariantMap data;
    QImage preview;
};

// Rectangles refer to the unrotated visible area. A default QRectF means
// central 20% for the measurement and full frame for the clipping scan.
// On unsupported input a preview may still be present; never use it as data.
LightReading MeasureLightRaw(const QString& path, bool mono,
                             const QRectF& roi = {}, const QRectF& scan = {});

} // namespace softloaf::trichrome::desktop
