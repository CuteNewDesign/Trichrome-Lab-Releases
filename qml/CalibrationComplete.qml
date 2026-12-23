import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

Dialog {
    id: notice
    required property var host
    modal: true
    anchors.centerIn: parent
    width: Math.min(480, host.width - 64)
    padding: 24
    closePolicy: Popup.CloseOnEscape
    onOpened: ok.forceActiveFocus()
    background: Rectangle {
        color: Theme.panel
        border.color: Theme.border
        radius: 10
    }
    component Copy: Label {
        Layout.fillWidth: true
        color: Theme.muted
        wrapMode: Text.Wrap
        textFormat: Text.PlainText
        lineHeight: 1.25
        font.pixelSize: 14
    }
    contentItem: ColumnLayout {
        objectName: "savedCalibrationSummary"
        spacing: 10
        Copy {
            text: notice.host.t("校准参数已保存", "Calibration saved")
            color: Theme.accent
            font.pixelSize: 21
            font.bold: true
        }
        Copy {
            text: notice.host.savedMixName.startsWith(notice.host.cfg.model + " · ")
                ? notice.host.savedMixName : notice.host.savedMixName + "   ·   " + notice.host.cfg.model
            maximumLineCount: 1
            elide: Text.ElideMiddle
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Repeater {
                model: notice.host.savedLevels.length === 3 ? ["R", "G", "B"] : []
                Rectangle {
                    id: channel
                    required property int index
                    required property string modelData
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    implicitHeight: 38
                    color: Theme.field
                    radius: 5
                    Label {
                        anchors.centerIn: parent
                        text: channel.modelData + "  " + notice.host.lightLevel(notice.host.savedLevels[channel.index])
                        color: notice.host.roleColor(channel.modelData)
                        font.pixelSize: 15
                        font.bold: true
                    }
                }
            }
        }
        Copy {
            color: lightCal.savedLamp ? Theme.accent : Theme.warning
            text: !lightCal.savedLamp
                ? notice.host.t("灯光预设未能保存。灯值可在校准首页的「校准记录」中查看。", "Preset not saved. Find the levels in Records on the calibration home screen.")
                : lightCal.savedLamp === notice.host.savedMixName
                    ? notice.host.t("可在校准首页的「灯光预设」中查看。", "Find this preset under Lamp presets on the calibration home screen.")
                    : notice.host.t("已另存为灯光预设「%1」。", "Saved as lamp preset “%1”.").arg(lightCal.savedLamp)
            maximumLineCount: 2
            elide: Text.ElideRight
        }
        Rectangle { visible: !notice.host.cfg.mono; Layout.fillWidth: true; implicitHeight: 1; color: Theme.line }
        Copy {
            visible: notice.host.customWbNeeded
            text: notice.host.t("在相机上设置自定义白平衡", "Set a custom white balance in the camera")
            color: Theme.text
            font.bold: true
        }
        Copy {
            visible: notice.host.customWbNeeded
            text: notice.host.t("拍摄空白光源，将这张照片设为相机的自定义白平衡。若无法自动对焦，请切换到手动对焦（MF）。",
                                "Photograph the blank light panel and use that shot for custom white balance. If autofocus fails, switch to manual focus (MF).")
        }
        Copy {
            visible: !notice.host.cfg.mono
            text: notice.host.t("底片拍摄", "Photographing film")
            color: Theme.text
            font.bold: true
        }
        Copy {
            visible: !notice.host.cfg.mono
            text: notice.host.completionExposure
        }
        ThemedButton {
            id: ok
            objectName: "acknowledgeCalibration"
            Layout.topMargin: 8
            Layout.fillWidth: true
            Layout.preferredHeight: 36
            text: notice.host.t("确定", "OK")
            primary: true
            onClicked: notice.host.confirmCompletion()
            Keys.onReturnPressed: click()
            Keys.onEnterPressed: click()
        }
    }
}
