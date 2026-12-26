import QtQuick

// The buttons of one container, by what it is doing now.
Row {
    id: actions
    property var c
    property bool busy: false
    signal action(string name)
    spacing: 4
    IconButton { visible: actions.c.status === "running"; objectName: "pause"; glyph: "pause"; hint: "Pause"; enabled: !actions.busy; onClicked: actions.action("pause") }
    IconButton { visible: actions.c.status === "running" || actions.c.status === "restarting"; objectName: "restart"; glyph: "restart"; hint: "Restart"; enabled: !actions.busy; onClicked: actions.action("restart") }
    IconButton { visible: actions.c.status === "running" || actions.c.status === "restarting"; objectName: "stop"; glyph: "stop"; hint: "Stop"; enabled: !actions.busy; onClicked: actions.action("stop") }
    IconButton { visible: actions.c.status === "paused"; objectName: "unpause"; glyph: "play"; hint: "Resume"; primary: true; enabled: !actions.busy; onClicked: actions.action("unpause") }
    IconButton { visible: ["running", "restarting", "paused"].indexOf(actions.c.status) < 0; objectName: "start"; glyph: "play"; hint: "Start"; primary: true; enabled: !actions.busy; onClicked: actions.action("start") }
    IconButton { objectName: "remove"; glyph: "trash"; hint: "Remove"; danger: true; enabled: !actions.busy; onClicked: actions.action("remove") }
}
