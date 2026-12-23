#pragma once

#include <QByteArray>
#include <QString>
#include "dng_camera_profile.h"
#include "dng_host.h"
#include "dng_image_writer.h"
#include "dng_memory_stream.h"
#include "dng_tag_values.h"

// Serialize a real RGB profile with synthetic coefficients using the same
// DNG SDK as the workflow. No external camera profiles are bundled.
inline QByteArray MakeTestDcp(const QString& model, bool embeddable = true, bool withCurve = false) {
    dng_host host;
    dng_camera_profile profile;
    profile.SetName("Lab synthetic D65");
    profile.SetUniqueCameraModelRestriction(model.toUtf8().constData());
    profile.SetEmbedPolicy(embeddable ? pepAllowCopying : pepEmbedNever);
    profile.SetCalibrationIlluminant1(lsD65);
    profile.SetColorMatrix1(dng_matrix_3by3(
         1.54, -0.36, -0.10,
        -0.42,  1.43, -0.03,
         0.06, -0.21,  1.06));
    if (withCurve) {
        dng_tone_curve curve;
        curve.fCoord = {{0, 0}, {0.75, 0.5}, {1, 1}}; // DNG point order is y, x.
        profile.SetToneCurve(curve);
    }
    tiff_dng_extended_color_profile writer(profile);
    dng_memory_stream stream(host.Allocator());
    writer.Put(host, stream);
    stream.Flush();
    stream.SetReadPosition(0);
    QByteArray bytes(qsizetype(stream.Length()), Qt::Uninitialized);
    stream.Get(bytes.data(), uint32(bytes.size()));
    return bytes;
}
