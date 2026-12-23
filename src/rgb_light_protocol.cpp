#include "rgb_light_protocol.hpp"

#include <algorithm>

namespace softloaf::trichrome::desktop::rgb_light {
namespace {

quint16 Crc16(const QByteArray& bytes, quint16 initial) {
    quint16 crc = initial;
    for (const char byte : bytes) {
        crc ^= static_cast<quint16>(static_cast<quint8>(byte)) << 8;
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc & 0x8000u) != 0
                ? static_cast<quint16>((crc << 1) ^ 0x1021u)
                : static_cast<quint16>(crc << 1);
        }
    }
    return crc;
}

}  // namespace

quint16 Crc16CcittFalse(const QByteArray& bytes) {
    return Crc16(bytes, 0xffffu);
}

quint16 Crc16Xmodem(const QByteArray& bytes) {
    return Crc16(bytes, 0x0000u);
}

void AppendLe16(QByteArray* bytes, quint16 value) {
    bytes->append(static_cast<char>(value & 0xffu));
    bytes->append(static_cast<char>((value >> 8) & 0xffu));
}

void AppendLe32(QByteArray* bytes, quint32 value) {
    for (int shift = 0; shift < 32; shift += 8)
        bytes->append(static_cast<char>((value >> shift) & 0xffu));
}

bool ReadLe16(const QByteArray& bytes, qsizetype offset, quint16* value) {
    if (!value || offset < 0 || offset + 2 > bytes.size()) return false;
    *value = static_cast<quint16>(static_cast<quint8>(bytes[offset])) |
             static_cast<quint16>(static_cast<quint8>(bytes[offset + 1]) << 8);
    return true;
}

bool ReadLe32(const QByteArray& bytes, qsizetype offset, quint32* value) {
    if (!value || offset < 0 || offset + 4 > bytes.size()) return false;
    *value = static_cast<quint32>(static_cast<quint8>(bytes[offset])) |
             (static_cast<quint32>(static_cast<quint8>(bytes[offset + 1])) << 8) |
             (static_cast<quint32>(static_cast<quint8>(bytes[offset + 2])) << 16) |
             (static_cast<quint32>(static_cast<quint8>(bytes[offset + 3])) << 24);
    return true;
}

QByteArray EncodeFrame(quint8 type, quint8 sequence, const QByteArray& payload) {
    if (payload.size() > kMaxPayloadSize) return {};
    QByteArray frame;
    frame.reserve(8 + payload.size());
    frame.append(static_cast<char>(0xaa));
    frame.append(static_cast<char>(0x55));
    frame.append(static_cast<char>(type));
    frame.append(static_cast<char>(sequence));
    AppendLe16(&frame, static_cast<quint16>(payload.size()));
    frame.append(payload);
    const quint16 crc = Crc16CcittFalse(frame.sliced(2));
    AppendLe16(&frame, crc);
    return frame;
}

QList<Frame> FrameParser::append(const QByteArray& bytes) {
    buffer_.append(bytes);
    QList<Frame> frames;
    constexpr qsizetype kHeaderSize = 6;
    constexpr qsizetype kMinimumFrameSize = 8;

    while (true) {
        qsizetype sof = -1;
        for (qsizetype i = 0; i + 1 < buffer_.size(); ++i) {
            if (static_cast<quint8>(buffer_[i]) == 0xaau &&
                static_cast<quint8>(buffer_[i + 1]) == 0x55u) {
                sof = i;
                break;
            }
        }
        if (sof < 0) {
            const bool keep_trailing_aa = !buffer_.isEmpty() &&
                static_cast<quint8>(buffer_.back()) == 0xaau;
            buffer_ = keep_trailing_aa ? QByteArray(1, static_cast<char>(0xaa))
                                       : QByteArray();
            break;
        }
        if (sof > 0) buffer_.remove(0, sof);
        if (buffer_.size() < kHeaderSize) break;

        quint16 payload_size = 0;
        if (!ReadLe16(buffer_, 4, &payload_size)) break;
        if (payload_size > kMaxPayloadSize) {
            buffer_.remove(0, 1);
            continue;
        }
        const qsizetype frame_size = kMinimumFrameSize + payload_size;
        if (buffer_.size() < frame_size) break;

        quint16 expected_crc = 0;
        ReadLe16(buffer_, frame_size - 2, &expected_crc);
        const QByteArray crc_input = buffer_.sliced(2, 4 + payload_size);
        if (Crc16CcittFalse(crc_input) != expected_crc) {
            buffer_.remove(0, 1);
            continue;
        }

        Frame frame;
        frame.type = static_cast<quint8>(buffer_[2]);
        frame.sequence = static_cast<quint8>(buffer_[3]);
        frame.payload = buffer_.sliced(kHeaderSize, payload_size);
        frames.push_back(std::move(frame));
        buffer_.remove(0, frame_size);
    }
    return frames;
}

void FrameParser::reset() {
    buffer_.clear();
}

}  // namespace softloaf::trichrome::desktop::rgb_light
