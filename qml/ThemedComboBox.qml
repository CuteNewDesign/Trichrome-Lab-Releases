pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic

ComboBox {
    id: control

    implicitHeight: 28
    leftPadding: 10
    rightPadding: 28
    hoverEnabled: true
    activeFocusOnTab: true
    ToolTip.visible: caption.truncated && (hovered || visualFocus) && !popup.visible
    ToolTip.text: displayText
    ToolTip.delay: 500

    contentItem: Text {
        id: caption
        text: control.displayText
        color: control.enabled ? Theme.text : Theme.dim
        font: control.font
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }

    indicator: StudioIcon {
        symbol: "down"
        x: control.width - width - 8
        y: Math.round((control.height - height) / 2)
        width: 14
        height: 14
        rotation: control.popup.visible ? 180 : 0
        ink: !control.enabled ? Theme.dim : control.down || control.visualFocus ? Theme.accent : Theme.muted
    }

    background: ControlSurface {
        color: !control.enabled ? Theme.raised : control.down ? Theme.active : Theme.field
        lineWidth: control.visualFocus ? 2 : 1
        outline: !control.enabled ? Theme.line
            : control.visualFocus ? Theme.focus
            : control.hovered || control.down ? Theme.activeBorder : Theme.border
    }

    delegate: ItemDelegate {
        id: option
        required property int index
        required property var modelData
        readonly property bool selected: control.currentIndex === index

        width: control.popup.availableWidth
        height: 30
        leftPadding: 8
        rightPadding: 24
        text: control.textRole.length > 0 && modelData
            && modelData[control.textRole] !== undefined
            ? modelData[control.textRole]
            : modelData
        highlighted: control.highlightedIndex === index
        Accessible.selected: selected
        ToolTip.visible: optionText.truncated && highlighted
        ToolTip.text: text
        ToolTip.delay: 500

        contentItem: Text {
            id: optionText
            text: option.text
            color: option.selected ? Theme.accent : Theme.text
            font: control.font
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }

        StudioIcon {
            visible: option.selected
            anchors.right: parent.right
            anchors.rightMargin: 5
            anchors.verticalCenter: parent.verticalCenter
            symbol: "check"
            ink: Theme.accent
        }

        background: Rectangle {
            color: option.highlighted ? Theme.active : "transparent"
            radius: Theme.controlRadius - 1
        }
    }

    popup: Popup {
        y: control.height + 3
        width: Math.max(control.width, 108)
        implicitHeight: contentItem.implicitHeight + topPadding + bottomPadding
        margins: 6
        padding: 4

        contentItem: ListView {
            clip: true
            implicitHeight: Math.min(contentHeight, 240)
            model: control.popup.visible ? control.delegateModel : null
            currentIndex: control.highlightedIndex
            highlightMoveDuration: 0
            ScrollIndicator.vertical: ScrollIndicator {}
        }

        background: ControlSurface {
            color: Theme.surface
            outline: Theme.switchOff
            radius: Theme.controlRadius + 2
        }
    }
}
