import QtQuick
import QtQuick.Shapes

// A line icon drawn from an SVG path on a 24-unit grid, so the remote needs
// no image files and every icon takes the color of the button it sits on.
Item {
    id: glyph

    property string path
    property color color: "#f2f5f7"
    property real size: 22
    property real stroke: 2

    implicitWidth: size
    implicitHeight: size

    Shape {
        width: 24
        height: 24
        scale: glyph.size / 24
        transformOrigin: Item.TopLeft
        preferredRendererType: Shape.CurveRenderer

        ShapePath {
            strokeColor: glyph.color
            strokeWidth: glyph.stroke
            fillColor: "transparent"
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathSvg { path: glyph.path }
        }
    }
}
