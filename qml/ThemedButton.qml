import QtQuick
import QtQuick.Controls.Basic

Button {
    id: control
    property bool primary: false
    property bool redAccent: false
    property bool subtle: false
    property int textElide: Text.ElideRight
    property string glyph: ""
    property int glyphSize: 16
    property bool leadingGlyph: false
    property color baseColor: Theme.surface
    property color foregroundColor: Theme.text
    property color outlineColor: Theme.border
    property color hoverColor: Theme.hover
    property color pressedColor: Theme.pressed
    property color checkedColor: Theme.active
    property color checkedBorderColor: Theme.activeBorder
    readonly property bool selected: checked || highlighted

    implicitHeight: 28
    padding: 8
    leftPadding: 12
    rightPadding: 12
    hoverEnabled: true
    activeFocusOnTab: true
    font.weight: primary ? Font.DemiBold : Font.Normal

    contentItem: Text {
        id: caption
        text: control.text
        // Reserve the symbol in the label's natural width so the whole pair
        // stays centered and elision still applies to the text alone.
        leftPadding: control.glyph ? control.glyphSize + (text ? 6 : 0) : 0
        rightPadding: control.leadingGlyph ? leftPadding : 0
        // Custom channel switches use their actual red, green or blue as fill.
        color: !control.enabled ? Theme.dim
            : control.redAccent ? Theme.text
            : control.primary ? Theme.accentInk
            : control.selected && !control.down ? (control.checkedColor.hslLightness > 0.5
                ? Theme.accentInk : Theme.accent)
            : control.subtle && !control.hovered ? Theme.muted : control.foregroundColor
        font: control.font
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        elide: control.textElide
        Loader {
            active: control.glyph.length > 0
            anchors.verticalCenter: parent.verticalCenter
            x: control.leadingGlyph ? 0 : Math.max(0, Math.round((caption.width - caption.implicitWidth) / 2))
            width: control.glyphSize
            height: width
            sourceComponent: StudioIcon {
                symbol: control.glyph
                ink: caption.color
            }
        }
    }

    background: ControlSurface {
        color: !control.enabled ? (control.subtle ? "transparent" : Theme.raised)
            : control.redAccent ? (control.down ? Theme.dangerPressed : control.hovered ? Theme.dangerHover : Theme.danger)
            : control.primary ? (control.down ? Theme.accentPressed : control.hovered ? Theme.accentHover : Theme.accent)
            : control.down ? control.pressedColor
            : control.selected ? control.checkedColor
            : control.hovered ? control.hoverColor
            : control.subtle ? "transparent" : control.baseColor
        lineWidth: control.visualFocus ? 2 : 1
        outline: control.visualFocus ? (control.primary ? Theme.accentInk : Theme.focus)
            : control.subtle && !control.selected ? "transparent"
            : !control.enabled ? Theme.line
            : control.redAccent ? Theme.dangerBorder
            : control.primary ? color
            : control.selected ? control.checkedBorderColor
            : control.hovered ? Qt.lighter(control.outlineColor, 1.24)
            : control.outlineColor
    }
}
