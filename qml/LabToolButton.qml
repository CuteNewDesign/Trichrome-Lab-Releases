pragma ComponentBehavior: Bound
import QtQuick

ThemedButton {
    required property bool isLight
    required property bool chinese
    property bool compact: false

    text: isLight ? (chinese ? "光源校准" : (compact ? "Calibrate" : "Calibrate light"))
                  : (chinese ? "设备控制" : (compact ? "Device" : "Device control"))
    Accessible.name: isLight ? (chinese ? "光源校准" : "Calibrate light")
                             : (chinese ? "设备控制" : "Device control")
    implicitHeight: compact ? 30 : 32
    glyph: isLight ? "light" : "device"
    glyphSize: compact ? 15 : 18
    leftPadding: compact ? 6 : 11
    rightPadding: leftPadding
    font.pixelSize: 13
    font.weight: Font.DemiBold
    baseColor: isLight ? Theme.lightSurface : Theme.deviceSurface
    foregroundColor: isLight ? Theme.lightInk : Theme.deviceInk
    outlineColor: isLight ? Theme.lightBorder : Theme.deviceBorder
    hoverColor: isLight ? Theme.lightHover : Theme.deviceHover
    pressedColor: isLight ? Theme.lightPressed : Theme.devicePressed
}
