#pragma once
#include <memory>
#include <cmath>
#include <QCryptographicHash>
#include <QDateTime>
#include <QTimeZone>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <libraw/libraw.h>
#include "softloaf_trichrome/source_metadata.hpp"
#include "softloaf_trichrome/model.hpp"
#include "calibration_profile.hpp"

namespace softloaf::trichrome::desktop {
inline SourceCaptureMetadata ReadCaptureMetadata(const std::filesystem::path& path, QJsonArray* roi=nullptr) {
    SourceCaptureMetadata m;
    m.filename = PathUtf8String(path.filename());
    auto raw = std::make_unique<LibRaw>();
#ifdef _WIN32
    const int result = raw->open_file(path.wstring().c_str());
#else
    const int result = raw->open_file(path.c_str());
#endif
    if (result != LIBRAW_SUCCESS) return m;
    const auto& d = raw->imgdata;
    if (roi) {
        const auto& s=d.sizes;
        *roi=QJsonArray{int(s.raw_width),int(s.raw_height),int(s.left_margin),int(s.top_margin),
                        int(s.width),int(s.height)};
        for(const auto& crop:s.raw_inset_crops)
            for(auto v:{crop.cleft,crop.ctop,crop.cwidth,crop.cheight}) roi->append(int(v));
    }
    m.available = true;
    m.make = d.idata.make; m.model = d.idata.model;
    m.lens_make = d.lens.LensMake; m.lens_model = d.lens.Lens;
    if (m.lens_model.empty()) m.lens_model = d.lens.makernotes.Lens;
    m.body_serial = d.shootinginfo.BodySerial; m.lens_serial = d.lens.LensSerial;
    auto positive = [](double v) { return std::isfinite(v) && v > 0 ? v : 0.; };
    m.shutter = positive(d.other.shutter); m.aperture = positive(d.other.aperture);
    m.focal_length = positive(d.other.focal_len);
    const double iso = positive(d.other.iso_speed);
    if (iso <= 10000000) m.iso = unsigned(std::lround(iso));
    // LibRaw get_timestamp uses mktime (local wall clock). Reverse that in
    // the same host zone; do not turn an unzoned EXIF time into UTC.
    if (d.other.timestamp > 0)
        m.date_time_original = QDateTime::fromSecsSinceEpoch(d.other.timestamp, QTimeZone::systemTimeZone())
            .toString("yyyy:MM:dd HH:mm:ss").toStdString();
    return m;
}
inline QJsonObject CaptureJson(const SourceCaptureMetadata& m) {
    return {{"filename", QString::fromStdString(m.filename)}, {"available", m.available},
        {"make", QString::fromStdString(m.make)}, {"model", QString::fromStdString(m.model)},
        {"lens_make", QString::fromStdString(m.lens_make)},
        {"lens_model", QString::fromStdString(m.lens_model)},
        {"body_serial", QString::fromStdString(m.body_serial)},
        {"lens_serial", QString::fromStdString(m.lens_serial)},
        {"date_time_original", QString::fromStdString(m.date_time_original)},
        {"exposure_seconds", m.shutter}, {"f_number", m.aperture},
        {"iso", double(m.iso)}, {"focal_length_mm", m.focal_length}};
}
inline QJsonObject ReadCaptureJson(const std::filesystem::path& path) {
    QJsonArray roi;
    auto record=CaptureJson(ReadCaptureMetadata(path,&roi));
    record["sensor_roi"]=roi;
    return record;
}
inline bool ValidateCalibrationCaptures(const QJsonObject& profile, const QJsonArray& captures,
                                        const QString& sensor, QString* reason) {
    auto fail = [&](const QString& detail) {
        if (reason) *reason = QStringLiteral("校准条件不匹配：%1。请关闭此校准或重新校准。").arg(detail);
        return false;
    };
    if (profile["sensor_mode"].toString() != sensor) return fail("传感器模式");
    const auto expected = profile["sources"].toArray();
    if (expected.size() != 3 || captures.size() != 3) return fail("缺少三个源图记录");
    for (const auto& records : {expected, captures}) {
        QSet<QString> roles;
        for (const auto& entry : records) roles.insert(entry.toObject()["role"].toString());
        if (roles != QSet<QString>{"red", "green", "blue"}) return fail("RGB 源图角色重复或缺失");
    }
    for (const auto& value : expected) {
        const auto ref = value.toObject();
        QJsonObject actual;
        for (const auto& c : captures)
            if (c.toObject()["role"] == ref["role"]) actual = c.toObject();
        if (!ref["available"].toBool() || !actual["available"].toBool()) return fail("无法读取 RAW 元数据");
        if ((profile["version"].toInt()==3 || profile.contains("film_flat") || profile["require_roi"].toBool()) &&
            (ref["sensor_roi"].toArray().size()!=14 || ref["sensor_roi"]!=actual["sensor_roi"]))
            return fail("RAW sensor / ROI");
        for (const auto& key : {"make", "model", "body_serial", "lens_model"})
            if (!ref[key].toString().isEmpty() && ref[key] != actual[key]) return fail(key);
        for (const auto& key : {"iso", "exposure_seconds", "f_number", "focal_length_mm"}) {
            const double a = actual[key].toDouble(), b = ref[key].toDouble();
            if (b > 0 && std::abs(a - b) > 0.01 * b) return fail(key);
        }
    }
    return true;
}
inline QJsonArray CapturesForGroup(const ProjectTrichromeGroup& group) {
    QJsonArray captures;
    for (const auto& s : group.sources) {
        auto c = ReadCaptureJson(std::filesystem::path(QString::fromStdString(s.path).toStdU16String()));
        c["role"] = QString::fromStdString(s.role); captures.append(c);
    }
    return captures;
}
inline CompositeMetadata MetadataForGroup(const ProjectTrichromeGroup& group,
                                          const QString& sensor_mode) {
    CompositeMetadata m;
    QJsonArray sources;
    QStringList identity;
    // Stable role order, independent of import/shot order. Green is the
    // representative EXIF capture; each actual exposure remains in provenance.
    for (const auto& role : {"red", "green", "blue"}) {
        for (const auto& s : group.sources) {
            if (s.role != role) continue;
            const auto capture = ReadCaptureMetadata(std::filesystem::path(QString::fromStdString(s.path).toStdU16String()));
            auto entry = CaptureJson(capture); entry["role"] = role;
            sources.append(entry);
            if (s.role == "green") m.representative = capture;
            identity << QString::fromStdString(capture.make + "/" + capture.model);
        }
    }
    identity << sensor_mode << "sensor-linear-extract-v1";
    const auto digest = QCryptographicHash::hash(identity.join('|').toUtf8(),
        QCryptographicHash::Sha256).toHex().left(20);
    m.system_identity = "Trichrome Native v1 " + digest.toStdString();
    m.provenance_json = QJsonDocument(QJsonObject{{"schema", 1},
        {"pipeline", "sensor-linear-extract-v1"}, {"sensor_mode", sensor_mode},
        {"representative_exif_role", "green"}, {"sources", sources},
        {"limitations", "Descriptive LibRaw metadata only; originals are not embedded. "
                         "Source MakerNotes, GPS and original CFA data are not copied. "
                         "System identity is not a measured DCP or light-preset identity."}})
        .toJson(QJsonDocument::Compact).toStdString();
    return m;
}
}
