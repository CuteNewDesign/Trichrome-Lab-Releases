#pragma once

#include <QByteArray>
#include <QList>
#include <QtGlobal>

namespace softloaf::trichrome::desktop::rgb_light {

inline constexpr quint16 kUsbVendorId = 1155;
inline constexpr quint16 kUsbProductId = 22336;
inline constexpr qsizetype kMaxPayloadSize = 64;

enum class FrameType : quint8 {
    Command = 0x01,
    Response = 0x81,
    Telemetry = 0x82,
    StatusEvent = 0x83,
};

struct Frame {
    quint8 type = 0;
    quint8 sequence = 0;
    QByteArray payload;
};

quint16 Crc16CcittFalse(const QByteArray& bytes);
quint16 Crc16Xmodem(const QByteArray& bytes);
QByteArray EncodeFrame(quint8 type, quint8 sequence, const QByteArray& payload);

void AppendLe16(QByteArray* bytes, quint16 value);
void AppendLe32(QByteArray* bytes, quint32 value);
bool ReadLe16(const QByteArray& bytes, qsizetype offset, quint16* value);
bool ReadLe32(const QByteArray& bytes, qsizetype offset, quint32* value);

class FrameParser {
 public:
    QList<Frame> append(const QByteArray& bytes);
    void reset();

 private:
    QByteArray buffer_;
};

}  // namespace softloaf::trichrome::desktop::rgb_light
