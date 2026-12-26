import QtQuick
import QtQuick.Layouts

// One question with two answers. `body` is the plain sentence; anything else put inside goes under it.
// Escape and Cancel change nothing.
Sheet {
    id: confirm
    property string body
    property string okText: "OK"
    property bool danger: false
    property bool busy: false
    default property alias extra: more.data
    signal accepted()
    sheetWidth: 480

    Words { visible: confirm.body !== ""; text: confirm.body; color: theme.body; wrapMode: Text.Wrap; elide: Text.ElideNone; Layout.fillWidth: true }
    ColumnLayout { id: more; Layout.fillWidth: true; spacing: 10 }
    RowLayout {
        Layout.fillWidth: true
        spacing: 8
        Item { Layout.fillWidth: true }
        AppButton { text: "Cancel"; onClicked: confirm.close() }
        AppButton {
            text: confirm.okText
            primary: !confirm.danger; danger: confirm.danger
            enabled: !confirm.busy
            onClicked: { confirm.close(); confirm.accepted() }
        }
    }
}
