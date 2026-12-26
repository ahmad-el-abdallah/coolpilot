import QtQuick

// Text as Vibe shows it: never markup, because names and descriptions come
// from repositories.
Text {
    color: theme.body
    font.pixelSize: 14
    textFormat: Text.PlainText
    elide: Text.ElideRight
    horizontalAlignment: Text.AlignLeft // said, so it follows the layout and not the letters
    verticalAlignment: Text.AlignVCenter
}
