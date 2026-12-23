pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic

Rectangle {
    id: bar
    objectName: "studioTitleBar"
    required property Window host
    required property bool chinese
    required property real leftInset
    readonly property bool mac: Qt.platform.os === "osx"
    readonly property bool windows: Qt.platform.os === "windows"
    readonly property bool maximized: host.visibility === Window.Maximized
    signal lightRequested()
    signal deviceRequested()
    required property Item previewControls
    readonly property bool showLightTools: !windows || width >= 1000
    readonly property real availableCenter: actions.x - brand.x - brand.width - 28

    implicitHeight: 50
    color: Theme.field
    Rectangle {
        // Paint one continuous divider above the full-height Windows button backgrounds.
        z: 1
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: 1
        color: Theme.line
    }

    function toggleSize() {
        if (maximized || host.visibility === Window.FullScreen)
            host.showNormal()
        else
            host.showMaximized()
    }

    // Keep move and double-click handlers off the preview buttons.
    component DragZone: Item {
        height: bar.height
        DragHandler {
            target: null
            acceptedButtons: Qt.LeftButton
            onActiveChanged: if (active) bar.host.startSystemMove()
        }
        TapHandler {
            acceptedButtons: Qt.LeftButton
            onDoubleTapped: bar.toggleSize()
        }
    }
    DragZone {
        objectName: "titleDragArea"
        x: bar.leftInset
        width: (bar.previewControls.visible ? bar.previewControls.x : actions.x) - x
    }
    DragZone {
        visible: bar.previewControls.visible
        x: bar.previewControls.x + bar.previewControls.width
        width: Math.max(0, actions.x - x)
    }
    Binding {
        target: bar.previewControls
        property: "x"
        value: Math.round(Math.max(brand.x + brand.width + 14,
                     Math.min((bar.width - bar.previewControls.width) / 2,
                              actions.x - bar.previewControls.width - 14)))
    }

    Row {
        id: brand
        objectName: "studioBrand"
        anchors.left: parent.left
        anchors.leftMargin: bar.leftInset + 16
        anchors.verticalCenter: parent.verticalCenter
        spacing: bar.mac ? 7 : 9
        Image {
            source: "../resources/TrichromeLabIconRounded.png"
            width: bar.mac ? 28 : 32
            height: width
            sourceSize: bar.mac ? Qt.size(56, 56) : Qt.size(32, 32)
        }
        Label {
            anchors.verticalCenter: parent.verticalCenter
            text: "Trichrome Lab"
            font.pixelSize: bar.mac ? 16 : 18
            font.weight: bar.mac ? Font.DemiBold : Font.Bold
            color: Theme.text
        }
        Label {
            anchors.verticalCenter: parent.verticalCenter
            leftPadding: 3
            text: "v" + Qt.application.version
            font.pixelSize: 11
            color: Theme.muted
        }
    }

    Row {
        id: actions
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        Row {
            visible: bar.showLightTools
            anchors.verticalCenter: parent.verticalCenter
            spacing: 9
            LabToolButton {
                objectName: "lightShortcut"
                compact: bar.width < 1190
                chinese: bar.chinese
                isLight: true
                onClicked: bar.lightRequested()
            }
            LabToolButton {
                objectName: "deviceShortcut"
                compact: bar.width < 1190
                chinese: bar.chinese
                isLight: false
                onClicked: bar.deviceRequested()
            }
        }
        Item { width: 14; height: 1 }
        Rectangle {
            anchors.verticalCenter: parent.verticalCenter
            visible: bar.windows
            width: 1
            height: 20
            color: Theme.line
        }
        Row {
            visible: bar.windows
            WindowButton {
                objectName: "minimizeButton"
                text: bar.chinese ? "最小化" : "Minimize"
                glyph: "minimize"
                onClicked: bar.host.showMinimized()
            }
            WindowButton {
                objectName: "maximizeButton"
                text: bar.maximized ? (bar.chinese ? "还原" : "Restore")
                                    : (bar.chinese ? "最大化" : "Maximize")
                glyph: bar.maximized ? "restore" : "maximize"
                onClicked: bar.toggleSize()
            }
            WindowButton {
                objectName: "closeButton"
                text: bar.chinese ? "关闭" : "Close"
                glyph: "close"
                onClicked: bar.host.close()
            }
        }
    }

    component WindowButton: AbstractButton {
        id: control
        required property string glyph
        implicitWidth: 46
        implicitHeight: bar.height
        hoverEnabled: true
        Accessible.name: text
        ToolTip.visible: hovered && !down
        ToolTip.text: text
        ToolTip.delay: 600
        background: Rectangle {
            id: plate
            color: control.glyph === "close" && (control.hovered || control.down)
                ? (control.down ? Theme.dangerPressed : Theme.dangerHover)
                : control.down ? Theme.border : control.hovered ? Theme.surface : Theme.field
            border.width: control.visualFocus ? 1 : 0
            border.color: Theme.accent
            readonly property color ink: control.hovered || bar.host.active ? Theme.text : Theme.muted
            Rectangle {
                visible: control.glyph === "restore"
                x: parent.width / 2 - 3
                y: parent.height / 2 - 6
                width: 9; height: 9
                color: "transparent"
                border.color: plate.ink
            }
            Rectangle {
                visible: control.glyph === "restore" || control.glyph === "maximize"
                x: parent.width / 2 - (control.glyph === "restore" ? 6 : 5)
                y: parent.height / 2 - (control.glyph === "restore" ? 3 : 5)
                width: control.glyph === "restore" ? 9 : 10
                height: width
                color: plate.color
                border.color: plate.ink
            }
            Rectangle {
                visible: control.glyph === "minimize" || control.glyph === "close"
                anchors.centerIn: parent
                width: control.glyph === "close" ? 14 : 10
                height: 1
                rotation: control.glyph === "close" ? 45 : 0
                antialiasing: rotation !== 0
                color: plate.ink
            }
            Rectangle {
                visible: control.glyph === "close"
                anchors.centerIn: parent
                width: 14; height: 1
                rotation: -45
                antialiasing: true
                color: plate.ink
            }
        }
    }
}
