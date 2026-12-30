import QtQuick
import CoolPilot

// Wipe & recover: making sure deleted files are gone, and getting deleted files back.
ScrollPage {
    id: page
    // The search opens a side by its name.
    function revealNamed(name) {
        if (name !== "wipe" && name !== "recover") return false
        window.wipeSide = name
        contentY = 0
        return true
    }
    spacing: 14
    Segmented {
        objectName: "sides"
        width: parent.width
        options: ["wipe", "recover"]
        labels: ({ wipe: "Wipe", recover: "Recover deleted files" })
        current: window.wipeSide
        onPicked: value => window.wipeSide = value
    }
    Loader { width: parent.width; source: window.wipeSide === "recover" ? "RecoverView.qml" : "WipeView.qml" }
}
