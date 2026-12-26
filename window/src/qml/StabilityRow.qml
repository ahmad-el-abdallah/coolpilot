import QtQuick
import QtQuick.Layouts
import "Format.js" as Fmt
import "Stability.js" as Stab

// One protection of Stability mode: whether it is included, what it does, and its value
// (frontend/src/features/power/StabilityItemRow.tsx).
Item {
    id: row
    property var item
    property bool on: false          // Stability mode is on
    property bool busy: false
    signal patch(var change, var done)
    signal reset()

    readonly property var info: Stab.INFO[item.key]
    readonly property var setting: item.setting
    readonly property bool excluded: !item.enabled
    readonly property bool isMin: item.value === Stab.MIN
    function unitFormat() { return setting.unit === "MHz" ? v => (v / 1000).toFixed(2) + " GHz" : v => v + (setting.unit ? " " + setting.unit : "") }

    objectName: "stab-" + item.key
    Layout.fillWidth: true
    implicitHeight: grid.implicitHeight + 16
    function flash() { glow.opacity = 1; fade.restart() }
    Rectangle {
        id: glow; anchors.fill: parent; radius: 8 * theme.round; opacity: 0
        color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, .16)
        NumberAnimation on opacity { id: fade; running: false; from: 1; to: 0; duration: window.reducedMotion ? 0 : 1600 }
    }
    Rectangle { height: 1; color: theme.line; anchors { left: parent.left; right: parent.right; top: parent.top } }

    GridLayout {
        id: grid
        anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter }
        columns: row.width > 760 ? 3 : 2
        columnSpacing: 16; rowSpacing: 10
        opacity: row.excluded ? .55 : 1

        Toggle {
            Layout.alignment: Qt.AlignTop
            Layout.topMargin: 2
            on: row.item.enabled
            enabled: !row.busy && row.setting.available
            text: "Include " + row.info.title
            onClicked: row.patch({ enabled: !on }, null)
        }
        ColumnLayout {
            Layout.fillWidth: true
            Layout.preferredWidth: 2
            Layout.alignment: Qt.AlignTop
            spacing: 3
            Flow {
                Layout.fillWidth: true
                spacing: 8
                Words { text: row.info.title; color: theme.foreground; font.weight: Font.Medium; height: 20 }
                Badge { visible: row.on && row.item.status === "applied"; text: "applied"; tone: "good" }
                Badge { visible: row.on && row.item.status === "different"; text: "changed since — now " + Stab.formatValue(row.item, row.setting.value); tone: "warn" }
                Badge { visible: row.on && row.item.status === "firmware"; text: "Firmware: " + row.item.skip; tone: "info" }
                Badge { visible: row.on && row.item.status === "off"; text: "not managed" }
                Badge { visible: row.on && row.item.enabled && !!row.item.note; text: row.item.note || ""; tone: "info" }
            }
            Words { text: "+ " + row.info.helps; color: theme.good; font.pixelSize: 12; wrapMode: Text.Wrap; Layout.fillWidth: true; elide: Text.ElideNone }
            Words { text: "– " + row.info.costs; color: theme.warning; font.pixelSize: 12; wrapMode: Text.Wrap; Layout.fillWidth: true; elide: Text.ElideNone }
            Flow {
                Layout.fillWidth: true
                spacing: 6
                Words {
                    color: theme.dim; font.pixelSize: 12
                    width: Math.min(implicitWidth, parent.width)
                    wrapMode: Text.Wrap; elide: Text.ElideNone
                    text: (row.setting.default !== undefined ? "Factory: " + Stab.formatValue(row.item, row.setting.default) + " · " : "")
                          + "Recommended: " + Stab.formatValue(row.item, row.item.recommended)
                          + (row.on && row.item.restore !== null && row.item.restore !== undefined ? " · turning Stability off restores " + Stab.formatValue(row.item, row.item.restore) : "")
                }
                AppButton {
                    visible: row.item.customized
                    text: "reset"; flat: true; implicitHeight: 18; leftPadding: 4; rightPadding: 4; font.pixelSize: 12; font.weight: Font.Normal
                    ink: hovered ? theme.foreground : theme.accent; enabled: !row.busy
                    onClicked: row.reset()
                }
            }
        }
        ColumnLayout {
            Layout.fillWidth: true
            Layout.preferredWidth: 2
            Layout.columnSpan: row.width > 760 ? 1 : 2
            Layout.alignment: Qt.AlignTop
            spacing: 8
            enabled: !row.busy && !row.excluded

            Words { visible: !row.setting.available; text: "Not supported on this laptop"; color: theme.dim; Layout.fillWidth: true }
            Segmented {
                visible: row.setting.available && row.setting.kind === "choice"
                options: row.setting.choices || []
                labels: row.item.key === "platform_profile" ? Fmt.MODE_LABELS : ({})
                current: row.item.value
                onPicked: (v) => row.patch({ value: v }, null)
            }
            Segmented {
                visible: row.setting.available && row.setting.kind === "bool"
                options: ["off", "on"]
                labels: ({ off: "Off", on: "On" })
                current: row.item.value ? "on" : "off"
                onPicked: (v) => row.patch({ value: v === "on" }, null)
            }
            RowLayout {
                visible: row.setting.available && row.setting.kind === "int" && Stab.POWER_DEPENDENT.indexOf(row.item.key) >= 0
                spacing: 10
                Toggle {
                    on: row.isMin
                    enabled: !row.setting.locked
                    text: "Lowest allowed"
                    onClicked: row.patch({ value: on ? (typeof row.item.target === "number" ? row.item.target : row.setting.min) : Stab.MIN }, null)
                }
                Words {
                    text: "Lowest allowed" + (row.isMin && row.item.target !== null && row.item.target !== undefined ? " (" + row.unitFormat()(Number(row.item.target)) + " now)" : "")
                    color: theme.body; font.pixelSize: 13; Layout.fillWidth: true; wrapMode: Text.Wrap; elide: Text.ElideNone
                }
            }
            RowLayout {
                visible: row.setting.available && row.setting.kind === "int" && !!row.setting.locked
                spacing: 8
                Glyph { name: "lock"; color: theme.dim }
                Words { text: "Fixed at " + (row.setting.kind === "int" ? row.unitFormat()(Number(row.setting.value)) : "") + " by firmware right now"; color: theme.dim; Layout.fillWidth: true; wrapMode: Text.Wrap; elide: Text.ElideNone }
            }
            ValueSlider {
                id: slider
                visible: row.setting.available && row.setting.kind === "int" && !row.setting.locked && !row.isMin
                Layout.maximumWidth: 420
                from: row.setting.min !== undefined ? row.setting.min : 0
                to: row.setting.max !== undefined ? row.setting.max : 100
                value: row.isMin || typeof row.item.value !== "number" ? from : Math.min(Math.max(row.item.value, from), to)
                stepSize: row.setting.unit === "MHz" ? 100 : 1
                format: row.unitFormat()
                marks: row.item.key === "cpu_max_mhz" ? [2000, 2500, 3000, 3500].filter(m => m >= from && m <= to) : row.item.key === "charge_limit" ? [60, 80, 100] : []
                onCommitted: (v) => row.patch({ value: v }, ok => { if (ok) slider.settled(); else slider.snapBack() })
            }
        }
    }
}
