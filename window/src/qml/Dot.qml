import QtQuick

// A state, always beside the words that say it.
Rectangle {
    property int level: 3 // 0 quiet, 1 look at this, 2 broken, 3 good
    width: 8; height: 8; radius: 4
    color: level === 3 ? theme.good : level === 2 ? theme.bad : level === 1 ? theme.warning : theme.outline
}
