import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Window-local, non-modal guidance. Do not blink text, take focus, or change
// the layout of the image while a file or device operation is in progress.
Item {
    id: guide
    objectName: "errorGuide"
    required property bool chinese
    property string message: ""
    readonly property bool active: message.length > 0
    property Item subject: null
    property string nextStep: ""
    property real preferredTop: 64
    property real topOffset: preferredTop
    anchors.fill: parent
    z: 900

    function show(reason, targetItem, action) {
        const text = String(reason || "").trim()
        if (!text) return
        message = text
        nextStep = action || ""
        pointTo(targetItem)
        avoidTarget()
        Qt.callLater(avoidTarget)
        dismiss.restart()
    }
    // Qt Quick may lay out the sidebars after the error signal (e.g. on resize).
    function avoidTarget() {
        if (!active) return
        let offset = preferredTop
        if (subject && subject.visible) {
            const pos = subject.mapToItem(guide, 0, 0)
            if (pos.y < offset + banner.height + 12 &&
                    pos.x + subject.width + 12 > banner.x && pos.x < banner.x + banner.width + 12)
                offset = Math.max(offset, pos.y + subject.height + 12)
        }
        topOffset = offset
    }
    onWidthChanged: if (active) Qt.callLater(avoidTarget)
    function pointTo(targetItem) {
        pulse.stop()
        subject = targetItem || null
        pulse.restart()
    }
    function clear() {
        dismiss.stop()
        pulse.stop()
        subject = null
        message = ""
        nextStep = ""
    }
    onVisibleChanged: if (!visible) clear()

    Timer {
        id: dismiss
        interval: Math.max(9500, Math.min(24000, guide.message.length * 115))
        onTriggered: {
            if (hover.hovered || closeNotice.visualFocus) restart()
            else guide.clear()
        }
    }

    // Parenting to the actual control keeps the outline aligned while scrolling.
    ControlSurface {
        id: ring
        parent: (pulse.running && guide.subject) || guide
        visible: !!guide.subject && pulse.running
        anchors.fill: parent
        anchors.margins: -3
        z: 100
        radius: Theme.controlRadius + 3
        color: "transparent"
        outline: Theme.warning
        lineWidth: 2
        opacity: 0.5 + (badge.opacity - 0.7) / 0.6
    }
    SequentialAnimation {
        id: pulse
        loops: 2
        NumberAnimation { target: badge; property: "opacity"; from: 1; to: 0.70; duration: 450; easing.type: Easing.InOutSine }
        NumberAnimation { target: badge; property: "opacity"; from: 0.70; to: 1; duration: 450; easing.type: Easing.InOutSine }
        onStopped: badge.opacity = 1
        onFinished: if (!guide.active) guide.subject = null
    }

    ControlSurface {
        id: banner
        objectName: "errorBanner"
        visible: guide.active
        anchors.horizontalCenter: parent.horizontalCenter
        y: guide.topOffset
        width: Math.min(Math.max(0, parent.width - 32),
                        Math.min(520, Math.max(330, copy.implicitWidth + 104)))
        implicitHeight: Math.max(50, body.implicitHeight + 18)
        color: "#392821"
        outline: "#ed9d66"
        radius: 7
        Accessible.role: Accessible.AlertMessage
        Accessible.name: guide.message
        Accessible.description: guide.nextStep
        HoverHandler { id: hover }
        // Block clicks on the notice from reaching the image or controls underneath.
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons }
        RowLayout {
            id: body
            anchors.left: parent.left
            anchors.leftMargin: 14
            anchors.right: parent.right
            anchors.rightMargin: 9
            anchors.verticalCenter: parent.verticalCenter
            spacing: 11
            StudioIcon {
                id: badge
                implicitWidth: 22
                symbol: "alert"
                ink: Theme.warning
            }
            ColumnLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                id: copy
                spacing: 2
                Label {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    color: "#fff3e9"
                    text: guide.message
                    textFormat: Text.PlainText
                    font.pixelSize: 14
                    font.weight: Font.DemiBold
                    wrapMode: Text.Wrap
                    maximumLineCount: 5
                    elide: Text.ElideMiddle
                    ToolTip.visible: truncated && hover.hovered
                    ToolTip.text: text
                }
                Label {
                    visible: !!text
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    color: "#ffddc2"
                    text: guide.nextStep
                    textFormat: Text.PlainText
                    font.pixelSize: 13
                    wrapMode: Text.Wrap
                }
            }
            ThemedButton {
                id: closeNotice
                objectName: "dismissError"
                implicitWidth: 30
                implicitHeight: 30
                padding: 4
                leftPadding: 4; rightPadding: 4
                glyph: "close"
                glyphSize: 18
                subtle: true
                Accessible.name: guide.chinese ? "关闭提示" : "Dismiss alert"
                onClicked: guide.clear()
            }
        }
    }
}
