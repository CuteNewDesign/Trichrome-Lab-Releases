pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic

AbstractButton {
    id: grip
    required property bool expanded
    required property int angle
    required property string hint
    property bool horizontal: angle === 90
    implicitWidth: horizontal ? 58 : 17
    implicitHeight: horizontal ? 17 : 58
    hoverEnabled: true
    activeFocusOnTab: true
    Accessible.name: hint
    ToolTip.visible: hovered || visualFocus
    ToolTip.delay: 500
    ToolTip.text: hint
    background: ControlSurface {
        color: grip.down ? Theme.pressed : grip.hovered || grip.visualFocus ? Theme.active : Theme.panel
        lineWidth: grip.visualFocus ? 2 : 1
        outline: grip.visualFocus ? Theme.focus : grip.hovered ? Theme.activeBorder : Theme.line
    }
    contentItem: Item {
        Item {
            width: 12; height: 12
            anchors.centerIn: parent
            rotation: grip.angle + (grip.expanded ? 0 : 180)
            Behavior on rotation { NumberAnimation { duration: 135; easing.type: Easing.OutCubic } }
            Repeater {
                model: [-1,1]
                Rectangle {
                    required property int modelData
                    width: 6.5; height: 1.65; radius: .8
                    x: 2.8; y: 5.2 + 2.03*modelData
                    rotation: -modelData*45
                    color: grip.hovered || grip.visualFocus ? Theme.accent : Theme.muted
                    antialiasing: true
                }
            }
        }
    }
}
