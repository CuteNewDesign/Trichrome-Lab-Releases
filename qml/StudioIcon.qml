import QtQuick
import QtQuick.Shapes

// Vector strokes in a common 24-unit grid. Only the UI chrome uses these inks.
Item {
    id: icon
    required property string symbol
    property color ink: Theme.muted
    property real stroke: 1.7
    implicitWidth: 16
    implicitHeight: implicitWidth
    Accessible.ignored: true
    readonly property var paths: ({
        rotateLeft: "M3 3 V9 H9 M3 9 Q6 3 12 3 A9 9 0 0 1 21 12 M6 13 H15 V21 H6 Z",
        rotateRight: "M21 3 V9 H15 M21 9 Q18 3 12 3 A9 9 0 0 0 3 12 M18 13 H9 V21 H18 Z",
        flipHorizontal: "M12 2 V5 M12 9 V15 M12 19 V22 M8 5 V19 H2 Z M16 5 V19 H22 Z",
        flipVertical: "M2 12 H5 M9 12 H15 M19 12 H22 M5 8 H19 V2 Z M5 16 H19 V22 Z",
        crop: "M6 2 V16 Q6 18 8 18 H22 M2 6 H16 Q18 6 18 8 V22 M10 14 L22 2",
        resetGeometry: "M3 4 V10 H9 M3 10 A9 9 0 1 1 5 18",
        alert: "M10.3 4 Q12 1 13.7 4 L22 18 Q23 21 20 21 H4 Q1 21 2 18 Z M12 9 V13 M12 16.5 V17",
        input: "M12 3 V15 M7 10 L12 15 L17 10 M3 14 V20 H21 V14",
        add: "M13 2 H5 V22 H19 V8 Z M13 2 V8 H19 M9 14 H15 M12 11 V17",
        file: "M13 2 H5 V22 H19 V8 Z M13 2 V8 H19 M9 13 H15 M9 17 H13",
        watch: "M9 19 H2 V5 H9 L11 7 H22 V11 M2 10 H11 M22 17 A5 5 0 1 0 12 17 A5 5 0 1 0 22 17 M17 14.5 V17 L19 18",
        save: "M3 3 H17 L21 7 V21 H3 Z M7 3 V9 H16 V3 M7 21 V13 H17 V21",
        stack: "M2 7 L12 2 L22 7 L12 12 Z M2 12 L12 17 L22 12 M2 17 L12 22 L22 17",
        close: "M6 6 L18 18 M18 6 L6 18",
        pause: "M8 5 V19 M16 5 V19",
        play: "M7 4 L20 12 L7 20 Z",
        compare: "M12 2 V22 M9 5 H3 V19 H9 M15 5 H21 V19 H15",
        warp: "M3 3 Q12 6 21 3 Q18 12 21 21 Q12 18 3 21 Q6 12 3 3 Z M12 5 V19 M5 12 H19",
        vignette: "M5 3 H19 Q21 3 21 5 V19 Q21 21 19 21 H5 Q3 21 3 19 V5 Q3 3 5 3 Z M3 10 Q4 4 10 3 M14 3 Q20 4 21 10 M21 14 Q20 20 14 21 M10 21 Q4 20 3 14",
        prism: "M10 4 L18 19 H2 Z M2 11 H6 M14 11 L22 6 M15 13 H22 M17 16 L22 19",
        lightMap: "M3 4 H21 V20 H3 Z M7 12 H17 M12 7 V17",
        correct: "M3 7 H8 M12 7 H21 M3 17 H13 M17 17 H21 M12 7 A2 2 0 1 1 8 7 A2 2 0 1 1 12 7 M17 17 A2 2 0 1 1 13 17 A2 2 0 1 1 17 17",
        ccm: "M3 3 H10 V10 H3 Z M14 3 H21 V10 H14 Z M3 14 H10 V21 H3 Z M14 14 H21 V21 H14 Z",
        profile: "M18 8 A6 6 0 1 1 6 8 A6 6 0 1 1 18 8 M14 15 A6 6 0 1 1 2 15 A6 6 0 1 1 14 15 M22 15 A6 6 0 1 1 10 15 A6 6 0 1 1 22 15",
        image: "M5 3 H19 Q22 3 22 6 V18 Q22 21 19 21 H5 Q2 21 2 18 V6 Q2 3 5 3 Z M2 17 L8 11 L12 15 L15 12 L22 19 M18 8 A1.8 1.8 0 1 1 14.4 8 A1.8 1.8 0 1 1 18 8",
        lens: "M22 12 A10 10 0 1 1 2 12 A10 10 0 1 1 22 12 M18 12 A6 6 0 1 1 6 12 A6 6 0 1 1 18 12 M9 12 A3 3 0 0 1 12 9",
        light: "M12 2 V4 M12 20 V22 M2 12 H4 M20 12 H22 M5 5 L6 6 M18 18 L19 19 M5 19 L6 18 M18 6 L19 5 M17 12 A5 5 0 1 1 7 12 A5 5 0 1 1 17 12",
        device: "M5 4 H19 Q21 4 21 6 V18 Q21 20 19 20 H5 Q3 20 3 18 V6 Q3 4 5 4 Z M7 9 H17 M7 15 H17 M10 7 V11 M15 13 V17",
        info: "M21 12 A9 9 0 1 1 3 12 A9 9 0 1 1 21 12 M12 7 V8 M10 11 H12 V16 M10 16 H14",
        output: "M12 15 V3 M7 8 L12 3 L17 8 M3 14 V20 H21 V14",
        folder: "M3 5 H9 L11 7 H21 V20 H3 Z M3 10 H21",
        film: "M2 4 H22 V20 H2 Z M6 4 V20 M18 4 V20 M2 9 H6 M2 15 H6 M18 9 H22 M18 15 H22",
        histogram: "M3 20 H21 M5 16 V11 M10 16 V4 M15 16 V8 M20 16 V13",
        check: "M4 12 L10 18 L20 6",
        down: "M5 9 L12 16 L19 9",
        left: "M15 5 L8 12 L15 19",
        right: "M9 5 L16 12 L9 19"
    })
    Shape {
        preferredRendererType: Shape.CurveRenderer
        antialiasing: true
        width: 24; height: 24
        anchors.centerIn: parent
        scale: Math.min(icon.width, icon.height) / 24
        ShapePath {
            fillColor: "transparent"
            strokeColor: icon.ink
            strokeWidth: icon.stroke
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathSvg { path: icon.paths[icon.symbol] || "" }
        }
    }
}
