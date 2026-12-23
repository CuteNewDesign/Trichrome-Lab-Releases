pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

ColumnLayout {
    id: panel
    required property var settings
    required property bool chinese
    required property bool watching
    objectName: "captureAutomation"
    readonly property alias folderButton: watchChoose
    readonly property string folderHint: t("设为联机目录后，新拍摄的图片会自动导入。", "New photos saved to this folder are imported automatically.") +
        (settings.auto ? t("已开启自动导出。", " Auto-export is on.") : "")
    signal edit(string field, var value)
    signal chooseFolder()
    signal openTether(string url)
    function acceptFolder(url) {
        if (url) openTether(url)
    }
    signal watchRequested(bool start)

    Layout.fillWidth: true
    Layout.minimumWidth: 0
    spacing: 6

    function t(zh, en) { return chinese ? zh : en }

    component SettingSwitch: AbstractButton {
        id: toggle
        required property string field
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        implicitHeight: 28
        checked: !!panel.settings[field]
        checkable: true
        activeFocusOnTab: true
        hoverEnabled: true
        Accessible.role: Accessible.CheckBox
        Accessible.checked: checked
        onToggled: panel.edit(field, checked)
        contentItem: RowLayout {
            spacing: 5
            Label {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: toggle.text
                color: !toggle.enabled ? Theme.dim : toggle.hovered || toggle.visualFocus ? Theme.accent : Theme.text
                elide: Text.ElideRight
                font.pixelSize: 13
            }
            ControlSurface {
                Layout.preferredWidth: 36
                Layout.preferredHeight: 20
                Layout.rightMargin: 1
                radius: height / 2
                color: !toggle.enabled ? Theme.raised : toggle.checked ? Theme.accent : Theme.field
                outline: toggle.visualFocus ? Theme.focus : toggle.checked && toggle.enabled ? Theme.accent : Theme.switchOff
                lineWidth: toggle.visualFocus ? 2 : 1
                ControlSurface {
                    anchors.verticalCenter: parent.verticalCenter
                    x: toggle.checked ? parent.width - width - 3 : 3
                    width: 14; height: width; radius: width / 2
                    lineWidth: 0
                    outline: "transparent"
                    color: !toggle.enabled ? Theme.dim : toggle.checked ? Theme.accentInk : Theme.muted
                    Behavior on x { NumberAnimation { duration: 120; easing.type: Easing.OutCubic } }
                }
            }
        }
    }

    SettingSwitch {
        objectName: "autoExportToggle"
        field: "auto"
        text: panel.t("导入后自动导出", "Auto-export on import")
        Accessible.description: autoHint.text
        ToolTip.text: autoHint.text
        ToolTip.delay: 400
        ToolTip.visible: hovered || visualFocus
    }
    Label {
        id: autoHint
        visible: !!panel.settings.auto
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        Layout.topMargin: -4
        wrapMode: Text.Wrap
        font.pixelSize: 12
        color: Theme.warning
        text: panel.settings.auto
            ? panel.t("联机导入也会自动导出。", "Tethered photos will also be exported.")
            : panel.t("先预览，确认后再手动导出。", "Preview first, then export manually.")
    }
    ThemedButton {
        id: watchChoose
        objectName: "watchChoose"
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        implicitHeight: 32
        font.pixelSize: 13
        glyph: "watch"
        text: panel.t("联机目录", "Tether folder")
        highlighted: panel.watching
        Accessible.description: panel.folderHint
        ToolTip.text: panel.folderHint
        ToolTip.visible: (hovered || visualFocus) && !down
        ToolTip.delay: 350
        onClicked: panel.chooseFolder()
    }
    ColumnLayout {
        objectName: "tetherStatus"
        visible: !!panel.settings.hot
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        spacing: 5
        // A long path must not set the minimum width of the compact sidebar.
        Item {
            Layout.fillWidth: true
            implicitHeight: pathLabel.implicitHeight
            Label {
                id: pathLabel
                objectName: "tetherPath"
                anchors.fill: parent
                text: panel.settings.hot || ""
                textFormat: Text.PlainText
                font.pixelSize: 12
                color: panel.watching ? Theme.accent : Theme.muted
                elide: Text.ElideMiddle
                ToolTip.text: text
                ToolTip.visible: pathHover.hovered && truncated
                HoverHandler { id: pathHover }
            }
        }
        SettingSwitch {
            objectName: "tetherInclude"
            field: "include"
            visible: !panel.watching
            text: panel.t("同时导入已有文件", "Include existing files")
        }
        RowLayout {
            Layout.fillWidth: true
            ThemedComboBox {
                objectName: "tetherInterval"
                readonly property var seconds: [1, 2, 5, 10]
                Layout.preferredWidth: 80
                Layout.minimumWidth: 72
                font.pixelSize: 12
                Accessible.name: panel.t("检查间隔", "Scan interval")
                model: seconds.map(value => panel.t(value + " 秒", value + " s"))
                currentIndex: Math.max(0, seconds.indexOf(panel.settings.interval))
                onActivated: function(index) { panel.edit("interval", seconds[index]) }
            }
            ThemedButton {
                objectName: "watchStart"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                highlighted: panel.watching
                text: panel.watching ? panel.t("停止联机", "Stop watching") : panel.t("开始联机", "Start watching")
                leftPadding: 4; rightPadding: 4
                font.pixelSize: 13
                onClicked: panel.watchRequested(!panel.watching)
            }
        }
    }
}
