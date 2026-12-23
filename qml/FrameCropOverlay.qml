pragma ComponentBehavior: Bound
import QtQuick

// The parent fits this item exactly to the displayed image. Keep coordinates
// relative to that image so a window resize never changes the chosen pixels.
Item {
    id: overlay
    objectName: "frameCropOverlay"
    property rect selection: Qt.rect(0, 0, 1, 1)
    property bool chinese: true
    signal accepted()

    readonly property real minWidth: Math.min(0.25, 30 / Math.max(1, width))
    readonly property real minHeight: Math.min(0.25, 30 / Math.max(1, height))
    readonly property color shade: "#a0000000"
    readonly property int draw: -1
    readonly property int moveBox: 0

    activeFocusOnTab: true
    Accessible.role: Accessible.Graphic
    Accessible.name: chinese ? "裁剪区域" : "Crop area"
    Accessible.description: chinese ? "方向键移动，按住 Shift 调整右边或下边，按住 Alt 调整左边或上边。"
                                    : "Use arrows to move. Hold Shift to resize the right or bottom, Alt for the left or top."

    function reset() {
        selection = Qt.rect(0, 0, 1, 1)
    }

    function clamp(value: real, low: real, high: real): real {
        return Math.max(low, Math.min(high, value))
    }

    function adjust(initial: rect, edges: int, dx: real, dy: real) {
        if (edges === moveBox) {
            selection = Qt.rect(clamp(initial.x + dx, 0, 1 - initial.width),
                                clamp(initial.y + dy, 0, 1 - initial.height),
                                initial.width, initial.height)
            return
        }
        let x1 = initial.x, y1 = initial.y
        let x2 = x1 + initial.width, y2 = y1 + initial.height
        const mw = Math.min(minWidth, initial.width)
        const mh = Math.min(minHeight, initial.height)
        if (edges & Qt.LeftEdge) x1 = clamp(x1 + dx, 0, x2 - mw)
        if (edges & Qt.RightEdge) x2 = clamp(x2 + dx, x1 + mw, 1)
        if (edges & Qt.TopEdge) y1 = clamp(y1 + dy, 0, y2 - mh)
        if (edges & Qt.BottomEdge) y2 = clamp(y2 + dy, y1 + mh, 1)
        selection = Qt.rect(x1, y1, x2 - x1, y2 - y1)
    }

    Keys.onPressed: event => {
        const horizontal = event.key === Qt.Key_Left ? -1 : event.key === Qt.Key_Right ? 1 : 0
        const vertical = event.key === Qt.Key_Up ? -1 : event.key === Qt.Key_Down ? 1 : 0
        if (!horizontal && !vertical) return
        const edge = event.modifiers & Qt.ShiftModifier ? (horizontal ? Qt.RightEdge : Qt.BottomEdge)
                   : event.modifiers & Qt.AltModifier ? (horizontal ? Qt.LeftEdge : Qt.TopEdge) : moveBox
        adjust(selection, edge, horizontal / Math.max(1, width), vertical / Math.max(1, height))
        event.accepted = true
    }

    Rectangle { color: overlay.shade; width: parent.width; height: frame.y }
    Rectangle { color: overlay.shade; width: parent.width; y: frame.y + frame.height; height: parent.height - y }
    Rectangle { color: overlay.shade; width: frame.x; y: frame.y; height: frame.height }
    Rectangle {
        color: overlay.shade
        x: frame.x + frame.width; width: parent.width - x
        y: frame.y; height: frame.height
    }

    Rectangle {
        id: frame
        x: Math.round(overlay.selection.x * overlay.width)
        y: Math.round(overlay.selection.y * overlay.height)
        width: Math.round((overlay.selection.x + overlay.selection.width) * overlay.width) - x
        height: Math.round((overlay.selection.y + overlay.selection.height) * overlay.height) - y
        color: "transparent"
        border.color: overlay.activeFocus ? Theme.focus : "white"
        Accessible.ignored: true

        Rectangle {
            anchors.fill: parent; anchors.margins: -1
            color: "transparent"; border.color: "#90000000"
        }
        // Show the complete draggable edge, not just its centre handle.
        Repeater {
            model: [Qt.LeftEdge, Qt.TopEdge, Qt.RightEdge, Qt.BottomEdge]
            Rectangle {
                required property int modelData
                readonly property bool vertical: modelData === Qt.LeftEdge || modelData === Qt.RightEdge
                visible: (pointer.pressed || pointer.containsMouse)
                         && pointer.action > 0 && (pointer.action & modelData) !== 0
                x: modelData === Qt.RightEdge ? frame.width - width : 0
                y: modelData === Qt.BottomEdge ? frame.height - height : 0
                width: vertical ? 2 : frame.width
                height: vertical ? frame.height : 2
                color: Theme.accent
            }
        }
        Repeater {
            model: 4
            Rectangle {
                required property int index
                readonly property bool vertical: index < 2
                x: vertical ? Math.round(frame.width * (1 + index % 2) / 3) : 1
                y: vertical ? 1 : Math.round(frame.height * (1 + index % 2) / 3)
                width: vertical ? 1 : Math.max(0, frame.width - 2)
                height: vertical ? Math.max(0, frame.height - 2) : 1
                color: "#9cffffff"
                Rectangle {
                    x: parent.vertical ? 1 : 0; y: parent.vertical ? 0 : 1
                    width: parent.width; height: parent.height; color: "#38000000"
                }
            }
        }
        Repeater {
            model: 8
            Rectangle {
                required property int index
                readonly property int col: [0,1,2,2,2,1,0,0][index]
                readonly property int row: [0,0,0,1,2,2,2,1][index]
                readonly property int side: Math.min(11, Math.floor(Math.min(frame.width,frame.height) / 3))
                x: Math.round((col * frame.width - width) / 2)
                y: Math.round((row * frame.height - height) / 2)
                width: col === 1 ? Math.min(23, frame.width / 3) : row === 1 ? 5 : side
                height: row === 1 ? Math.min(23, frame.height / 3) : col === 1 ? 5 : side
                radius: 1.5; color: "white"; border.color: "#b0000000"
            }
        }
    }

    MouseArea {
        id: pointer
        objectName: "cropPointer"
        anchors.fill: parent
        // Reach the outside half of the handles within the preview's
        // gutter. The selection and all deltas still refer to the image only.
        anchors.margins: -11
        preventStealing: true
        hoverEnabled: true
        property point origin
        property rect initial
        property int mode: overlay.moveBox
        readonly property int action: pressed ? mode : hit(mouseX + x, mouseY + y)
        cursorShape: {
            if (action === overlay.draw || action === overlay.moveBox) return Qt.ArrowCursor
            if (action === Qt.TopEdge || action === Qt.BottomEdge) return Qt.SizeVerCursor
            if (action === Qt.LeftEdge || action === Qt.RightEdge) return Qt.SizeHorCursor
            return action === (Qt.TopEdge | Qt.LeftEdge) || action === (Qt.BottomEdge | Qt.RightEdge)
                   ? Qt.SizeFDiagCursor : Qt.SizeBDiagCursor
        }

        function hit(px: real, py: real): int {
            const x = px - frame.x, y = py - frame.y
            const rx = Math.min(12, frame.width / 4), ry = Math.min(12, frame.height / 4)
            if (x < -rx || x > frame.width + rx || y < -ry || y > frame.height + ry)
                return overlay.draw
            const h = x <= rx ? Qt.LeftEdge : x >= frame.width - rx ? Qt.RightEdge : 0
            const v = y <= ry ? Qt.TopEdge : y >= frame.height - ry ? Qt.BottomEdge : 0
            // With no crop yet, a drag in the image draws the first box.
            if (!h && !v && overlay.selection.width >= 1 && overlay.selection.height >= 1)
                return overlay.draw
            return h | v
        }

        onPressed: mouse => {
            const px = mouse.x + pointer.x, py = mouse.y + pointer.y
            mode = hit(px, py)
            if (overlay.width <= 0 || overlay.height <= 0 ||
                    (mode === overlay.draw && (px < 0 || px > overlay.width || py < 0 || py > overlay.height))) {
                mouse.accepted = false
                return
            }
            overlay.forceActiveFocus(Qt.MouseFocusReason)
            origin = Qt.point(px / overlay.width, py / overlay.height)
            initial = overlay.selection
        }
        onPositionChanged: mouse => {
            if (!pressed || overlay.width <= 0 || overlay.height <= 0) return
            const px = (mouse.x + pointer.x) / overlay.width, py = (mouse.y + pointer.y) / overlay.height
            const dx = px - origin.x, dy = py - origin.y
            if (mode !== overlay.draw) {
                overlay.adjust(initial, mode, dx, dy)
                return
            }
            if (Math.abs(dx * overlay.width) + Math.abs(dy * overlay.height) < 3) return
            // Clamp the moving endpoint, keeping the press point pinned even
            // when the cursor is dragged beyond the image.
            const w = Math.max(overlay.minWidth, Math.abs(overlay.clamp(px, 0, 1) - origin.x))
            const h = Math.max(overlay.minHeight, Math.abs(overlay.clamp(py, 0, 1) - origin.y))
            overlay.selection = Qt.rect(overlay.clamp(origin.x + Math.min(0, dx), 0, 1 - w),
                                        overlay.clamp(origin.y + Math.min(0, dy), 0, 1 - h), w, h)
        }
        onCanceled: overlay.selection = initial
        onDoubleClicked: overlay.accepted()
    }
}
