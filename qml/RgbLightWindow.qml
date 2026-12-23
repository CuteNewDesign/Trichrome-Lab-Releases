import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs

Window {
    id: win
    objectName: "rgbControlWindow"
    readonly property bool isMac: Qt.platform.os === "osx"
    width: isMac ? Math.max(minimumWidth, Math.min(920, Screen.desktopAvailableWidth-48)) : 920
    height: isMac ? Math.max(minimumHeight, Math.min(780, Screen.desktopAvailableHeight-48)) : 780
    minimumWidth: 780
    minimumHeight: 620
    title: t("设备控制", "Device Control")
    color: Theme.bg
    flags: Qt.Dialog
    Shortcut {
        sequences: [StandardKey.Close]
        enabled: win.isMac && win.active && !firmwareConfirm.visible && !rgbLightController.otaRunning
        onActivated: win.close()
    }

    palette.window: Theme.bg
    palette.windowText: Theme.text
    palette.base: Theme.field
    palette.text: Theme.text
    palette.button: Theme.surface
    palette.buttonText: Theme.text
    palette.highlight: Theme.active
    palette.highlightedText: Theme.text

    property bool chineseUi: true
    property url pendingFirmwareUrl: ""

    // Keep the persistent device warning as the only message. Point to the
    // relevant setting where possible, otherwise highlight the warning itself.
    ErrorGuide { id: deviceGuide; chinese: win.chineseUi }
    property bool pendingErrorHighlight: false
    function highlightDeviceError() {
        pendingErrorHighlight = false
        if (!visible || !alertText.text) {
            deviceGuide.clear()
            return
        }
        // On first show, Cocoa can deliver the error before the scroll view has a viewport.
        if (pageScroll.height <= 0) {
            pendingErrorHighlight = true
            return
        }
        const error = rgbLightController.lastError
        let field = alertBanner
        if (!rgbLightController.faultMessage) {
            if (error === "Enter a name for the software preset" || error.startsWith("Software preset names"))
                field = presetNameField
            else if (error.startsWith("Enable at least one RGB channel"))
                field = lightingGroup
            else if (error.startsWith("Channel duration must be longer"))
                field = channelDurationField
        }
        const top = field.mapToItem(pageScroll, 0, 0).y
        deviceGuide.pointTo(field.visible && top >= 0 && top + field.height <= pageScroll.height ? field : alertBanner)
    }
    onVisibleChanged: Qt.callLater(win.highlightDeviceError)

    function t(chinese, english) { return chineseUi ? chinese : english }

    function localizedConnection(value) {
        if (!chineseUi) return value
        if (value === "Searching for device") return "正在查找设备"
        if (value === "Connected") return "已连接"
        if (value === "Connection failed") return "连接失败"
        if (value === "Device disconnected") return "设备已断开"
        if (value === "Disconnected by user") return "已手动断开"
        if (value === "Waiting for bootloader") return "正在等待升级模式"
        return value
    }

    function localizedError(value) {
        if (!chineseUi || !value) return value
        if (value === "Device is not connected") return "设备尚未连接"
        if (value === "Device response timed out; command was not repeated") return "设备响应超时，为避免重复执行，命令未自动重发"
        if (value === "Device is busy") return "设备正在拍摄，暂时不能修改参数"
        if (value === "Invalid parameter") return "参数不正确"
        if (value === "Unknown command or invalid command length") return "设备不支持此命令或命令长度不正确"
        if (value === "Invalid command length") return "命令长度不正确"
        if (value === "Enable at least one RGB channel before sequential shooting") return "逐通道拍摄前请至少开启一路 RGB 通道"
        if (value === "Enable at least one RGB channel before three-shot capture") return "三连拍前请至少打开一路 RGB 通道"
        if (value === "Focus light control requires device protocol 1.3 or newer") return "调节对焦灯光需要设备协议 1.3 或更高版本"
        if (value === "Focus light is fixed to mixed light in single-shot mode") return "单拍模式的对焦灯光固定为混光"
        if (value === "Custom timing is outside the allowed range") return "自定义时序超出允许范围"
        if (value === "Channel duration must be longer than the current stable and shutter time") return "每通道亮灯时间必须大于当前稳定等待与快门触发时间之和"
        if (value === "Enter a name for the software preset") return "请输入软件预设名称"
        if (value === "Software preset names can contain up to 40 characters") return "软件预设名称最多可输入 40 个字符"
        if (value === "A maximum of 32 software presets can be saved") return "最多可以保存 32 个软件预设"
        if (value === "The device must be connected and idle to apply a preset") return "应用预设前请连接设备并等待设备空闲"
        return value
    }

    function phaseName(value) {
        var zh = ["空闲", "对焦", "等待稳定", "触发快门", "等待曝光", "完成"]
        var en = ["Idle", "Focusing", "Stabilizing", "Shutter", "Exposure", "Complete"]
        var names = chineseUi ? zh : en
        return value >= 0 && value < names.length ? names[value] : "-"
    }

    function channelName(value) {
        return value === 0 ? "R" : value === 1 ? "G" : value === 2 ? "B" : "-"
    }

    function openWindow() {
        visible = true
        raise()
        requestActivate()
        rgbLightController.scanNow()
    }

    FileDialog {
        id: firmwareDialog
        title: win.t("选择设备固件", "Select Device Firmware")
        nameFilters: [win.t("固件镜像 (*.bin)", "Firmware image (*.bin)")]
        fileMode: FileDialog.OpenFile
        onAccepted: {
            win.pendingFirmwareUrl = selectedFile
            firmwareConfirm.open()
        }
    }

    Dialog {
        id: firmwareConfirm
        width: 458
        anchors.centerIn: parent
        modal: true
        title: win.t("确认固件升级", "Confirm Firmware Update")
        standardButtons: Dialog.Ok | Dialog.Cancel
        onAccepted: rgbLightController.startFirmwareUpdate(win.pendingFirmwareUrl)

        contentItem: Text {
            width: 420
            text: win.t(
                "升级期间请勿断开 USB 或关闭软件。请确认所选 .bin 固件与设备型号匹配。",
                "Do not disconnect USB or close the app during the update. Confirm that the .bin firmware matches this device.")
            color: Theme.text
            wrapMode: Text.WordWrap
            font.pixelSize: 13
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Rectangle {
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.topMargin: 12
            implicitHeight: supportText.implicitHeight + 16
            Layout.minimumHeight: implicitHeight
            color: Theme.active
            radius: 6

            Label {
                id: supportText
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.margins: 12
                text: win.t("联机控制仅支持 AIR，PRO 请手动操作。",
                            "Only AIR supports USB control. Adjust PRO manually on the light panel.")
                color: Theme.accent
                font.pixelSize: 13
                font.weight: Font.Medium
                wrapMode: Text.WordWrap
            }
        }

        Rectangle {
            id: alertBanner
            Accessible.role: Accessible.AlertMessage
            Accessible.name: alertText.text
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.topMargin: 8
            implicitHeight: alertText.implicitHeight + 22
            Layout.minimumHeight: implicitHeight
            radius: 7
            visible: rgbLightController.lastError.length > 0
                     || rgbLightController.faultMessage.length > 0
            color: rgbLightController.faultMessage.length > 0 ? "#5b3c23" : "#542f31"
            border.color: rgbLightController.faultMessage.length > 0 ? "#b88147" : "#965158"

            Text {
                id: alertText
                onTextChanged: Qt.callLater(win.highlightDeviceError)
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.margins: 11
                text: rgbLightController.faultMessage.length > 0
                    ? win.t("设备故障：", "Device fault: ") + rgbLightController.faultMessage
                    : win.localizedError(rgbLightController.lastError)
                color: rgbLightController.faultMessage.length > 0 ? "#ffe0b5" : "#ffd5d8"
                wrapMode: Text.WordWrap
                font.pixelSize: 12
            }
        }

        ScrollView {
            id: pageScroll
            onHeightChanged: if (height > 0 && win.pendingErrorHighlight) Qt.callLater(win.highlightDeviceError)
            Layout.minimumHeight: 0
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: availableWidth
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

            ColumnLayout {
                width: pageScroll.availableWidth
                spacing: 14

                Item { Layout.preferredHeight: 2 }

                RowLayout {
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    spacing: 14

                    GroupBox {
                        id: deviceStatusGroup
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        Layout.preferredHeight: 246
                        title: win.t("设备连接与状态", "Device Connection & Status")
                        topPadding: 34
                        leftPadding: 18
                        rightPadding: 18
                        bottomPadding: 18

                        background: Rectangle { radius: 8; color: Theme.panel; border.color: Theme.border }
                        label: Label {
                            x: 14
                            text: deviceStatusGroup.title
                            color: Theme.text
                            font.pixelSize: 16
                            font.weight: Font.DemiBold
                            leftPadding: 8
                            rightPadding: 8
                            background: Rectangle { color: Theme.panel }
                        }

                        ColumnLayout {
                            anchors.fill: parent
                            spacing: 8

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 10

                                Item {
                                    Layout.preferredWidth: 66
                                    Layout.preferredHeight: 66

                                    Image {
                                        objectName: "deviceLogo"
                                        anchors.fill: parent
                                        source: "image://device-logo/brand"
                                        sourceSize: Qt.size(width, height)
                                        smooth: true
                                    }
                                    ControlSurface {
                                        anchors.fill: parent
                                        radius: 15
                                        color: "transparent"
                                        outline: rgbLightController.connected ? Theme.activeBorder : Theme.border
                                    }
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Text {
                                        Layout.fillWidth: true
                                        Layout.minimumWidth: 0
                                        elide: Text.ElideRight
                                        text: rgbLightController.productModel.length > 0
                                            ? rgbLightController.productModel
                                            : win.t("设备", "Device")
                                        color: Theme.text
                                        font.pixelSize: 22
                                        font.bold: true
                                    }
                                    Text {
                                        Layout.fillWidth: true
                                        text: win.localizedConnection(rgbLightController.connectionStatus)
                                              + (rgbLightController.portName.length > 0 ? " · " + rgbLightController.portName : "")
                                        color: rgbLightController.connected ? Theme.accent : Theme.muted
                                        font.pixelSize: 12
                                        elide: Text.ElideRight
                                    }
                                }

                                RowLayout {
                                    Layout.alignment: Qt.AlignRight | Qt.AlignVCenter
                                    spacing: 6
                                    ThemedButton {
                                        text: rgbLightController.connected ? win.t("断开", "Disconnect")
                                                                           : win.t("连接", "Connect")
                                        enabled: !rgbLightController.otaRunning
                                        onClicked: rgbLightController.connected
                                            ? rgbLightController.disconnectDevice()
                                            : rgbLightController.connectDevice()
                                    }
                                    ThemedButton {
                                        text: win.t("刷新", "Refresh")
                                        enabled: rgbLightController.connected && !rgbLightController.otaRunning
                                        onClicked: rgbLightController.refreshDevice()
                                    }
                                }
                            }

                            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.line }

                            GridLayout {
                                Layout.fillWidth: true
                                columns: 2
                                columnSpacing: 10
                                rowSpacing: 4
                                Label { text: win.t("产品", "Product"); color: Theme.muted; font.pixelSize: 12 }
                                Label { Layout.fillWidth: true; text: rgbLightController.productModel || "-"; color: Theme.text; font.pixelSize: 12; elide: Text.ElideRight }
                                Label { text: win.t("序列号", "Serial"); color: Theme.muted; font.pixelSize: 12 }
                                Label { Layout.fillWidth: true; text: rgbLightController.serialNumber || "-"; color: Theme.text; font.pixelSize: 12; elide: Text.ElideRight }
                                Label { text: win.t("温度", "Temperature"); color: Theme.muted; font.pixelSize: 12 }
                                Label { Layout.fillWidth: true; text: rgbLightController.temperatureC.toFixed(1) + " °C"; color: Theme.text; font.pixelSize: 12 }
                                Label { text: win.t("硬件 / 固件", "Hardware / Firmware"); color: Theme.muted; font.pixelSize: 12 }
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 6
                                    Label {
                                        Layout.fillWidth: true
                                        text: (rgbLightController.hardwareVersion || "-") + " / " + (rgbLightController.firmwareVersion || "-")
                                        color: Theme.text
                                        font.pixelSize: 12
                                        elide: Text.ElideRight
                                    }
                                    ThemedButton {
                                        implicitHeight: 23
                                        leftPadding: 8
                                        rightPadding: 8
                                        font.pixelSize: 11
                                        text: win.t("升级", "Update")
                                        enabled: rgbLightController.connected
                                                 && !rgbLightController.shootingActive
                                                 && !rgbLightController.commandBusy
                                                 && !rgbLightController.otaRunning
                                        onClicked: firmwareDialog.open()
                                    }
                                }
                                Label { text: win.t("协议", "Protocol"); color: Theme.muted; font.pixelSize: 12 }
                                Label { Layout.fillWidth: true; text: rgbLightController.protocolVersion || "-"; color: Theme.text; font.pixelSize: 12 }
                            }
                        }
                    }

                    GroupBox {
                        id: presetGroup
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        Layout.preferredHeight: 246
                        title: win.t("软件预设", "Software Presets")
                        topPadding: 34
                        leftPadding: 18
                        rightPadding: 18
                        bottomPadding: 18
                        background: Rectangle { radius: 8; color: Theme.panel; border.color: Theme.border }
                        label: Label {
                            x: 14
                            text: presetGroup.title
                            color: Theme.text
                            font.pixelSize: 16
                            font.weight: Font.DemiBold
                            leftPadding: 8
                            rightPadding: 8
                            background: Rectangle { color: Theme.panel }
                        }

                        ColumnLayout {
                            anchors.fill: parent
                            spacing: 9

                            Text {
                                Layout.fillWidth: true
                                text: win.t(
                                    "保存在软件内部，包含 RGB 开关、亮度、对焦灯光和拍摄时间，不会写入设备内置预设。",
                                    "Saved inside the application with RGB states, brightness, focus light, and capture timing. Device presets are not changed.")
                                color: Theme.muted
                                font.pixelSize: 12
                                wrapMode: Text.WordWrap
                            }

                            ThemedComboBox {
                                id: presetCombo
                                Layout.fillWidth: true
                                textRole: "name"
                                valueRole: "index"
                                model: rgbLightController.softwarePresets
                                displayText: currentIndex >= 0
                                    ? currentText
                                    : win.t("尚未保存预设", "No saved preset")
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 6
                                ThemedButton {
                                    Layout.fillWidth: true
                                    text: win.t("应用", "Apply")
                                    enabled: presetCombo.currentIndex >= 0
                                             && rgbLightController.connected
                                             && !rgbLightController.shootingActive
                                             && !rgbLightController.otaRunning
                                    onClicked: rgbLightController.applySoftwarePreset(presetCombo.currentIndex)
                                }
                                ThemedButton {
                                    Layout.fillWidth: true
                                    text: win.t("删除", "Delete")
                                    redAccent: true
                                    enabled: presetCombo.currentIndex >= 0
                                    onClicked: rgbLightController.deleteSoftwarePreset(presetCombo.currentIndex)
                                }
                            }

                            TextField {
                                id: presetNameField
                                objectName: "devicePresetName"
                                Layout.fillWidth: true
                                placeholderText: win.t("输入预设名称", "Preset name")
                                placeholderTextColor: Theme.muted
                                color: Theme.text
                                selectByMouse: true
                                background: ControlSurface {
                                    outline: presetNameField.activeFocus ? Theme.accent : Theme.border
                                }
                            }
                            ThemedButton {
                                Layout.fillWidth: true
                                text: win.t("保存当前设置", "Save Current Settings")
                                onClicked: {
                                    rgbLightController.saveSoftwarePreset(presetNameField.text)
                                    if (rgbLightController.lastError) Qt.callLater(win.highlightDeviceError)
                                    else if (presetNameField.text.trim().length > 0)
                                        presetNameField.clear()
                                }
                            }
                        }
                    }
                }

                GroupBox {
                    id: lightingGroup
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    title: win.t("RGB 灯光", "RGB Lighting")
                    enabled: rgbLightController.connected && !rgbLightController.shootingActive
                             && !rgbLightController.otaRunning
                    topPadding: 34
                    leftPadding: 18
                    rightPadding: 18
                    bottomPadding: 18
                    background: Rectangle { radius: 8; color: Theme.panel; border.color: Theme.border }
                    label: Label {
                        x: 14
                        text: lightingGroup.title
                        color: Theme.text
                        font.pixelSize: 16
                        font.weight: Font.DemiBold
                        leftPadding: 8
                        rightPadding: 8
                        background: Rectangle { color: Theme.panel }
                    }

                    RowLayout {
                        anchors.fill: parent
                        spacing: 12

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 8

                            Repeater {
                                model: [
                                    { name: "R", color: "#d95c5c", channel: 0 },
                                    { name: "G", color: "#55b978", channel: 1 },
                                    { name: "B", color: "#5d87dc", channel: 2 }
                                ]
                                delegate: RowLayout {
                                    id: channelRow
                                    required property var modelData
                                    property bool actualEnabled: modelData.channel === 0 ? rgbLightController.redEnabled
                                        : modelData.channel === 1 ? rgbLightController.greenEnabled : rgbLightController.blueEnabled
                                    property int actualLevel: modelData.channel === 0 ? rgbLightController.redLevel
                                        : modelData.channel === 1 ? rgbLightController.greenLevel : rgbLightController.blueLevel
                                    function commitLevel(rawValue) {
                                        var numeric = Number(rawValue)
                                        if (isNaN(numeric)) numeric = actualLevel
                                        var normalized = Math.max(1, Math.min(100, Math.round(numeric)))
                                        levelSlider.value = normalized
                                        levelField.text = normalized.toString()
                                        rgbLightController.setChannelBrightness(modelData.channel, normalized)
                                    }
                                    Layout.fillWidth: true
                                    spacing: 9

                                    Rectangle { Layout.preferredWidth: 18; Layout.preferredHeight: 18; radius: 9; color: modelData.color }
                                    Label { Layout.preferredWidth: 18; text: modelData.name; color: Theme.text; font.bold: true }
                                    ThemedButton {
                                        Layout.preferredWidth: 70
                                        text: parent.actualEnabled ? win.t("开启", "On") : win.t("关闭", "Off")
                                        checked: parent.actualEnabled
                                        checkedColor: modelData.color
                                        checkedBorderColor: modelData.color
                                        onClicked: rgbLightController.setChannelEnabled(modelData.channel, !parent.actualEnabled)
                                    }
                                    Slider {
                                        id: levelSlider
                                        Layout.fillWidth: true
                                        from: 1
                                        to: 100
                                        stepSize: 1
                                        live: true
                                        onMoved: levelField.text = Math.round(value).toString()
                                        onPressedChanged: {
                                            if (!pressed) channelRow.commitLevel(value)
                                        }

                                        Binding {
                                            target: levelSlider
                                            property: "value"
                                            value: channelRow.actualLevel
                                            when: !levelSlider.pressed && !levelField.activeFocus
                                        }

                                        background: Rectangle {
                                            x: levelSlider.leftPadding
                                            y: levelSlider.topPadding + (levelSlider.availableHeight - height) / 2
                                            width: levelSlider.availableWidth
                                            height: 4
                                            radius: 2
                                            color: Theme.border

                                            Rectangle {
                                                width: levelSlider.visualPosition * parent.width
                                                height: parent.height
                                                radius: 2
                                                color: modelData.color
                                            }
                                        }

                                        handle: Rectangle {
                                            x: levelSlider.leftPadding
                                               + levelSlider.visualPosition * (levelSlider.availableWidth - width)
                                            y: levelSlider.topPadding + (levelSlider.availableHeight - height) / 2
                                            implicitWidth: 18
                                            implicitHeight: 18
                                            radius: 9
                                            color: Theme.text
                                            border.color: modelData.color
                                            border.width: 2
                                        }
                                    }
                                    TextField {
                                        id: levelField
                                        Layout.preferredWidth: 42
                                        implicitHeight: 28
                                        validator: IntValidator { bottom: 1; top: 100 }
                                        inputMethodHints: Qt.ImhDigitsOnly
                                        selectByMouse: true
                                        horizontalAlignment: Text.AlignRight
                                        color: Theme.text
                                        onEditingFinished: channelRow.commitLevel(text)
                                        Keys.onReturnPressed: focus = false
                                        background: ControlSurface {
                                            outline: levelField.activeFocus ? modelData.color : Theme.border
                                        }

                                        Binding {
                                            target: levelField
                                            property: "text"
                                            value: channelRow.actualLevel.toString()
                                            when: !levelField.activeFocus && !levelSlider.pressed
                                        }
                                    }
                                    Label { text: "%"; color: Theme.muted }
                                }
                            }
                        }

                        Rectangle { Layout.fillHeight: true; Layout.preferredWidth: 1; color: Theme.line }

                        ColumnLayout {
                            Layout.preferredWidth: 82
                            Layout.alignment: Qt.AlignVCenter
                            spacing: 8
                            ThemedButton {
                                Layout.fillWidth: true
                                leftPadding: 6
                                rightPadding: 6
                                font.pixelSize: 11
                                text: win.t("全部打开", "All On")
                                highlighted: true
                                onClicked: rgbLightController.setAllChannels(
                                    true, rgbLightController.redLevel,
                                    true, rgbLightController.greenLevel,
                                    true, rgbLightController.blueLevel)
                            }
                            ThemedButton {
                                Layout.fillWidth: true
                                leftPadding: 6
                                rightPadding: 6
                                font.pixelSize: 11
                                text: win.t("全部关闭", "All Off")
                                redAccent: true
                                onClicked: rgbLightController.setAllChannels(
                                    false, rgbLightController.redLevel,
                                    false, rgbLightController.greenLevel,
                                    false, rgbLightController.blueLevel)
                            }
                        }
                    }
                }

                GroupBox {
                    id: captureGroup
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    title: win.t("拍摄模式", "Capture Modes")
                    enabled: rgbLightController.connected && !rgbLightController.otaRunning
                    topPadding: 34
                    leftPadding: 18
                    rightPadding: 18
                    bottomPadding: 18
                    background: Rectangle { radius: 8; color: Theme.panel; border.color: Theme.border }
                    label: Label {
                        x: 14
                        text: captureGroup.title
                        color: Theme.text
                        font.pixelSize: 16
                        font.weight: Font.DemiBold
                        leftPadding: 8
                        rightPadding: 8
                        background: Rectangle { color: Theme.panel }
                    }

                    ColumnLayout {
                        anchors.fill: parent
                        spacing: 10

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 14

                            ColumnLayout {
                                Layout.preferredWidth: 142
                                spacing: 8

                                ThemedButton {
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: 34
                                    text: win.t("快速", "Fast")
                                    checked: rgbLightController.speedMode === 0
                                    enabled: !rgbLightController.shootingActive
                                    onClicked: {
                                        rgbLightController.setShutterMode(0)
                                        rgbLightController.setSpeedMode(0)
                                    }
                                }
                                ThemedButton {
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: 34
                                    text: win.t("兼容", "Compatible")
                                    checked: rgbLightController.speedMode === 1
                                    enabled: !rgbLightController.shootingActive
                                    onClicked: {
                                        rgbLightController.setShutterMode(0)
                                        rgbLightController.setSpeedMode(1)
                                    }
                                }

                                Rectangle {
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: 1
                                    color: Theme.line
                                }

                                Label {
                                    text: win.t("对焦灯光", "Focus Light")
                                    color: Theme.text
                                    font.pixelSize: 12
                                    font.weight: Font.DemiBold
                                }

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 6
                                    enabled: rgbLightController.focusChannelSupported
                                             && rgbLightController.shutterMode === 0
                                             && !rgbLightController.shootingActive
                                    ThemedButton {
                                        Layout.fillWidth: true
                                        leftPadding: 5
                                        rightPadding: 5
                                        text: win.t("混光", "Mixed")
                                        checked: rgbLightController.focusChannel === 0
                                        onClicked: rgbLightController.setFocusChannel(0)
                                    }
                                    ThemedButton {
                                        Layout.fillWidth: true
                                        leftPadding: 5
                                        rightPadding: 5
                                        text: win.t("绿光", "Green")
                                        checked: rgbLightController.focusChannel === 1
                                        onClicked: rgbLightController.setFocusChannel(1)
                                    }
                                }

                                Text {
                                    Layout.fillWidth: true
                                    text: !rgbLightController.focusChannelSupported
                                        ? win.t("需要设备协议 1.3 或更高版本", "Requires device protocol 1.3 or newer")
                                        : rgbLightController.shutterMode === 1
                                            ? win.t("单拍固定使用混光对焦", "Single-shot always uses mixed-light focus")
                                            : rgbLightController.focusChannel === 1
                                                ? win.t("对焦时临时只点亮 G 通道", "Temporarily lights only G while focusing")
                                                : win.t("对焦时保持当前灯光", "Keeps the current lights while focusing")
                                    color: Theme.dim
                                    font.pixelSize: 10
                                    wrapMode: Text.WordWrap
                                }
                            }

                            Rectangle { Layout.fillHeight: true; Layout.preferredWidth: 1; color: Theme.line }

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 8

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 8
                                    ThemedButton {
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 34
                                        text: win.t("自定义", "Custom")
                                        checked: rgbLightController.speedMode === 2
                                        enabled: !rgbLightController.shootingActive
                                        onClicked: {
                                            rgbLightController.setShutterMode(0)
                                            rgbLightController.setSpeedMode(2)
                                        }
                                    }
                                    ThemedButton {
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 34
                                        text: win.t("应用时间", "Apply Timing")
                                        highlighted: true
                                        enabled: rgbLightController.speedMode === 2
                                                 && !rgbLightController.shootingActive
                                        onClicked: rgbLightController.setSimpleCustomTiming(
                                            parseInt(focusField.text), parseInt(channelDurationField.text))
                                    }
                                }

                                GridLayout {
                                    Layout.fillWidth: true
                                    enabled: rgbLightController.speedMode === 2
                                             && !rgbLightController.shootingActive
                                    opacity: enabled ? 1.0 : 0.48
                                    columns: 3
                                    columnSpacing: 8
                                    rowSpacing: 6

                                    Label { text: win.t("对焦等待", "Focus wait"); color: Theme.muted }
                                    TextField {
                                        id: focusField
                                        Layout.preferredWidth: 92
                                        text: rgbLightController.focusMs
                                        validator: IntValidator { bottom: 1; top: 10000 }
                                        color: Theme.text
                                        horizontalAlignment: Text.AlignRight
                                        background: ControlSurface {
                                            outline: focusField.activeFocus ? Theme.accent : Theme.border
                                        }
                                    }
                                    Label { text: "ms"; color: Theme.dim }

                                    Label { text: win.t("每通道亮灯", "Per-channel light"); color: Theme.muted }
                                    TextField {
                                        id: channelDurationField
                                        Layout.preferredWidth: 92
                                        text: rgbLightController.channelDurationMs
                                        validator: IntValidator { bottom: 1; top: 71000 }
                                        color: Theme.text
                                        horizontalAlignment: Text.AlignRight
                                        background: ControlSurface {
                                            outline: channelDurationField.activeFocus ? Theme.accent : Theme.border
                                        }
                                    }
                                    Label { text: "ms"; color: Theme.dim }
                                }

                                Text {
                                    Layout.fillWidth: true
                                    text: win.t(
                                        "对焦等待发生在第一通道亮灯前；每通道亮灯时间包含稳定、快门和曝光等待。",
                                        "Focus wait occurs before the first channel lights. Per-channel time includes stabilization, shutter, and exposure waits.")
                                    color: Theme.dim
                                    font.pixelSize: 11
                                    wrapMode: Text.WordWrap
                                }
                            }

                            Rectangle { Layout.fillHeight: true; Layout.preferredWidth: 1; color: Theme.line }

                            RowLayout {
                                Layout.preferredWidth: 232
                                Layout.alignment: Qt.AlignVCenter
                                spacing: 12

                                ColumnLayout {
                                    Layout.preferredWidth: 126
                                    spacing: 6
                                    Button {
                                        id: threeShotButton
                                        Layout.alignment: Qt.AlignHCenter
                                        implicitWidth: 92
                                        implicitHeight: 92
                                        enabled: !rgbLightController.shootingActive
                                                 && !rgbLightController.commandBusy
                                        onClicked: rgbLightController.startThreeChannelShooting()
                                        contentItem: Text {
                                            text: "TRI"
                                            color: threeShotButton.enabled ? Theme.accentInk : Theme.dim
                                            font.pixelSize: 15
                                            font.bold: true
                                            horizontalAlignment: Text.AlignHCenter
                                            verticalAlignment: Text.AlignVCenter
                                        }
                                        background: Rectangle {
                                            radius: width / 2
                                            color: !threeShotButton.enabled ? Theme.raised
                                                : threeShotButton.down ? Theme.activeBorder
                                                : threeShotButton.hovered ? Qt.lighter(Theme.accent, 1.1)
                                                : Theme.accent
                                            border.color: threeShotButton.enabled ? Theme.accent : Theme.border
                                            border.width: 2
                                        }
                                    }
                                    Text {
                                        Layout.fillWidth: true
                                        text: win.t("按 R→G→B 顺序拍摄已开启通道", "Capture enabled channels in R→G→B order")
                                        color: Theme.muted
                                        font.pixelSize: 10
                                        wrapMode: Text.WordWrap
                                        horizontalAlignment: Text.AlignHCenter
                                    }
                                }

                                ColumnLayout {
                                    Layout.preferredWidth: 94
                                    spacing: 6
                                    Button {
                                        id: singleShotButton
                                        Layout.alignment: Qt.AlignHCenter
                                        implicitWidth: 64
                                        implicitHeight: 64
                                        enabled: !rgbLightController.shootingActive
                                                 && !rgbLightController.commandBusy
                                        onClicked: rgbLightController.startSingleShooting()
                                        contentItem: Text {
                                            text: win.t("单张", "Single")
                                            color: singleShotButton.enabled ? Theme.bg : Theme.dim
                                            font.pixelSize: 13
                                            font.bold: true
                                            horizontalAlignment: Text.AlignHCenter
                                            verticalAlignment: Text.AlignVCenter
                                        }
                                        background: Rectangle {
                                            radius: width / 2
                                            color: !singleShotButton.enabled ? Theme.raised
                                                : singleShotButton.down ? Theme.muted
                                                : singleShotButton.hovered ? Qt.lighter(Theme.text, 1.05)
                                                : Theme.text
                                            border.color: singleShotButton.enabled ? Theme.text : Theme.border
                                            border.width: 2
                                        }
                                    }
                                    Text {
                                        Layout.fillWidth: true
                                        text: win.t("保持拍摄前混光，只触发一次快门", "Keep the pre-capture mixed light and trigger once")
                                        color: Theme.muted
                                        font.pixelSize: 10
                                        wrapMode: Text.WordWrap
                                        horizontalAlignment: Text.AlignHCenter
                                    }
                                }
                            }
                        }

                        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.line }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 3
                            Text {
                                text: rgbLightController.shootingActive
                                    ? win.phaseName(rgbLightController.shootingPhase) + " · "
                                      + win.channelName(rgbLightController.shootingChannel) + " · "
                                      + rgbLightController.shootingStep + "/" + rgbLightController.shootingTotal
                                    : win.t("设备空闲", "Device idle")
                                color: rgbLightController.shootingActive ? Theme.accent : Theme.muted
                                font.pixelSize: 13
                            }
                            ProgressBar {
                                Layout.fillWidth: true
                                visible: rgbLightController.shootingActive
                                from: 0
                                to: Math.max(1, rgbLightController.shootingTotal)
                                value: rgbLightController.shootingStep
                            }
                        }
                    }
                }

                GroupBox {
                    id: advancedGroup
                    visible: rgbLightController.otaRunning || rgbLightController.otaStatus.length > 0
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    title: win.t("高级", "Advanced")
                    topPadding: 34
                    leftPadding: 18
                    rightPadding: 18
                    bottomPadding: 18
                    background: Rectangle { radius: 8; color: Theme.panel; border.color: Theme.border }
                    label: Label {
                        x: 14
                        text: advancedGroup.title
                        color: Theme.text
                        font.pixelSize: 16
                        font.weight: Font.DemiBold
                        leftPadding: 8
                        rightPadding: 8
                        background: Rectangle { color: Theme.panel }
                    }

                    ColumnLayout {
                        anchors.fill: parent
                        spacing: 10

                        ColumnLayout {
                            Layout.fillWidth: true
                            visible: rgbLightController.otaRunning || rgbLightController.otaStatus.length > 0
                            Text { text: rgbLightController.otaStatus; color: Theme.accent; font.pixelSize: 12 }
                            ProgressBar { Layout.fillWidth: true; from: 0; to: 100; value: rgbLightController.otaProgress }
                            ThemedButton {
                                Layout.alignment: Qt.AlignRight
                                visible: rgbLightController.otaRunning
                                redAccent: true
                                text: win.t("取消升级", "Cancel Update")
                                onClicked: rgbLightController.cancelFirmwareUpdate()
                            }
                        }
                    }
                }

                Item { Layout.preferredHeight: 14 }
            }
        }
    }
}
