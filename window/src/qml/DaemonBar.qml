import QtQuick
import QtQuick.Layouts

// Start and Stop act now; "On boot" is a separate switch that lasts.
RowLayout {
    id: bar
    property var daemon
    property string busyKey
    signal action(string name)
    readonly property bool running: !!daemon && daemon.running
    readonly property bool working: busyKey.indexOf("daemon") === 0
    spacing: 14
    RowLayout {
        spacing: 8
        Words { text: "Now"; color: theme.dim; font.pixelSize: 12 }
        Badge { text: bar.running ? "Running" : "Stopped"; tone: bar.running ? "good" : "bad" }
        AppButton { objectName: "daemon-start"; text: "Start"; glyph: "play"; primary: true; implicitHeight: 24; enabled: !bar.running && !bar.working; onClicked: bar.action("start") }
        AppButton { objectName: "daemon-stop"; text: "Stop"; glyph: "stop"; implicitHeight: 24; enabled: bar.running && !bar.working; onClicked: bar.action("stop") }
    }
    RowLayout {
        spacing: 8
        Words { text: "On boot"; color: theme.dim; font.pixelSize: 12 }
        Toggle { objectName: "daemon-boot"; on: !!bar.daemon && bar.daemon.enabled; text: "Start Docker at boot"; enabled: !bar.working; onClicked: bar.action(on ? "disable" : "enable") }
        Words { text: bar.daemon && bar.daemon.enabled ? "Starts at boot" : "Manual start"; color: theme.dim; font.pixelSize: 12 }
    }
}
