import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

Sheet {
    id: sheet
    title: "Reset everything to default?"
    sheetWidth: 580
    property bool deleteProfiles: false
    Connections { target: dash; function onResetFinished() { sheet.close(); sheet.deleteProfiles = false } }

    Words { text: "This puts everything back to how it was the first time you booted:"; color: theme.foreground; wrapMode: Text.Wrap; Layout.fillWidth: true }
    Repeater {
        model: [["Power & CPU", "Balanced on battery and Turbo on the charger (switches by itself when you plug in), CPU boost on, full speed, factory power limits"],
                ["GPU", "factory Dynamic Boost and temperature target"],
                ["Fans", "factory automatic curves (Default fan mode)"],
                ["Battery", "charges to 100% again"],
                ["Stability mode", "turned off, its setup back to recommended"],
                ["Boot", "nothing is applied automatically at startup anymore"]]
        delegate: Words {
            required property var modelData
            text: modelData[0] + ": " + modelData[1]
            color: theme.body; wrapMode: Text.Wrap; Layout.fillWidth: true; Layout.leftMargin: 12
        }
    }
    Words {
        text: "Kept: crash-test logs, black-box recordings and history, screen brightness, keyboard light" + (sheet.deleteProfiles ? "" : ", and your saved profiles") + "."
        color: theme.dim; wrapMode: Text.Wrap; Layout.fillWidth: true
    }
    RowLayout {
        spacing: 10
        Toggle { on: sheet.deleteProfiles; text: "Also delete my saved profiles"; onClicked: sheet.deleteProfiles = !sheet.deleteProfiles }
        Words { text: "Also delete my saved profiles"; color: theme.foreground }
    }
    RowLayout {
        Layout.fillWidth: true
        Item { Layout.fillWidth: true }
        AppButton { text: "Cancel"; flat: true; enabled: !dash.busy; onClicked: sheet.close() }
        AppButton { text: dash.busy ? "Resetting…" : "Reset everything"; danger: true; enabled: !dash.busy; onClicked: dash.factoryReset(sheet.deleteProfiles) }
    }
}
