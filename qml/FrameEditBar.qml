pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

Rectangle {
    id: bar
    required property bool chinese
    required property bool ready
    required property bool edited
    required property bool cropped
    required property bool cropping
    required property string capture
    required property string reading
    property real angle: 0
    property int targetCount: 0
    property bool cropReady: true
    signal angleEdited(real degrees)
    signal syncSelected()
    signal applyCropSelected()
    signal resetCropBox()
    signal edit(string action)
    signal startCrop()
    signal finishCrop(bool apply)

    readonly property bool compact: width < 510
    readonly property int buttonSize: compact ? 29 : 33
    readonly property int titleHeight: cropping ? 48 : 54
    readonly property bool canCrop: ready && cropReady
    readonly property string syncHint: !targetCount
        ? (chinese ? "请先在下方勾选其他照片" : "Check other frames in the filmstrip first")
        : !cropping && !edited
            ? (chinese ? "先旋转、翻转或裁剪当前照片" : "Rotate, flip or crop this frame first")
            : (chinese ? "用当前照片的裁剪、角度、旋转和翻转替换另外 %1 张勾选照片的构图"
                       : targetCount === 1 ? "Replace the crop, angle, rotation and flips of %1 other checked frame"
                       : "Replace the crop, angle, rotation and flips of %1 other checked frames").arg(targetCount)
    implicitHeight: titleHeight + (cropping ? 42 : 0)
    color: Theme.canvas

    Column {
        anchors.left: parent.left
        anchors.leftMargin: bar.compact ? 8 : 12
        anchors.right: tools.left
        anchors.rightMargin: 10
        y: Math.round((bar.titleHeight - height) / 2)
        visible: width >= 44
        spacing: 4
        Text {
            objectName: "captureInfo"
            width: parent.width
            text: !bar.cropping ? bar.capture
                : !bar.cropReady ? (bar.chinese ? "正在读取完整画面…" : "Loading full frame…")
                : width < (bar.chinese ? 115 : 165) ? (bar.chinese ? "裁剪" : "Crop")
                : (bar.chinese ? "拖动任意边或角裁剪" : "Drag any edge or corner")
            font.weight: Font.DemiBold
            font.pixelSize: 13
            color: bar.cropping ? Theme.accent : Theme.text
            elide: Text.ElideRight
        }
        Text {
            id: secondary
            width: parent.width
            visible: !!text && (!bar.cropping || (bar.cropReady && width >= 200))
            text: bar.cropping ? (bar.chinese ? "框内移动，框外重画，微调角度可拉直画面" : "Drag inside to move, outside to redraw") : bar.reading
            font.pixelSize: 11
            color: Theme.muted
            elide: Text.ElideRight
        }
        HoverHandler { id: infoHover }
        ToolTip.visible: infoHover.hovered && ToolTip.text.length > 0
        ToolTip.delay: 450
        ToolTip.text: bar.cropping ? secondary.text : [bar.capture,bar.reading].filter(Boolean).join("\n")
    }

    component Tool: ThemedButton {
        id: button
        required property string hint
        required property string symbol
        width: bar.buttonSize
        height: width
        padding: 0
        enabled: bar.ready
        subtle: true
        Accessible.name: hint
        ToolTip.text: hint
        ToolTip.visible: hovered || visualFocus
        ToolTip.delay: 400
        contentItem: Item {
            StudioIcon {
                anchors.centerIn: parent
                width: 19; height: 19
                symbol: button.symbol
                ink: !button.enabled ? Theme.switchOff : button.hovered || button.visualFocus ? Theme.accent : Theme.text
            }
        }
    }
    component Separator: Rectangle {
        width: 1
        height: 17
        anchors.verticalCenter: parent.verticalCenter
        color: Theme.border
    }
    component Action: ThemedButton {
        height: bar.buttonSize
        topPadding: 0; bottomPadding: 0
        leftPadding: bar.compact ? 7 : 11
        rightPadding: leftPadding
        font.pixelSize: 13
    }

    component SyncAction: Action {
        Accessible.name: bar.chinese ? "应用到所选" : "Apply to selected"
        Accessible.description: bar.syncHint
        text: !bar.cropping && bar.width < 480 ? "" : Accessible.name
        glyph: "stack"
        glyphSize: 16
        enabled: bar.targetCount > 0 && (bar.cropping ? bar.canCrop : bar.ready && bar.edited)
        HoverHandler { id: syncHover }
        ToolTip.visible: syncHover.hovered || visualFocus
        ToolTip.text: bar.syncHint
        ToolTip.delay: 400
        anchors.verticalCenter: parent.verticalCenter
    }

    Row {
        id: tools
        anchors.right: parent.right
        anchors.rightMargin: bar.compact ? 7 : 12
        y: Math.round((bar.titleHeight - height) / 2)
        spacing: bar.compact ? 3 : 7
        ControlSurface {
            visible: !bar.cropping
            width: transforms.implicitWidth + 4
            height: bar.buttonSize + 4
            color: Theme.raised
            outline: Theme.line
            Row {
                id: transforms
                anchors.centerIn: parent
                spacing: bar.compact ? 1 : 3
                Tool {
                    objectName: "rotateLeft"
                    hint: bar.chinese ? "向左旋转 90°" : "Rotate left 90°"
                    symbol: "rotateLeft"
                    onClicked: bar.edit("left")
                }
                Tool {
                    objectName: "rotateRight"
                    hint: bar.chinese ? "向右旋转 90°" : "Rotate right 90°"
                    symbol: "rotateRight"
                    onClicked: bar.edit("right")
                }
                Separator {}
                Tool {
                    objectName: "flipHorizontal"
                    hint: bar.chinese ? "水平翻转" : "Flip horizontally"
                    symbol: "flipHorizontal"
                    onClicked: bar.edit("horizontal")
                }
                Tool {
                    objectName: "flipVertical"
                    hint: bar.chinese ? "上下翻转" : "Flip vertically"
                    symbol: "flipVertical"
                    onClicked: bar.edit("vertical")
                }
            }
        }
        Action {
            objectName: "cropFrame"
            visible: !bar.cropping
            anchors.verticalCenter: parent.verticalCenter
            enabled: bar.ready
            text: bar.compact ? "" : (bar.chinese ? "裁剪" : "Crop")
            Accessible.name: bar.chinese ? "裁剪" : "Crop"
            glyph: "crop"
            glyphSize: 17
            highlighted: bar.cropped
            ToolTip.visible: hovered
            ToolTip.text: Accessible.name
            ToolTip.delay: 400
            onClicked: bar.startCrop()
        }
        SyncAction {
            objectName: "syncGeometry"
            visible: !bar.cropping
            onClicked: bar.syncSelected()
        }
        Tool {
            objectName: "resetFrame"
            anchors.verticalCenter: parent.verticalCenter
            visible: !bar.cropping
            enabled: bar.edited
            hint: bar.chinese ? "重置本帧的旋转、翻转和裁剪" : "Reset rotation, flips and crop for this frame"
            symbol: "resetGeometry"
            onClicked: bar.edit("reset")
        }
        Action {
            objectName: "cancelCrop"
            visible: bar.cropping
            text: bar.chinese ? "取消" : "Cancel"
            ToolTip.visible: hovered
            ToolTip.text: "Esc"
            onClicked: bar.finishCrop(false)
        }
        Action {
            objectName: "applyCrop"
            visible: bar.cropping
            primary: true
            enabled: bar.canCrop
            glyph: bar.compact ? "" : "check"
            text: bar.chinese ? "应用裁剪" : bar.compact ? "Apply" : "Apply crop"
            ToolTip.visible: hovered
            ToolTip.text: bar.chinese ? "回车或双击确认" : "Enter or double-click to apply"
            onClicked: bar.finishCrop(true)
        }
        SyncAction {
            objectName: "applyCropSelected"
            visible: bar.cropping
            onClicked: bar.applyCropSelected()
        }
    }

    component Nudge: Action {
        required property int direction
        Layout.preferredWidth: 28
        Layout.preferredHeight: 28
        text: direction < 0 ? "−" : "+"
        autoRepeat: true
        font.pixelSize: 17
        leftPadding: 0; rightPadding: 0
        enabled: bar.angle * direction < 15
        Accessible.name: direction < 0 ? (bar.chinese ? "向左微调 0.1°" : "Left 0.1°")
                                       : (bar.chinese ? "向右微调 0.1°" : "Right 0.1°")
        ToolTip.visible: hovered || visualFocus
        ToolTip.text: Accessible.name
        ToolTip.delay: 400
        onClicked: bar.angleEdited(Math.max(-150, Math.min(150, Math.round(bar.angle * 10) + direction)) / 10)
    }

    RowLayout {
        id: leveling
        visible: bar.cropping
        enabled: bar.canCrop
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.margins: bar.compact ? 7 : 12
        y: bar.titleHeight
        height: 32
        spacing: bar.compact ? 4 : 8
        Text {
            text: bar.chinese ? "角度微调" : "Straighten"
            color: Theme.muted
            font.pixelSize: 12
            visible: bar.width >= 440
        }
        Nudge { objectName: "angleLeft"; direction: -1 }
        Slider {
            id: dial
            objectName: "angleSlider"
            Layout.fillWidth: true
            Layout.minimumWidth: 70
            Layout.preferredHeight: 32
            Accessible.name: bar.chinese ? "拉直画面" : "Straighten"
            Accessible.description: bar.chinese ? "双击滑块归零" : "Double-click the handle to reset the angle"
            ToolTip.text: Accessible.description
            ToolTip.visible: knobHover.hovered && !dial.pressed
            ToolTip.delay: 550
            from: -15; to: 15; stepSize: 0.1
            value: bar.angle
            snapMode: Slider.SnapAlways
            onMoved: bar.angleEdited(Math.round(value * 10) / 10)
            padding: 6
            background: ControlSurface {
                x: dial.leftPadding + dial.handle.width / 2
                width: dial.availableWidth - dial.handle.width
                height: 4; radius: 2
                lineWidth: 0; outline: "transparent"
                anchors.verticalCenter: parent.verticalCenter
                color: Theme.border
                ControlSurface {
                    height: parent.height; radius: height / 2
                    lineWidth: 0; outline: "transparent"
                    width: Math.abs(0.5 - dial.visualPosition) * parent.width
                    x: Math.min(0.5, dial.visualPosition) * parent.width
                    color: Theme.accent
                }
                Rectangle {
                    width: 1; height: 24
                    color: Theme.muted
                    anchors.centerIn: parent
                }
            }
            handle: ControlSurface {
                objectName: "angleHandle"
                implicitWidth: 18; implicitHeight: 18; radius: width / 2
                x: dial.leftPadding + dial.visualPosition * (dial.availableWidth - width)
                anchors.verticalCenter: parent.verticalCenter
                color: dial.pressed ? Theme.accentPressed : dial.hovered ? Theme.accentHover : Theme.accent
                outline: dial.visualFocus ? Theme.focus : Theme.canvas
                lineWidth: dial.visualFocus ? 2 : 1
                HoverHandler { id: knobHover }
            }
            // Observe taps on the slider itself so the handle never owns the drag.
            TapHandler {
                acceptedButtons: Qt.LeftButton
                gesturePolicy: TapHandler.DragThreshold
                onDoubleTapped: (point) => {
                    if (dial.handle.contains(dial.handle.mapFromItem(dial, point.position)))
                        Qt.callLater(function() { bar.angleEdited(0) })
                }
            }
        }
        Nudge { objectName: "angleRight"; direction: 1 }
        Action {
            objectName: "resetAngle"
            Layout.preferredWidth: 64
            Layout.preferredHeight: 28
            leftPadding: 0; rightPadding: 0
            text: (bar.angle > 0 ? "+" : "") + bar.angle.toFixed(1) + "°"
            Accessible.name: bar.chinese ? "角度归零" : "Reset angle"
            foregroundColor: bar.angle ? Theme.accent : Theme.text
            baseColor: Theme.field
            ToolTip.visible: hovered || visualFocus
            ToolTip.text: Accessible.name
            ToolTip.delay: 300
            onClicked: bar.angleEdited(0)
        }
        Action {
            objectName: "clearCrop"
            Layout.preferredHeight: 28
            text: bar.chinese ? "全幅" : "Full frame"
            ToolTip.visible: hovered || visualFocus
            ToolTip.text: bar.chinese ? "恢复完整裁剪框，保留当前角度" : "Reset the crop box and keep this angle"
            ToolTip.delay: 400
            onClicked: bar.resetCropBox()
        }
    }
}
