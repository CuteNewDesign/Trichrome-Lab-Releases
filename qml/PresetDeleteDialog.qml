import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "StatusText.js" as StatusText

Popup {
    id: box
    required property bool chinese
    required property var controller
    property string path
    property string presetName
    property bool failed: false
    function ask(file, name) {
        if (!file) return
        path = file
        presetName = name
        failed = false
        open()
    }
    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true; focus: true
    width: 394; padding: 20
    closePolicy: Popup.CloseOnEscape
    background: Rectangle { color: Theme.panel; radius: 8; border.color: Theme.border }
    contentItem: ColumnLayout {
        spacing: 16
        Label {
            text: box.chinese ? "删除 CCM 预设？" : "Delete CCM preset?"
            color: Theme.text; font.bold: true; font.pixelSize: 16
        }
        Label {
            Layout.fillWidth: true; wrapMode: Text.Wrap; textFormat: Text.PlainText
            text: box.chinese ? "将永久删除「"+box.presetName+"」，此操作无法撤销。"
                              : "Permanently delete “"+box.presetName+"”? This cannot be undone."
            color: Theme.text
        }
        Label {
            visible: box.failed; Layout.fillWidth: true; wrapMode: Text.Wrap
            text: box.failed ? (box.chinese ? box.controller.statusText : StatusText.english(box.controller.statusText)) : ""
            color: "#f9ad95"
        }
        RowLayout {
            Layout.alignment: Qt.AlignRight; spacing: 10
            ThemedButton { text: box.chinese ? "取消" : "Cancel"; Layout.preferredWidth: 100; onClicked: box.close() }
            ThemedButton {
                text: box.chinese ? "删除" : "Delete"; redAccent: true
                Layout.preferredWidth: 100; enabled: !box.controller.busy && !box.failed
                onClicked: {
                    if (box.controller.deleteCalibration(box.path)) box.close()
                    else box.failed = true
                }
            }
        }
    }
}
