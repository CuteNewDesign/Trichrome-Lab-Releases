// ============================================================================
//  SpectralCalibrationDialog.qml — CCM 校准与预设管理
//
//  流程: 传感器类型 → 色卡定义 → 载入三通道 (自动合成彩色预览)
//        → 旋转/翻转调整方向 → 拖 4 角点 (带目标色块标注 +
//        透视网格、像素级放大镜与精确采样区)
//        → 分析色卡 (ΔE 结果 + 逐块热力图 + 方向疑似颠倒提示)
//        → 命名保存 → 主界面选择器生效
// ============================================================================

import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import "StatusText.js" as StatusText
import SoftLoafTrichrome

Window {
    id: win
    objectName: "ccmWindow"
    readonly property bool isMac: Qt.platform.os === "osx"
    width: isMac ? Math.max(minimumWidth, Math.min(1120, Screen.desktopAvailableWidth-48)) : 1120
    height: isMac ? Math.max(minimumHeight, Math.min(800, Screen.desktopAvailableHeight-48)) : 800
    minimumWidth: 940
    minimumHeight: 660
    readonly property bool single: ctl.inputKind!=="tri"
    title: (single ? (ctl.inputKind==="white"?t("单张白光","White light"):t("单张混白","Mixed RGB")) : t("三通道","Trichrome")) + t(" · CCM 校准"," · CCM Calibration")
    color: Theme.bg
    flags: Qt.Dialog
    palette.highlight: Theme.active
    palette.highlightedText: Theme.text
    Shortcut {
        sequences: [StandardKey.Close]
        enabled: win.isMac && win.active && !orderPopup.visible && !filesPopup.visible
                 && !savePopup.visible && !confirmRemoval.visible && !managePopup.visible
        onActivated: win.close()
    }

    property bool chineseUi: true
    property bool unsaved: false
    function message(s) { return chineseUi ? s : StatusText.english(s) }
    function t(chinese, english) { return chineseUi ? chinese : english }
    ErrorGuide { id: guide; chinese: win.chineseUi; preferredTop:110 }
    function checkResult(ok, target) {
        if (!ok && win.visible) guide.show(win.message(ctl.statusText), target)
        else guide.clear()
    }
    function openWindow() {
        visible = true; raise(); requestActivate()
        refreshValidationProfiles()
        // 打开即载入内置默认色卡 (本产品透射卡的出厂参考数据);
        // 用户可用「载入测量数据…」换成自己那张卡随附的 IT8 TXT
        if (!ctl.chartLoaded) {
            const builtins = ctl.builtinChartFiles()
            if (builtins.length > 0) checkResult(ctl.loadChartDefinition(builtins[0]), referenceButton)
        }
    }

    function refreshValidationProfiles() {
        const paths = ctl.savedCalibrations()
        let items = []
        for (let i = 0; i < paths.length; ++i)
            items.push({text: ctl.calibrationDisplayName(paths[i]), value: paths[i]})
        validationProfile.model = items
        validationProfile.currentIndex = items.length ? 0 : -1
    }
    // 校准完成保存后通知外部 (主界面选择器刷新)
    signal calibrationListChanged()

    property alias controller: ctl
    CcmCalibrationController {
        id: ctl
        onStatusChanged: guide.clear()
        onCaptureFailed: function(flat) { win.checkResult(false, flat ? flatButton : targetButton) }
        onOrderRequired: function(paths,flat) {
            orderPopup.flat=flat
            orderPopup.files=paths
            channelOrder.currentIndex=0
            orderPopup.open()
        }
        onChannelsChanged: { win.unsaved = ctl.allChannelsLoaded; viewport.resetView() }
        onCornersChanged: if (ctl.allChannelsLoaded) win.unsaved = true
        onFlatChanged: if (ctl.allChannelsLoaded) win.unsaved = true
        onResultChanged: if (!ctl.solved) comparePreview.checked = false
        onCalibrationSaved: { win.calibrationListChanged(); win.refreshValidationProfiles() }
        onCalibrationDeleted: function(path) {
            if (studio.cfg.ccm === path) studio.set("ccm","")
            win.calibrationListChanged()
            win.refreshValidationProfiles()
        }
    }

    FileDialog {
        id: chartFileDialog
        title: win.t("载入色卡透射测量数据 (IT8 TXT / JSON)",
                     "Load chart measurement data (IT8 TXT / JSON)")
        nameFilters: [
            win.t("测量数据 (*.txt *.it8 *.cgats *.json)",
                  "Measurement data (*.txt *.it8 *.cgats *.json)")
        ]
        onAccepted: win.checkResult(ctl.loadChartDefinition(selectedFile), referenceButton)
    }
    FileDialog {
        id: importProfileDialog
        title: win.t("导入 CCM 存档", "Import CCM archive")
        nameFilters: ["CCM (*.ccm.json)"]
        onAccepted: win.checkResult(ctl.importCalibration(selectedFile).length > 0, presetsButton)
    }
    FileDialog {
        id: exportProfileDialog
        title: win.t("导出 CCM 存档（Mac / Windows 通用）", "Export CCM archive (Mac / Windows)")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "ccm.json"
        nameFilters: ["CCM (*.ccm.json)"]
        onAccepted: win.checkResult(ctl.exportCalibration(validationProfile.currentValue, selectedFile), presetsButton)
    }
    FileDialog {
        id: channelFileDialog
        property bool flat: false
        title: win.single ? (flat?win.t("选择一张光源图","Select flat RAW"):win.t("选择一张色卡图","Select chart RAW")) : flat ? win.t("选择三张 RGB 光源图", "Select three RGB flats")
                    : win.t("选择三张 RGB 色卡图", "Select three RGB target captures")
        fileMode: win.single ? FileDialog.OpenFile : FileDialog.OpenFiles
        nameFilters: ["Camera RAW (*.dng *.cr2 *.cr3 *.nef *.arw *.raf *.rw2 *.orf *.3fr *.fff *.iiq)", "All (*)"]
        onAccepted: {
            let paths = []
            for (let i=0; i<selectedFiles.length; ++i) paths.push(selectedFiles[i].toString())
            ctl.loadTriplet(paths, flat, "")
        }
    }

    Popup {
        id: orderPopup
        property var files: []
        property bool flat: false
        parent: win.contentItem
        anchors.centerIn: parent
        width: 450
        padding: 20
        modal: true
        focus: true
        background: Rectangle { color: Theme.panel; border.color: Theme.border; radius: 8 }
        contentItem: ColumnLayout {
            spacing: 12
            Label {
                text: orderPopup.flat ? win.t("确认光源图通道", "Confirm flat channels")
                                      : win.t("确认色卡图通道", "Confirm target channels")
                font.bold: true; color: Theme.text
            }
            Repeater {
                model: orderPopup.files
                RowLayout {
                    required property int index
                    required property string modelData
                    Layout.fillWidth: true
                    Label {
                        text: channelOrder.currentText.charAt(index)
                        font.bold: true; color: ({"R":"#ff8585","G":"#74d89b","B":"#88baff"})[text] || Theme.text
                    }
                    Label { Layout.fillWidth: true; elide: Text.ElideMiddle; color: Theme.text; text: modelData.split("/").pop() }
                }
            }
            RowLayout {
                Label { text: win.t("顺序", "Order"); color: Theme.muted }
                ThemedComboBox {
                    id: channelOrder
                    model: ["RGB","RBG","GRB","GBR","BRG","BGR"]
                }
                Item { Layout.fillWidth: true }
                ThemedButton { text: win.t("取消","Cancel"); onClicked: orderPopup.close() }
                ThemedButton {
                    text: win.t("载入","Load")
                    onClicked: {
                        orderPopup.close()
                        ctl.loadTriplet(orderPopup.files,orderPopup.flat,channelOrder.currentText)
                    }
                }
            }
        }
    }

    ColumnLayout {
        enabled: !ctl.busy
        anchors.fill: parent
        anchors.margins: 14
        spacing: 10

        Rectangle {
            Layout.fillWidth: true
            implicitHeight: inputs.implicitHeight + 20
            radius: 6; color: Theme.raised; border.color: Theme.border
            ColumnLayout {
                id: inputs
                anchors.fill: parent; anchors.margins: 10; spacing: 9
                RowLayout {
                    Layout.fillWidth: true; spacing: 8
                    Label { text: win.t("传感器","Sensor"); color: Theme.muted }
                    ThemedComboBox {
                        Layout.preferredWidth: 128; enabled: !win.single
                        textRole: "text"; valueRole: "value"
                        model: [{text:win.t("单色相机","Monochrome"),value:"mono"},
                                {text:win.t("彩色 RAW","Color RAW"),value:"bayer"}]
                        currentIndex: ctl.sensorMode==="bayer"?1:0
                        onActivated: ctl.sensorMode=currentValue
                    }
                    ThemedButton {
                        id: targetButton
                        text: ctl.allChannelsLoaded ? (win.single?win.t("色卡图  1/1","Target  1/1"):win.t("色卡图  3/3","Target  3/3")) : win.t("载入色卡图…","Load target…")
                        onClicked: { channelFileDialog.flat=false; channelFileDialog.open() }
                    }
                    ThemedButton {
                        id: flatButton
                        text: ctl.hasMeasuredFlat ? (win.single?win.t("光源图  1/1","Flat  1/1"):win.t("光源图  3/3","Flats  3/3")) : win.t("载入光源图…",win.single?"Load flat…":"Load flats…")
                        enabled: ctl.allChannelsLoaded
                        onClicked: { channelFileDialog.flat=true; channelFileDialog.open() }
                    }
                    ThemedButton {
                        text: win.t("文件详情","Files")
                        enabled: ctl.chartLoaded || ctl.allChannelsLoaded
                        onClicked: filesPopup.open()
                    }
                    Item { Layout.fillWidth: true }
                    Label { text: win.t("平场", "Flat field"); color: Theme.muted }
                    ThemedComboBox {
                        Layout.preferredWidth: 168
                        enabled: ctl.allChannelsLoaded
                        model: ctl.hasMeasuredFlat ? [win.t("关闭","Off"),win.t("自动","Auto"),win.t("实拍 · 仅色卡","Measured · chart"),win.t("实拍 · 同步底片","Measured · chart + film")]
                                                   : [win.t("关闭","Off"),win.t("自动","Auto")]
                        currentIndex: ctl.flatMode==="measured_film"?3:ctl.flatMode==="measured"?2:ctl.flatMode==="auto"?1:0
                        displayText: ctl.flatMode==="auto" && !ctl.flatActive ? win.t("自动 · 已跳过","Auto · skipped") : currentText
                        onActivated: ctl.flatMode=["off","auto","measured","measured_film"][currentIndex]
                    }
                    ThemedButton {
                        id: presetsButton
                        text: win.t("预设管理","Presets")
                        onClicked: { guide.clear(); win.refreshValidationProfiles(); managePopup.open() }
                    }
                }
                Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.line }
                RowLayout {
                    Layout.fillWidth: true; spacing: 8
                    ThemedButton { id: referenceButton; text: win.t("载入测量数据…","Load reference…"); onClicked: chartFileDialog.open() }
                    Label {
                        Layout.minimumWidth: 30; Layout.fillWidth: true
                        elide: Text.ElideMiddle; textFormat: Text.PlainText; color: Theme.muted
                        text: ctl.chartLoaded ? ctl.chartName+"  ·  "+ctl.chartRows+"×"+ctl.chartCols : win.t("未载入色卡","No chart")
                        HoverHandler { id: refHover }
                        ToolTip.visible: refHover.hovered
                        ToolTip.text: ctl.referenceFile
                    }
                    ThemedComboBox {
                        Layout.preferredWidth: win.chineseUi ? 210 : 253
                        model: [win.t("标准校准 · 3×3 CCM","Standard · 3×3 CCM"),
                                win.t("高精度 · 负片（保留明度）","Precision · Negative (lock Y)"),
                                win.t("高精度 · 反转片（校正明度）","Precision · Slide (correct L*)")]
                        currentIndex: ctl.calibrationMode
                        onActivated: ctl.calibrationMode=currentIndex
                        HoverHandler { id: modeHover }
                        ToolTip.visible: modeHover.hovered
                        ToolTip.text: win.t("高精度 RPCC：负片保留标准校准的明度，反转片同时校正明度。切换后重新分析色卡。",
                                            "RPCC: negative keeps standard CCM luminance; slide also fits lightness. Analyze again after switching.")
                    }
                    Label { text: win.t("中心采样","Sampling"); color: Theme.muted }
                    ThemedComboBox {
                        Layout.preferredWidth: 115
                        model: [win.t("稳健取样","Robust"),win.t("平均取样","Average")]
                        currentIndex: ctl.sampleMean?1:0
                        onActivated: ctl.sampleMean=currentIndex===1
                    }
                    Label { Layout.leftMargin: 8; text: win.t("采样区","Area"); color: Theme.muted }
                    Slider {
                        id: ratioSlider
                        from: 0.10; to: 0.80; stepSize: 0.01
                        value: ctl.sampleRatio
                        Layout.preferredWidth: 106; implicitHeight: 28
                        onMoved: ctl.sampleRatio=value
                        background: Rectangle {
                            x: ratioSlider.leftPadding; y: (ratioSlider.height-height)/2
                            width: ratioSlider.availableWidth; height: 4; radius: 2; color: Theme.border
                            Rectangle { width: ratioSlider.visualPosition*parent.width; height: 4; radius: 2; color: Theme.accent }
                        }
                        handle: Rectangle {
                            x: ratioSlider.leftPadding+ratioSlider.visualPosition*(ratioSlider.availableWidth-width)
                            y: (ratioSlider.height-height)/2
                            implicitWidth: 13; implicitHeight: 20; radius: 4
                            color: Theme.text; border.color: ratioSlider.pressed?Theme.accent:Theme.text
                        }
                    }
                    Label { text: Math.round(ctl.sampleRatio*100)+"%"; Layout.preferredWidth: 35; color: Theme.text }
                }
            }
        }
        RowLayout {
            Layout.fillWidth: true; spacing: 6
            OrientationButton {
                iconSource: "icons/rotate-ccw.svg"; caption: "90°"; enabled: ctl.allChannelsLoaded
                onClicked: { viewport.resetView(); ctl.rotateCounterClockwise() }
            }
            OrientationButton {
                iconSource: "icons/rotate-cw.svg"; caption: "90°"; enabled: ctl.allChannelsLoaded
                onClicked: { viewport.resetView(); ctl.rotateClockwise() }
            }
            OrientationButton {
                iconSource: "icons/flip-horizontal.svg"; caption: win.t("水平翻转","Flip H"); enabled: ctl.allChannelsLoaded
                onClicked: { viewport.resetView(); ctl.flipHorizontal() }
            }
            OrientationButton {
                iconSource: "icons/flip-vertical.svg"; caption: win.t("垂直翻转","Flip V"); enabled: ctl.allChannelsLoaded
                onClicked: { viewport.resetView(); ctl.flipVertical() }
            }
            ThemedButton {
                text: win.t("重置角点","Reset corners"); enabled: ctl.allChannelsLoaded
                onClicked: { viewport.resetView(); ctl.resetCorners() }
            }
            Item { Layout.fillWidth: true }
            ThemedButton { text: "−"; enabled: viewport.zoom>1; onClicked: viewport.scaleAt(viewport.width/2,viewport.height/2,1/1.3) }
            ThemedButton { text: Math.round(viewport.zoom*100)+"% · "+win.t("适应","Fit"); onClicked: viewport.fit() }
            ThemedButton { text: "+"; enabled: viewport.loaded && viewport.zoom<24; onClicked: viewport.scaleAt(viewport.width/2,viewport.height/2,1.3) }
            Item { Layout.fillWidth: true }
            ViewToggle { id: showOverlay; checked: true; enabled: !viewport.wiping; text: win.t("网格","Grid") }
            ViewToggle { id: comparePreview; enabled: ctl.solved; text: win.t("滑动对照","Compare") }
            ViewToggle {
                text: win.t("CCM 预览","CCM preview")
                enabled: ctl.solved && !viewport.wiping
                checked: ctl.correctedPreview
                onToggled: ctl.correctedPreview=checked
            }
        }
        CalibrationViewport {
            id: viewport
            Layout.fillWidth: true; Layout.fillHeight: true
            controller: ctl; chinese: win.chineseUi
            overlay: showOverlay.checked; compare: comparePreview.checked
        }
        RowLayout {
            Layout.fillWidth: true; Layout.minimumHeight: 42; spacing: 14
            ThemedButton {
                id: analyzeButton
                text: win.t("分析色卡","Analyze chart")
                enabled: !ctl.busy && ctl.chartLoaded && ctl.allChannelsLoaded
                onClicked: { viewport.selected=-1; win.checkResult(ctl.solve("linear_srgb_d65"), analyzeButton) }
            }
            Label {
                Layout.fillWidth: true
                color: ctl.solved ? Theme.text : Theme.muted
                font.bold: ctl.solved; elide: Text.ElideRight
                text: ctl.solved
                    ? "ΔE00   "+win.t("平均 ","Mean ")+ctl.deltaEMean.toFixed(2)
                        +"    "+win.t("最大 ","Max ")+ctl.deltaEMax.toFixed(2)
                        +"  ("+(ctl.patchOverlay[ctl.worstPatchIndex]?.name || "#"+(ctl.worstPatchIndex+1))+")"
                        +"    "+win.t("仅色度 ","Color only ")+ctl.colorError.toFixed(2)
                        +"    |ΔL*| "+ctl.meanDeltaL.toFixed(2)
                        +"    "+win.t("仅白平衡 ","WB only ")+ctl.deltaEBefore.toFixed(2)
                    : win.t("滚轮缩放 · 左键平移 · 选中角点后用方向键微调","Wheel to zoom · Drag to pan · Arrow keys to nudge a corner")
            }
            Grid {
                visible: ctl.solved && ctl.chartCols<=12 && ctl.chartRows<=6
                columns: Math.max(1,ctl.chartCols); spacing: 2
                Repeater {
                    model: ctl.solved && ctl.chartCols<=12 && ctl.chartRows<=6 ? ctl.deltaEPerPatch : []
                    Rectangle {
                        required property var modelData
                        required property int index
                        width: 9; height: 9; radius: 2
                        color: modelData<1?"#55b78a":modelData<2?"#d1aa4e":"#c56f5c"
                        ToolTip.visible: patchHover.containsMouse
                        ToolTip.text: (ctl.patchOverlay[index]?.name || index+1)+"  ΔE00 "+Number(modelData).toFixed(2)
                        MouseArea { id: patchHover; anchors.fill: parent; hoverEnabled: true }
                    }
                }
            }
            ThemedButton {
                text: win.t("保存预设…","Save preset…")
                enabled: ctl.solved && !ctl.busy
                onClicked: { saveNameField.clear(); savePopup.open() }
            }
        }
        Label {
            Layout.fillWidth: true
            visible: text.length>0
            text: /^(色卡已载入:|已载入透射测量数据:|已应用 RGB 实拍平场|已根据外围灯板估算平场|校准已保存:|已删除校准配置:)/.test(ctl.statusText)
                  ? win.message(ctl.orientationHint) : win.message(ctl.statusText || ctl.orientationHint)
            color: "#e5b371"; wrapMode: Text.WordWrap; font.pixelSize: 12
        }
    }

    component ViewToggle: ThemedButton {
        checkable: true
        checkedColor: Theme.active; checkedBorderColor: Theme.activeBorder
    }

    Popup {
        id: filesPopup
        objectName: "chartFilesPopup"
        parent: win.contentItem; anchors.centerIn: parent
        width: Math.min(win.width-52,740); modal: true; focus: true; padding: 20
        background: Rectangle { color: Theme.panel; border.color: Theme.border; radius: 8 }
        contentItem: ColumnLayout {
            spacing: 12
            Label { text: win.t("文件详情","Capture files"); font.pixelSize: 16; font.bold: true; color: Theme.text }
            Label {
                Layout.fillWidth: true; wrapMode: Text.Wrap; color: Theme.muted; textFormat: Text.PlainText
                text: win.t("测量数据：","Reference: ")+(ctl.referenceFile || "—")
            }
            RowLayout {
                Layout.fillWidth: true; spacing: 10
                Item { Layout.preferredWidth: win.single ? 86 : 28 }
                Label { Layout.fillWidth: true; Layout.preferredWidth: 1; color: Theme.muted; text: win.t("色卡图","Target") }
                Label { Layout.fillWidth: true; Layout.preferredWidth: 1; color: Theme.muted; text: win.t("光源图","Flat") }
            }
            Rectangle { Layout.fillWidth: true; height: 1; color: Theme.line }
            Repeater {
                model: ctl.channelFiles
                RowLayout {
                    required property var modelData
                    required property int index
                    Layout.fillWidth: true; spacing: 10
                    Label {
                        Layout.preferredWidth: win.single ? 86 : 28
                        color: win.single ? Theme.accent : ["#ff8585","#74d89b","#88baff"][index]
                        font.bold: true
                        text: modelData.role==="white" ? win.t("白光","White light")
                            : modelData.role==="mix" ? win.t("混白","Mixed RGB") : modelData.role
                    }
                    Label { Layout.fillWidth: true; Layout.preferredWidth: 1; color: Theme.text; text: modelData.chart || "—"; textFormat: Text.PlainText; wrapMode: Text.WrapAnywhere }
                    Label { Layout.fillWidth: true; Layout.preferredWidth: 1; color: Theme.text; text: modelData.flat || "—"; textFormat: Text.PlainText; wrapMode: Text.WrapAnywhere }
                }
            }
            ThemedButton { Layout.alignment: Qt.AlignRight; text: win.t("关闭","Close"); onClicked: filesPopup.close() }
        }
    }
    PresetDeleteDialog { id: confirmRemoval; controller: ctl; chinese: win.chineseUi }

    Popup {
        id: savePopup
        parent: win.contentItem
        anchors.centerIn: parent; modal: true; focus: true; padding: 20; width: 390
        onOpened: {saveNameField.forceActiveFocus();saveNameField.selectAll()}
        background: Rectangle { color: Theme.panel; border.color: Theme.border; radius: 9 }
        function submit() {
            if(!ctl.solved || !saveNameField.text.trim()) return
            const saved=ctl.saveCalibration(saveNameField.text.trim())
            if(saved.length>0) {win.unsaved=false;close();win.close()}
            else {
                saveError.text=win.message(ctl.statusText)
                guide.pointTo(saveError)
            }
        }
        onAboutToShow: { guide.clear(); saveError.text=""; extra.checked=false }
        contentItem: ColumnLayout {
            spacing: 12
            Label { text: win.t("保存 CCM 预设","Save CCM preset"); color: Theme.text; font.bold: true; font.pixelSize: 16 }
            Label {
                visible: ctl.hasMeasuredFlat
                Layout.fillWidth: true; wrapMode: Text.WordWrap; color: Theme.muted
                text: ctl.flatMode==="measured_film"
                    ? win.t("随预设保存实拍平场，应用于预览和 CCM 成片。","Save measured flats with the preset for preview and CCM output.")
                    : win.t("仅保存 CCM，底片不套用平场。","Save CCM only. No flat field on film.")
            }
            TextField {
                id: saveNameField
                Layout.fillWidth: true; placeholderText: win.t("预设名称","Preset name")
                maximumLength: 80; color: Theme.text; placeholderTextColor: Theme.dim; selectByMouse: true
                background: ControlSurface { outline: saveNameField.activeFocus ? Theme.accent : Theme.border }
                onAccepted: savePopup.submit()
            }
            ThemedButton {
                id: extra; checkable: true
                text: (checked?"−  ":"+  ")+win.t("光源备注（可选）","Lighting notes (optional)")
            }
            ThemedComboBox {
                visible: extra.checked; Layout.fillWidth: true
                textRole: "text"; valueRole: "value"
                model: [{text:win.t("空灯板","Blank light"),value:"blank_light"},
                        {text:win.t("橙色片基调光","Orange base"),value:"orange_base_light"},
                        {text:win.t("自定义","Custom"),value:"custom"}]
                currentIndex: ctl.lightReference==="custom"?2:ctl.lightReference==="orange_base_light"?1:0
                onActivated: ctl.lightReference=currentValue
            }
            TextField {
                visible: extra.checked; Layout.fillWidth: true
                text: ctl.setupNotes; onTextEdited: ctl.setupNotes=text
                placeholderText: win.t("光源、亮度或曝光备注","Light, levels or exposure")
                color: Theme.text; placeholderTextColor: Theme.dim
                background: ControlSurface {}
            }
            Label {
                id: saveError
                visible: text.length>0; Layout.fillWidth: true
                wrapMode: Text.Wrap; textFormat: Text.PlainText
                color: Theme.warning; font.bold: true; padding: 6
                Accessible.role: Accessible.AlertMessage
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                ThemedButton { text: win.t("取消","Cancel"); onClicked: savePopup.close() }
                ThemedButton { text: win.t("保存","Save"); enabled: ctl.solved && saveNameField.text.trim().length>0; onClicked: savePopup.submit() }
            }
        }
    }
    Popup {
        id: managePopup
        parent: win.contentItem
        anchors.centerIn: parent; modal: true; focus: true; padding: 20; width: 530
        background: Rectangle { color: Theme.panel; border.color: Theme.border; radius: 9 }
        contentItem: ColumnLayout {
            spacing: 14
            Label { text: win.t("预设管理","Manage presets"); color: Theme.text; font.bold: true; font.pixelSize: 16 }
            ThemedComboBox {
                id: validationProfile
                Layout.fillWidth: true; textRole: "text"; valueRole: "value"; model: []
                displayText: count?currentText:win.t("暂无预设","No presets")
            }
            RowLayout {
                ThemedButton { text: win.t("导入","Import"); onClicked: {managePopup.close();importProfileDialog.open()} }
                ThemedButton {
                    text: win.t("导出","Export"); enabled: validationProfile.currentIndex>=0
                    onClicked: {managePopup.close();exportProfileDialog.open()}
                }
                ThemedButton {
                    text: win.t("验证预设","Check preset")
                    enabled: !ctl.busy && ctl.allChannelsLoaded && ctl.chartLoaded && validationProfile.currentIndex>=0
                    onClicked: { managePopup.close(); win.checkResult(ctl.validateCalibration(validationProfile.currentValue), presetsButton) }
                }
                ThemedButton {
                    text: win.t("删除","Delete"); enabled: validationProfile.currentIndex>=0
                    onClicked: confirmRemoval.ask(validationProfile.currentValue,validationProfile.currentText)
                }
                Item { Layout.fillWidth: true }
                ThemedButton { text: win.t("关闭","Close"); onClicked: managePopup.close() }
            }
        }
    }
    BusyIndicator { anchors.centerIn: parent; running: ctl.busy; visible: ctl.busy }
}
