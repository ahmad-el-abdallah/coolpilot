import QtQuick

// One line of text, never read as markup: names come from outside (files, containers, windows).
Text {
    color: theme.body
    font.pixelSize: 14
    textFormat: Text.PlainText
    elide: Text.ElideRight
    horizontalAlignment: Text.AlignLeft // said, so it follows the layout and not the letters
    verticalAlignment: Text.AlignVCenter
}
