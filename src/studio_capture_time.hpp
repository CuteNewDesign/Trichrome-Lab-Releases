#pragma once

#include <QByteArray>
#include <QDate>
#include <QFile>
#include <QString>
#include <QTime>
#include <libraw/libraw.h>
#include <algorithm>
#include <memory>
#include <optional>

namespace softloaf::trichrome::desktop {

// Read only the original exposure time. LibRaw's generic timestamp can also
// reflect DateTimeDigitized or the TIFF modification date, and loses fractions.
inline std::optional<qint64> studioCaptureMillis(const QString& path) {
    struct Fields { QByteArray original, fraction; } fields;
    auto raw = std::make_unique<LibRaw>();
    raw->set_exifparser_handler([](void* context, int tag, int type, int length,
                                   unsigned, void* stream, INT64) {
        if ((tag != 0x9003 && tag != 0x9291) || type != 2 || length < 1 || length > 32)
            return;
        // LibRaw restores the stream position after each EXIF callback.
        char value[33]{};
        if (static_cast<LibRaw_abstract_datastream*>(stream)->read(value, 1, length) != length)
            return;
        auto& data = *static_cast<Fields*>(context);
        auto& field = tag == 0x9003 ? data.original : data.fraction;
        if (field.isEmpty()) field = QByteArray(value).trimmed();
    }, &fields);
#ifdef _WIN32
    const int result = raw->open_file(path.toStdWString().c_str());
#else
    const int result = raw->open_file(QFile::encodeName(path).constData());
#endif
    if (result != LIBRAW_SUCCESS || fields.original.size() != 19 || fields.original[10] != ' ')
        return std::nullopt;
    const auto date = QDate::fromString(QString::fromLatin1(fields.original.left(10)), "yyyy:MM:dd");
    const auto time = QTime::fromString(QString::fromLatin1(fields.original.mid(11)), "HH:mm:ss");
    if (!date.isValid() || !time.isValid()) return std::nullopt;

    int ms = 0;
    if (std::all_of(fields.fraction.cbegin(), fields.fraction.cend(),
                    [](char c) { return c >= '0' && c <= '9'; }))
        ms = fields.fraction.left(3).leftJustified(3, '0').toInt();
    // Keep the camera's wall clock independent of the host's DST and timezone.
    return QDate(1970, 1, 1).daysTo(date) * 86400000LL + time.msecsSinceStartOfDay() + ms;
}

} // namespace softloaf::trichrome::desktop
