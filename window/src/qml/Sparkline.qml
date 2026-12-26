import QtQuick
import QtQuick.Shapes

// A line of recent readings. Drawn as one path: no canvas, no animation, so it costs nothing between readings.
Item {
    id: spark
    property var values: []
    property real maxValue: 0     // 0: the largest reading, at least 1
    property color color: theme.accent
    implicitHeight: 40

    function points(close) {
        const v = values, n = v.length, w = width, h = height
        if (n < 2 || w <= 0) return []
        let hi = maxValue
        if (hi <= 0) { hi = 1; for (let i = 0; i < n; ++i) if (v[i] > hi) hi = v[i] }
        const out = []
        if (close) out.push(Qt.point(0, h))
        for (let i = 0; i < n; ++i) out.push(Qt.point(i / (n - 1) * w, h - Math.min(v[i], hi) / hi * (h - 2) - 1))
        if (close) out.push(Qt.point(w, h))
        return out
    }

    Shape {
        anchors.fill: parent
        ShapePath {
            fillColor: Qt.rgba(spark.color.r, spark.color.g, spark.color.b, .12)
            strokeColor: "transparent"
            PathPolyline { path: spark.points(true) }
        }
        ShapePath {
            fillColor: "transparent"
            strokeColor: spark.color
            strokeWidth: 1.5
            joinStyle: ShapePath.RoundJoin
            PathPolyline { path: spark.points(false) }
        }
    }
}
