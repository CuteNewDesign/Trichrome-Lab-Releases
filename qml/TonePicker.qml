pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

RowLayout {
    id: picker
    required property bool chinese
    required property string current
    signal selected(string value)
    spacing: 2
    Accessible.role: Accessible.Grouping
    Accessible.name: chinese ? "界面配色" : "Interface tone"

    component Swatch: AbstractButton {
        id: control
        required property string tone
        required property color sample
        implicitWidth: 28
        implicitHeight: 28
        activeFocusOnTab: true
        hoverEnabled: true
        checked: picker.current === tone
        Accessible.role: Accessible.RadioButton
        Accessible.checked: checked
        Accessible.name: text
        ToolTip.text: text
        ToolTip.delay: 250
        ToolTip.visible: hovered || visualFocus
        onClicked: picker.selected(tone)

        background: ControlSurface {
            anchors.centerIn: parent
            width: 24; height: 24; radius: 5
            color: control.sample
            lineWidth: control.checked || control.visualFocus ? 2 : 1
            outline: control.visualFocus ? Theme.focus : control.checked ? Theme.accent
                     : control.hovered ? Theme.text : Theme.switchOff
        }
        contentItem: StudioIcon {
            visible: control.checked
            symbol: "check"
            stroke: 2.6
            ink: Theme.text
            scale: 0.6
        }
    }

    Swatch {
        id: dark
        objectName: "toneDark"
        tone: "dark"
        text: picker.chinese ? "黑灰色" : "Charcoal"
        sample: Theme.swatchDark
        KeyNavigation.right: gray
    }
    Swatch {
        id: gray
        objectName: "toneGray"
        tone: "gray"
        text: picker.chinese ? "灰色" : "Gray"
        sample: Theme.swatchGray
        KeyNavigation.right: stone
    }
    Swatch {
        id: stone
        objectName: "toneStone"
        tone: "stone"
        text: picker.chinese ? "岩灰" : "Stone"
        sample: Theme.swatchStone
        Row {
            anchors.centerIn: parent
            visible: !stone.checked
            spacing: 2
            Rectangle { width: 6; height: 10; radius: 2; color: Theme.stoneAccent }
            Rectangle { width: 6; height: 10; radius: 2; color: Theme.stoneLight }
        }
    }
}
