import QtQuick
import QtQuick.Controls

ThemedButton {
    id: control

    property url iconSource: ""
    property string caption: ""

    text: ""
    implicitWidth: Math.max(70, contentItem.implicitWidth + leftPadding + rightPadding)
    implicitHeight: 28
    leftPadding: 8
    rightPadding: 8
    topPadding: 0
    bottomPadding: 0

    contentItem: Row {
        id: contentRow
        spacing: 6

        Image {
            width: 21
            height: 21
            anchors.verticalCenter: parent.verticalCenter
            source: control.iconSource
            sourceSize.width: 48
            sourceSize.height: 48
            fillMode: Image.PreserveAspectFit
            opacity: control.enabled ? 1.0 : 0.52
            smooth: true
            mipmap: true
        }

        Text {
            height: 21
            anchors.verticalCenter: parent.verticalCenter
            text: control.caption
            color: control.enabled ? Theme.text : Theme.dim
            font.pixelSize: 13
            font.weight: Font.Medium
            horizontalAlignment: Text.AlignLeft
            verticalAlignment: Text.AlignVCenter
            renderType: Text.NativeRendering
        }
    }
}
