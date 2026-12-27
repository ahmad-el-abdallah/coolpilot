import QtQuick
import QtQuick.Layouts
import "Format.js" as Fmt

// Performance mode, CPU speed and CPU power limits (frontend/src/features/power/PowerPage.tsx).
ScrollPage {
    id: page
    readonly property var cpu: (sensors.data || {}).cpu || ({})
    readonly property bool boostOff: store.byKey.cpu_boost !== undefined && store.byKey.cpu_boost.value === false
    readonly property real maxMhz: store.byKey.cpu_max_mhz ? Number(store.byKey.cpu_max_mhz.value) : 0

    ColumnLayout {
        width: parent.width
        spacing: 14
        Card {
            title: "Performance mode"; subtitle: "Sets fan behaviour and power targets in firmware."
            SettingControl { key: "platform_profile" }
        }
        Card {
            title: "CPU frequency"
            subtitle: "Now: " + Fmt.ghz(page.cpu.mhz) + " average, " + Fmt.ghz(page.cpu.mhz_max) + " peak · " + Fmt.temp(page.cpu.temp)
            SettingControl { key: "cpu_boost" }
            SettingControl { key: "cpu_max_mhz" }
            Banner {
                visible: page.boostOff && page.maxMhz > 3100
                Words { text: "Boost is off, so the CPU can't go above ~3.1 GHz whatever this limit says."; color: theme.foreground; width: Math.min(implicitWidth, parent.width); wrapMode: Text.Wrap }
            }
            SettingControl { key: "cpu_min_mhz" }
            SettingControl { key: "epp" }
        }
        Card {
            title: "CPU power limits"; subtitle: "Lower watts = less heat, quieter fans, lower performance. 80 W is the factory value."
            SettingControl { key: "ppt_pl1" }
            SettingControl { key: "ppt_pl2" }
            SettingControl { key: "ppt_pl3" }
        }
    }
}
