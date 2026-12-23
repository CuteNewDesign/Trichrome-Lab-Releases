#pragma once

#include <QByteArray>
#include <QImage>
#include <QString>
#include <array>
#include "softloaf_trichrome/image_buf.hpp"
#include "softloaf_trichrome/source_metadata.hpp"

namespace softloaf::trichrome::desktop {
// Value snapshots are captured before starting workers. Never reopen a selected
// profile on the worker: changing/replacing a file cannot alter an in-flight job.
struct DcpSettings {
    QString system = "RGB-v1";
    QByteArray profile;
    QString name;
    QString restriction;
    QString fingerprint;
    QString error;
    std::array<double, 3> neutral{1.0, 1.0, 1.0};
    // Storage only: never part of the camera/profile identity or pixel pipeline.
    bool uncompressed = true;
    bool embeddable = false;
    bool active() const { return !profile.isEmpty(); }
};
// A comparison is display-only. Never mutate the settings used by exports.
inline DcpSettings DcpSettingsForPreview(const DcpSettings& selected, bool enabled) {
    DcpSettings preview = selected;
    if (!enabled) {
        preview.profile.clear();
        preview.name.clear();
        preview.restriction.clear();
        preview.fingerprint.clear();
        preview.error.clear();
        preview.embeddable = false;
    }
    return preview;
}
QString DcpCameraModel(const CompositeMetadata& metadata, const DcpSettings& settings);
bool DcpCameraModelsCompatible(const QString& profile_model, const QString& image_model);
QString DcpPerformanceLogPath();
void RecordDcpTiming(const char* phase, qint64 milliseconds) noexcept;
bool ParseDcpSettings(const QByteArray& bytes, DcpSettings* settings, QString* error);
bool ReadDcpSettings(const QString& path, DcpSettings* settings, QString* error);
bool DcpMatchesCapture(const CompositeMetadata& metadata, const DcpSettings& settings,
                       bool tri, QString* error = nullptr);
// Render the selected profile from camera RGB without embedding it. The
// calibration DNG writer below remains a separate, native-pixel operation.
ImageBuf ConvertDcpToLinearRec2020(const ImageBuf& native, const CompositeMetadata& metadata,
                                   const DcpSettings& settings, bool tri, QString* error);
bool WriteDcpDng(const ImageBuf& native, const QString& path,
                 const CompositeMetadata& metadata, const DcpSettings& settings,
                 QString* error, QImage* preview_out = nullptr);
QImage RenderDcpPreview(const ImageBuf& native, const CompositeMetadata& metadata,
                        const DcpSettings& settings, QString* error);
QImage RenderExistingDcpDng(const QString& path, const DcpSettings& settings, QString* error,
                          bool ignore_embedded_profile = false);
}
