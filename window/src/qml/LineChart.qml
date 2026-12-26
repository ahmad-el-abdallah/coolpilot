import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Shapes
import "Chart.js" as C
import "Format.js" as Fmt

// A time series with a crosshair that follows the pointer (frontend/src/features/diagnostics/LineChart.tsx).
// Drawn as one path per line: no canvas and nothing moving, so it costs nothing until the pointer does.
// `series`: [{ key, label, color, values }]; `markers`: [{ t, label }] (crashes); `bands`: [{ from, to }].
ColumnLayout {
    id: chart
    property var times: []
    property var series: []
    property real from: 0
    property real to: 1
    property real bucket: 1
    property var format: function (v) { return String(v) }
    property var markers: []
    property var bands: []
    property string bandLabel: ""        // what a shaded band means, for the legend
    property real plotHeight: 180
    property bool zeroBased: false
    property var extraTip: null          // function (i) -> a line under the readings
    property bool showTable: false

    readonly property real padL: 44
    readonly property real padR: 64
    readonly property real padT: 14
    readonly property real padB: 26
    readonly property real iw: Math.max(10, plot.width - padL - padR)
    readonly property real ih: plot.height - padT - padB
    readonly property var scale: C.range(series, zeroBased)
    readonly property real span: to - from
    property int hover: -1

    function atX(t) { return padL + (t - from) / (span || 1) * iw }
    function atY(v) { return padT + ih - (v - scale.lo) / ((scale.hi - scale.lo) || 1) * ih }

    spacing: 6
    Layout.fillWidth: true
    Layout.minimumWidth: 0

    Flow {
        visible: chart.series.length > 1 || chart.bandLabel !== "" || chart.markers.length > 0
        Layout.fillWidth: true
        spacing: 14
        Repeater {
            model: chart.series.length > 1 ? chart.series.length : 0
            delegate: Row {
                id: key
                required property int index
                spacing: 6
                Rectangle { width: 10; height: 10; radius: 5; color: chart.series[key.index].color; anchors.verticalCenter: parent.verticalCenter }
                Words { text: chart.series[key.index].label; color: theme.dim; font.pixelSize: 12 }
            }
        }
        Row {
            visible: chart.bandLabel !== ""
            spacing: 6
            Rectangle { width: 14; height: 10; radius: 2; color: Qt.rgba(theme.good.r, theme.good.g, theme.good.b, .25); anchors.verticalCenter: parent.verticalCenter }
            Words { text: chart.bandLabel; color: theme.dim; font.pixelSize: 12 }
        }
        Row {
            visible: chart.markers.length > 0
            spacing: 6
            Glyph { name: "warning"; size: 12; color: theme.bad; anchors.verticalCenter: parent.verticalCenter }
            Words { text: "Crash"; color: theme.dim; font.pixelSize: 12 }
        }
    }

    Item {
        id: plot
        Layout.fillWidth: true
        implicitHeight: chart.plotHeight
        Accessible.role: Accessible.Chart
        Accessible.name: chart.series.map(s => s.label).join(", ")

        Repeater {
            model: chart.bands.length
            delegate: Rectangle {
                required property int index
                readonly property var b: chart.bands[index]
                x: chart.atX(Math.max(b.from, chart.from)); y: chart.padT
                width: Math.max(1, chart.atX(Math.min(b.to, chart.to)) - chart.atX(Math.max(b.from, chart.from))); height: chart.ih
                color: Qt.rgba(theme.good.r, theme.good.g, theme.good.b, .12)
            }
        }
        Repeater {
            model: C.niceTicks(chart.scale.lo, chart.scale.hi).length
            delegate: Item {
                required property int index
                readonly property real v: C.niceTicks(chart.scale.lo, chart.scale.hi)[index]
                Rectangle { x: chart.padL; y: chart.atY(parent.v); width: chart.iw; height: 1; color: theme.line }
                Words { x: 0; y: chart.atY(parent.v) - height / 2; width: chart.padL - 6; horizontalAlignment: Text.AlignRight; text: chart.format(parent.v); color: theme.dim; font.pixelSize: 11 }
            }
        }
        Rectangle { x: chart.padL; y: chart.padT + chart.ih; width: chart.iw; height: 1; color: theme.outline }
        Repeater {
            model: C.timeTicks(chart.from, chart.to, Math.max(2, Math.floor(chart.iw / 90))).length
            delegate: Words {
                required property int index
                readonly property real t: C.timeTicks(chart.from, chart.to, Math.max(2, Math.floor(chart.iw / 90)))[index]
                text: C.timeLabel(t, chart.span)
                color: theme.dim; font.pixelSize: 11
                x: chart.atX(t) - width / 2; y: plot.height - 20
            }
        }
        Repeater {
            model: chart.markers.length
            delegate: Item {
                required property int index
                readonly property real at: chart.atX(chart.markers[index].t)
                Rectangle { x: parent.at - 0.75; y: chart.padT; width: 1.5; height: chart.ih; color: theme.bad }
                Glyph { name: "warning"; size: 12; color: theme.bad; x: parent.at - 6; y: 0 }
            }
        }
        // Two lines at most (a Shape can't be filled by a Repeater, and no chart needs a third).
        Shape {
            anchors.fill: parent
            ShapePath {
                fillColor: "transparent"
                strokeColor: chart.series.length > 0 ? chart.series[0].color : "transparent"
                strokeWidth: 2
                joinStyle: ShapePath.RoundJoin
                capStyle: ShapePath.RoundCap
                PathSvg { path: chart.series.length > 0 ? C.linePath(chart.times, chart.series[0].values, chart.bucket, chart.atX, chart.atY) : "" }
            }
            ShapePath {
                fillColor: "transparent"
                strokeColor: chart.series.length > 1 ? chart.series[1].color : "transparent"
                strokeWidth: 2
                joinStyle: ShapePath.RoundJoin
                capStyle: ShapePath.RoundCap
                PathSvg { path: chart.series.length > 1 ? C.linePath(chart.times, chart.series[1].values, chart.bucket, chart.atX, chart.atY) : "" }
            }
        }
        // the name at the end of each line, pushed apart so they never overlap
        Repeater {
            model: chart.series.length <= 4 ? chart.series.length : 0
            delegate: Words {
                id: endName
                required property int index
                readonly property var s: chart.series[index]
                readonly property int last: { for (let i = s.values.length - 1; i >= 0; --i) if (s.values[i] !== null && s.values[i] !== undefined) return i; return -1 }
                visible: last >= 0
                text: s.label; color: theme.dim; font.pixelSize: 11
                x: last >= 0 ? chart.atX(chart.times[last]) + 6 : 0
                y: last >= 0 ? chart.atY(s.values[last]) - height / 2 + (index > 0 && chart.series.length === 2 && Math.abs(chart.atY(chart.series[1].values[last]) - chart.atY(chart.series[0].values[last])) < 12 ? 12 * index : 0) : 0
            }
        }
        // the crosshair
        Rectangle { visible: chart.hover >= 0; x: chart.hover >= 0 ? chart.atX(chart.times[chart.hover]) : 0; y: chart.padT; width: 1; height: chart.ih; color: theme.dim; opacity: .6 }
        Repeater {
            model: chart.hover >= 0 ? chart.series.length : 0
            delegate: Rectangle {
                required property int index
                readonly property var v: chart.hover >= 0 ? chart.series[index].values[chart.hover] : null
                visible: v !== null && v !== undefined
                width: 9; height: 9; radius: 4.5
                color: chart.series[index].color
                border.color: theme.panel; border.width: 1.5
                x: chart.hover >= 0 ? chart.atX(chart.times[chart.hover]) - 4.5 : 0
                y: visible ? chart.atY(v) - 4.5 : 0
            }
        }
        MouseArea {
            anchors.fill: parent
            hoverEnabled: true
            acceptedButtons: Qt.NoButton
            onPositionChanged: (m) => chart.hover = C.nearest(chart.times, chart.from + (m.x - chart.padL) / chart.iw * chart.span, chart.bucket, chart.span)
            onExited: chart.hover = -1
        }
        Rectangle {
            id: tip
            visible: chart.hover >= 0
            readonly property real at: chart.hover >= 0 ? chart.atX(chart.times[chart.hover]) : 0
            x: at > plot.width * .6 ? at - width - 12 : at + 12
            y: chart.padT
            width: tipText.implicitWidth + 20; height: tipText.implicitHeight + 16
            radius: 6 * theme.round
            color: theme.panel; border.color: theme.outline
            Column {
                id: tipText
                x: 10; y: 8
                spacing: 2
                Words { text: chart.hover >= 0 ? Fmt.dateTime(chart.times[chart.hover]) : ""; color: theme.foreground; font.weight: Font.DemiBold; font.pixelSize: 12; elide: Text.ElideNone }
                Repeater {
                    model: chart.hover >= 0 ? chart.series.length : 0
                    delegate: Words {
                        required property int index
                        readonly property var v: chart.series[index].values[chart.hover]
                        text: chart.series[index].label + "   " + (v === null || v === undefined ? "—" : chart.format(v))
                        color: chart.series[index].color; font.pixelSize: 12; elide: Text.ElideNone
                    }
                }
                Words { visible: text !== ""; text: chart.hover >= 0 && chart.extraTip ? chart.extraTip(chart.hover) : ""; color: theme.dim; font.pixelSize: 12; elide: Text.ElideNone }
                Repeater {
                    model: chart.hover >= 0 ? chart.markers.length : 0
                    delegate: Words {
                        required property int index
                        readonly property var m: chart.markers[index]
                        visible: chart.hover >= 0 && Math.abs(m.t - chart.times[chart.hover]) <= chart.bucket
                        height: visible ? implicitHeight : 0
                        text: m.label; color: theme.bad; font.pixelSize: 12; elide: Text.ElideNone
                    }
                }
            }
        }
    }

    AppButton {
        text: chart.showTable ? "Hide the table" : "Show as table"
        flat: true; implicitHeight: 24; leftPadding: 0; font.pixelSize: 12; font.weight: Font.Normal
        ink: theme.dim
        onClicked: chart.showTable = !chart.showTable
    }
    // only built when asked for: 90 days of readings are thousands of rows
    Loader {
        Layout.fillWidth: true
        active: chart.showTable
        visible: active
        sourceComponent: ListView {
            implicitHeight: 220
            clip: true
            model: chart.times.length
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: Scroller {}
            header: Row {
                height: 26; spacing: 12
                Words { width: 110; text: "Time"; color: theme.dim; font.pixelSize: 12 }
                Repeater { model: chart.series.length; delegate: Words { required property int index; width: 90; text: chart.series[index].label; color: theme.dim; font.pixelSize: 12 } }
            }
            delegate: Row {
                id: tableRow
                required property int index
                height: 22; spacing: 12
                Words { width: 110; text: chart.span > 2 * 86400 ? Fmt.dateTime(chart.times[index]) : C.timeLabel(chart.times[index], chart.span); color: theme.body; font.pixelSize: 12; font.family: monoFont }
                Repeater {
                    model: chart.series.length
                    delegate: Words {
                        required property int index
                        objectName: "cell-" + tableRow.index + "-" + index
                        readonly property var v: chart.series[index].values[tableRow.index]
                        width: 90; text: v === null || v === undefined ? "—" : chart.format(v); color: theme.foreground; font.pixelSize: 12; font.family: monoFont
                    }
                }
            }
        }
    }
}
