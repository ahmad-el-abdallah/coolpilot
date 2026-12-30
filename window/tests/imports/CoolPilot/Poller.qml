import QtQuick

// The window's Poller without the polling: asks once, and again when told to.
QtObject {
    id: poller
    property string path
    property int interval
    property bool active: false
    property var data
    property string error
    function refresh() { client.call(poller, "GET", path, null, (r, error) => { poller.error = error; if (error === "") poller.data = r }) }
    function put(answer) { poller.error = ""; poller.data = answer }
    onActiveChanged: if (active) refresh()
    Component.onCompleted: if (active) refresh()
}
