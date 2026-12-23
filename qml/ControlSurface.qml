import QtQuick
import QtQuick.Shapes

// Draw the complete contour at the target size, including the inner edge.
// Do not stretch a pre-rasterized corner at fractional display scales.
Item {
    id: surface
    property color color: Theme.field
    property color outline: Theme.border
    property real lineWidth: 1
    property real radius: Theme.controlRadius
    // Isolate the vector path's implicit size from the parent control.
    Shape {
        anchors.fill: parent
        preferredRendererType: Shape.CurveRenderer
        antialiasing: true
        ShapePath {
            strokeWidth: surface.lineWidth
            strokeColor: surface.outline
            fillColor: surface.color
            PathRectangle {
                x: surface.lineWidth / 2
                y: x
                width: Math.max(0, surface.width - surface.lineWidth)
                height: Math.max(0, surface.height - surface.lineWidth)
                radius: Math.max(0, surface.radius - x)
            }
        }
    }
}
