import QtQuick
import QtQuick.Layouts
import "Format.js" as Fmt

// The right control for one setting of the laptop, by its key (frontend/src/shared/components/SettingControl.tsx).
SettingRow {
    id: row
    property string key
    readonly property var s: store.byKey[key]
    readonly property bool real: s !== undefined
    function marksFor(setting) {
        const k = setting.key, lo = setting.min, hi = setting.max
        if (k === "cpu_max_mhz") return [2000, 2500, 3000, 3500, hi].filter(m => m >= lo && m <= hi)
        if (k === "charge_limit") return [60, 80, 100]
        if (k.indexOf("ppt_") === 0) return [lo, 35, 45, 60, hi].filter((m, i, a) => m >= lo && m <= hi && a.indexOf(m) === i)
        return []
    }

    visible: real
    height: real ? implicitHeight : 0
    objectName: "setting-" + key
    label: real ? s.label : ""
    help: real ? s.help : ""
    link: real && s.available && !s.locked && s.kind === "int" && s.default !== undefined && s.value !== s.default
          ? "reset to default (" + Fmt.withUnit(Number(s.default), s.unit) + ")" : ""
    onLinked: store.set(key, s.default)

    Words { visible: row.real && !row.s.available; text: "Not supported on this laptop"; color: theme.dim; wrapMode: Text.Wrap; Layout.fillWidth: true }
    RowLayout {
        visible: row.real && row.s.available && row.s.locked
        spacing: 8
        Glyph { name: "lock"; color: theme.dim }
        Paragraph {
            text: row.real && row.s.locked ? "Fixed at " + Fmt.withUnit(Number(row.s.value), row.s.unit) + " right now (firmware limit — on battery; plug in the charger to change it)" : ""
            color: theme.dim; Layout.fillWidth: true
        }
    }
    Toggle {
        visible: row.real && row.s.available && !row.s.locked && row.s.kind === "bool"
        on: row.real && !!row.s.value
        text: row.real ? row.s.label : ""
        onClicked: store.set(row.key, !on)
    }
    Segmented {
        visible: row.real && row.s.available && !row.s.locked && row.s.kind === "choice"
        options: row.real && row.s.choices ? row.s.choices : []
        labels: row.key === "platform_profile" ? Fmt.MODE_LABELS : ({})
        current: row.real ? row.s.value : undefined
        onPicked: (v) => store.set(row.key, v)
    }
    ValueSlider {
        id: slider
        visible: row.real && row.s.available && !row.s.locked && row.s.kind === "int"
        Layout.maximumWidth: 420
        from: row.real && row.s.min !== undefined ? row.s.min : 0
        to: row.real && row.s.max !== undefined ? row.s.max : 100
        value: row.real ? Number(row.s.value) : 0
        stepSize: row.real && row.s.unit === "MHz" ? 100 : 1
        format: v => row.real ? Fmt.withUnit(v, row.s.unit) : String(v)
        marks: row.real && row.s.kind === "int" ? row.marksFor(row.s) : []
        onCommitted: (v) => store.set(row.key, v, ok => { if (ok) slider.settled(); else slider.snapBack() })
    }
}
