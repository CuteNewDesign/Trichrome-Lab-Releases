pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

RowLayout {
    id: group
    objectName: "frameGroup"
    required property bool chinese
    required property var frame
    required property bool canBack
    required property bool canForward
    required property bool canClose
    required property string counter
    // Reserve a readable filename even with localized buttons and long counters.
    readonly property real minimumUsefulWidth: implicitWidth - caption.implicitWidth + 80
    signal stepRequested(int direction)
    signal closeRequested()
    spacing: 6

    component FrameStep: ThemedButton {
        id: step
        required property int direction
        implicitWidth: 28
        implicitHeight: 28
        padding: 0
        leftPadding: 0; rightPadding: 0
        subtle: true
        hoverEnabled: true
        Accessible.name: direction < 0 ? (group.chinese ? "上一帧" : "Previous frame")
                                       : (group.chinese ? "下一帧" : "Next frame")
        ToolTip.text: Accessible.name
        ToolTip.visible: (hovered || visualFocus) && enabled
        ToolTip.delay: 500
        contentItem: StudioIcon {
            symbol: step.direction < 0 ? "left" : "right"
            ink: !step.enabled ? Theme.switchOff : step.hovered || step.visualFocus ? Theme.accent : Theme.text
            // Keep a full-size hit target with a small chevron.
            scale: 0.58
        }
        onClicked: group.stepRequested(direction)
    }

    Label {
        id: caption
        objectName: "fileCaption"
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        elide: Text.ElideMiddle
        textFormat: Text.PlainText
        text: group.frame.name || (group.chinese ? "预览" : "Preview")
        font.pixelSize: 12
        font.weight: Font.DemiBold
        color: Theme.text
        readonly property string fileList: (group.frame.files || []).filter(Boolean).join("\n").trim()
        ToolTip.visible: fileTip.hovered && ToolTip.text.length > 0
        ToolTip.delay: 450
        ToolTip.text: fileList || text
        HoverHandler { id: fileTip }
    }
    Rectangle { implicitWidth: 1; implicitHeight: 17; color: Theme.border }
    RowLayout {
        spacing: 2
        FrameStep { objectName: "previousFrame"; direction: -1; enabled: group.canBack }
        Label {
            objectName: "frameCounter"
            font.pixelSize: 12
            color: Theme.muted
            text: group.counter
            horizontalAlignment: Text.AlignHCenter
        }
        FrameStep { objectName: "nextFrame"; direction: 1; enabled: group.canForward }
    }
    ThemedButton {
        objectName: "closeFrame"
        glyph: "close"
        text: group.chinese ? "关闭图片" : "Close image"
        enabled: group.canClose
        font.pixelSize: 12
        leftPadding: 8; rightPadding: 8
        ToolTip.text: (group.chinese ? "关闭当前图片，保留原文件" : "Close this image without deleting the original")
                      + (Qt.platform.os === "osx" ? "  ⌘W" : "  Ctrl+W")
        ToolTip.visible: hovered || visualFocus
        ToolTip.delay: 400
        onClicked: group.closeRequested()
    }
}
