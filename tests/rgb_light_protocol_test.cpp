#include <cassert>

#include <QByteArray>

#include "rgb_light_protocol.hpp"

using softloaf::trichrome::desktop::rgb_light::Crc16CcittFalse;
using softloaf::trichrome::desktop::rgb_light::Crc16Xmodem;
using softloaf::trichrome::desktop::rgb_light::EncodeFrame;
using softloaf::trichrome::desktop::rgb_light::FrameParser;
using softloaf::trichrome::desktop::rgb_light::ReadLe16;
using softloaf::trichrome::desktop::rgb_light::ReadLe32;

int main() {
    assert(Crc16CcittFalse(QByteArrayLiteral("123456789")) == 0x29b1u);
    assert(Crc16Xmodem(QByteArrayLiteral("123456789")) == 0x31c3u);

    QByteArray payload;
    payload.append(static_cast<char>(0x03));
    payload.append(static_cast<char>(1));
    payload.append(static_cast<char>(75));
    payload.append(static_cast<char>(0));
    payload.append(static_cast<char>(50));
    payload.append(static_cast<char>(1));
    payload.append(static_cast<char>(100));
    const QByteArray encoded = EncodeFrame(0x01, 0x2a, payload);
    assert(encoded.size() == payload.size() + 8);

    FrameParser parser;
    assert(parser.append(QByteArrayLiteral("noise") + encoded.first(4)).isEmpty());
    const auto frames = parser.append(encoded.sliced(4));
    assert(frames.size() == 1);
    assert(frames[0].type == 0x01);
    assert(frames[0].sequence == 0x2a);
    assert(frames[0].payload == payload);

    QByteArray damaged = encoded;
    damaged[6] = static_cast<char>(damaged[6] ^ 0x40);
    assert(parser.append(damaged).isEmpty());
    const auto recovered = parser.append(encoded);
    assert(recovered.size() == 1);
    assert(recovered[0].payload == payload);

    QByteArray focus_green;
    focus_green.append(static_cast<char>(0x14));
    focus_green.append(static_cast<char>(0x01));
    const auto focus_frames = parser.append(EncodeFrame(0x01, 0x2b, focus_green));
    assert(focus_frames.size() == 1);
    assert(focus_frames[0].payload == focus_green);

    const QByteArray read_focus(1, static_cast<char>(0x15));
    const auto read_focus_frames = parser.append(EncodeFrame(0x01, 0x2c, read_focus));
    assert(read_focus_frames.size() == 1);
    assert(read_focus_frames[0].payload == read_focus);

    QByteArray little;
    little.append(static_cast<char>(0x34));
    little.append(static_cast<char>(0x12));
    little.append(static_cast<char>(0x78));
    little.append(static_cast<char>(0x56));
    little.append(static_cast<char>(0x34));
    little.append(static_cast<char>(0x12));
    quint16 value16 = 0;
    quint32 value32 = 0;
    assert(ReadLe16(little, 0, &value16) && value16 == 0x1234u);
    assert(ReadLe32(little, 2, &value32) && value32 == 0x12345678u);
    return 0;
}
