pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Dialogs

ColumnLayout {
    id: panel
    objectName: "inputProfilePanel"
    required property bool zh
    required property var profile
    required property bool selected
    required property bool bypassed
    required property bool embedding
    required property bool busy
    required property bool watching
    required property bool hasFrame
    required property bool applied
    required property bool otherCalibration
    required property string error
    readonly property bool loaded: !!profile.id
    readonly property bool skipped: selected && bypassed
    readonly property string kind: (profile.type || "").toUpperCase()
    readonly property string status: skipped ? t("已跳过", "Bypassed")
        : !selected ? t("已关闭", "Off")
        : embedding ? t("嵌入", "Embed")
        : applied ? t("已应用", "Applied")
        : hasFrame ? t("待验证", "Pending") : t("已载入", "Loaded")
    signal loadRequested(string path)
    signal toggleRequested(bool value)
    signal removeRequested()
    signal resumeRequested()
    spacing: 7
    Layout.fillWidth: true
    Layout.minimumWidth: 0

    function t(cn, en) { return zh ? cn : en }
    function choose(dcp) {
        picker.dcp = dcp
        picker.open()
    }
    FileDialog {
        id: picker
        property bool dcp: false
        title: dcp ? panel.t("载入相机 DCP", "Load camera DCP")
                   : panel.t("载入 RGB 输入 ICC", "Load RGB input ICC")
        nameFilters: dcp ? ["DCP (*.dcp *.DCP)"] : ["ICC / ICM (*.icc *.icm *.ICC *.ICM)"]
        fileMode: FileDialog.OpenFile
        onAccepted: panel.loadRequested(selectedFile.toString())
    }

    component ButtonBase: ThemedButton {
        Layout.minimumWidth: 28
        implicitHeight: 30
        leftPadding: 6
        rightPadding: 6
        padding: 4
        font.pixelSize: 13
    }
    RowLayout {
        Layout.fillWidth: true
        Layout.topMargin: 3
        spacing: 7
        Label {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            text: panel.t("外部配置", "Input profile")
            font.pixelSize: 14
            font.weight: Font.DemiBold
            color: Theme.text
            elide: Text.ElideRight
        }
        Label {
            visible: panel.loaded || panel.busy
            text: panel.busy ? panel.t("读取中…", "Reading…") : panel.status
            color: panel.skipped ? Theme.warning : panel.selected || panel.busy ? Theme.accent : Theme.muted
            font.pixelSize: 12
        }
    }
    RowLayout {
        Layout.fillWidth: true
        spacing: 6
        enabled: !panel.busy && !panel.watching
        ButtonBase {
            objectName: "loadIcc"
            glyph: "file"
            Layout.fillWidth: true
            Layout.preferredWidth: 1
            text: panel.t("载入 ICC", "Load ICC")
            Accessible.description: panel.t("RGB 输入配置，支持 ICC 和 ICM", "RGB input profile, ICC or ICM")
            highlighted: panel.selected && !panel.skipped && panel.kind === "ICC"
            onClicked: panel.choose(false)
        }
        ButtonBase {
            objectName: "loadDcp"
            glyph: "file"
            Layout.fillWidth: true
            Layout.preferredWidth: 1
            text: panel.t("载入 DCP", "Load DCP")
            Accessible.description: panel.t("匹配相机或三拍系统的 DCP", "DCP for this camera or trichrome setup")
            highlighted: panel.selected && !panel.skipped && panel.kind === "DCP"
            onClicked: panel.choose(true)
        }
    }
    RowLayout {
        Layout.fillWidth: true
        visible: panel.loaded
        spacing: 4
        Label {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            text: panel.profile.file || ""
            font.pixelSize: 12
            textFormat: Text.PlainText
            elide: Text.ElideMiddle
            color: panel.selected && !panel.skipped ? Theme.text : Theme.muted
            Accessible.description: [panel.profile.name, panel.profile.model].filter(Boolean).join(" · ")
            ToolTip.visible: tip.hovered
            ToolTip.text: (text + "\n" + Accessible.description).replace(/&/g,"&amp;").replace(/</g,"&lt;")
            HoverHandler { id: tip }
        }
        ButtonBase {
            objectName: "profileToggle"
            enabled: !panel.busy
            highlighted: panel.selected && !panel.skipped
            text: panel.skipped ? panel.t("切回渲染", "Render")
                : panel.selected ? panel.t("停用", "Disable") : panel.t("启用", "Enable")
            Accessible.name: text + " " + panel.kind
            onClicked: panel.skipped ? panel.resumeRequested() : panel.toggleRequested(!panel.selected)
        }
        ButtonBase {
            objectName: "profileRemove"
            enabled: !panel.busy
            Layout.preferredWidth: 28
            text: "×"
            Accessible.name: panel.t("移除输入配置", "Remove input profile")
            ToolTip.text: Accessible.name
            ToolTip.visible: hovered || visualFocus
            onClicked: panel.removeRequested()
        }
    }
    Label {
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        visible: text.length > 0
        textFormat: Text.PlainText
        font.pixelSize: 12
        wrapMode: Text.Wrap
        color: panel.error ? Theme.error : panel.skipped ? Theme.warning : Theme.muted
        text: panel.error || (panel.watching ? panel.t("停止联机后可载入配置。", "Stop watching to load a profile.")
            : panel.skipped ? panel.t("原生格式跳过输入配置。", "Native output skips this profile.")
            : panel.otherCalibration ? panel.t("启用外部配置将替换当前校准。", "Enabling a profile replaces the current calibration.")
            : panel.selected && panel.kind === "DCP" && !panel.profile.embeddable
                ? panel.t("此 DCP 仅供渲染，不允许嵌入。", "This DCP permits rendering only.") : "")
    }
}
