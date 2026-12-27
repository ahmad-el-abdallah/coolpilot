import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// A drop-down list. `options` are the values, `labels` an optional {value: words}. `current` is what the
// laptop has now; `custom` is shown when it is none of the options (the list never holds it).
ComboBox {
    id: box
    property var options: []
    property var labels: ({})
    property var current
    property string custom: ""
    signal picked(var value)

    readonly property int at: options.indexOf(current)
    function labelOf(v) { return labels[v] !== undefined ? labels[v] : String(v).replace(/_/g, " ") }

    model: options.length   // not the array itself: every poll gives a new one
    currentIndex: at
    displayText: at >= 0 ? labelOf(options[at]) : custom
    // The choice is asked, not taken: until the laptop answers the old one stays, and stays if it says no.
    onActivated: (i) => { picked(options[i]); currentIndex = Qt.binding(() => box.at) }

    implicitHeight: 30
    implicitWidth: 200
    Layout.fillWidth: true
    Layout.maximumWidth: 320
    Layout.minimumWidth: 0
    font.pixelSize: 14
    focusPolicy: Qt.StrongFocus
    hoverEnabled: true
    opacity: enabled ? 1 : .45
    Accessible.name: displayText

    background: Rectangle {
        radius: 6 * theme.round
        color: box.down || box.popup.visible ? theme.outline : box.hovered ? theme.buttonHover : theme.button
        FocusRing { corner: parent.radius; shown: box.visualFocus }
    }
    contentItem: Words {
        leftPadding: 10; rightPadding: 28
        text: box.displayText
        color: theme.foreground
        font: box.font
    }
    indicator: Glyph {
        name: "down"; size: 12; color: theme.dim
        x: box.width - width - 10
        y: (box.height - height) / 2
    }
    delegate: ItemDelegate {
        id: item
        required property int index
        width: box.width
        height: 30
        highlighted: box.highlightedIndex === index
        contentItem: Words {
            text: box.labelOf(box.options[item.index])
            color: item.index === box.at ? theme.accent : theme.foreground
            font.weight: item.index === box.at ? Font.DemiBold : Font.Normal
        }
        background: Rectangle { color: item.highlighted ? theme.button : "transparent"; radius: 4 * theme.round }
    }
    popup: Popup {
        y: box.height + 4
        width: box.width
        implicitHeight: Math.min(contentItem.implicitHeight + 8, 280)
        padding: 4
        contentItem: ListView {
            clip: true
            implicitHeight: contentHeight
            model: box.popup.visible ? box.delegateModel : null
            currentIndex: box.highlightedIndex
            ScrollBar.vertical: Scroller {}
        }
        background: Rectangle { color: theme.panel; border.color: theme.outline; radius: 6 * theme.round }
    }
    HoverHandler { cursorShape: Qt.PointingHandCursor }
}
