import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import "StatusText.js" as StatusText

ApplicationWindow {
    id: root
    width: Math.max(1030,Math.min(1490,Screen.desktopAvailableWidth-48))
    height: Math.max(660,Math.min(940,Screen.desktopAvailableHeight-80))
    minimumWidth: 1000; minimumHeight: 620
    visible: true
    title: Qt.application.displayName
    flags: Qt.platform.os === "windows"
        ? Qt.Window | Qt.FramelessWindowHint | Qt.WindowSystemMenuHint
          | Qt.WindowMinMaxButtonsHint | Qt.WindowCloseButtonHint
        : Qt.Window
    property real nativeTitleInset: isMac ? 84 : 0
    property real nativeTitleHeight: 50
    // Qt 6.9+ applies the safe area again when the native toolbar reappears.
    Binding {
        target: root.isMac && "topPadding" in root ? root : null
        property: "topPadding"
        value: 0
    }
    color: Theme.bg
    palette.window: Theme.panel
    palette.windowText: Theme.text
    palette.base: Theme.raised
    palette.text: Theme.text
    palette.button: Theme.surface
    palette.buttonText: Theme.text
    palette.highlight: Theme.accent
    palette.highlightedText: Theme.accentInk
    readonly property bool isMac: Qt.platform.os === "osx"
    readonly property bool macDeviceBusy: isMac && (rgbLightController.otaRunning || rgbLightController.airPending)
    readonly property var c: studio.cfg
    readonly property string uiTone: studio.uiTone
    Binding { target: Theme; property: "tone"; value: root.uiTone }
    readonly property bool zh: !!c.zh
    readonly property bool tri: c.kind==="tri"
    readonly property bool embedDcp: c.format==="dng_profile"
    readonly property bool nativeOutput: embedDcp||c.format==="dng_dcp"||c.format==="dng_native_linear"||c.format==="tiff_native_linear"
    readonly property var inputProfile: c.inputProfile || ({})
    readonly property bool external: !!c.profileEnabled && (!nativeOutput || embedDcp)
    readonly property bool canEmbed: tri && !!c.profileEnabled && inputProfile.type==="dcp" && !!inputProfile.embeddable
    readonly property string method: external ? (inputProfile.type || "").toUpperCase() : "CCM"
    readonly property bool showStrip: stripOn && rows.length>0
    readonly property bool compactRecipes: height < 835 || !rightOn
    property int inputPage: 0
    property int outputPage: 0
    onOutputPageChanged: if(outputs.contentItem) outputs.contentItem.contentY=0
    readonly property bool shortWindow: height < 690
    property string recipeName: ""
    readonly property bool hasFlat: !!(c.flatProfile && c.flatProfile.id)
    readonly property bool useFlat: hasFlat && !!c.flatEnabled && !nativeOutput
    readonly property string flatFiles: hasFlat ? (c.flatProfile.files || []).map(function(p,i){
        return (root.tri ? "RGB"[i]+": " : "")+p.split("/").pop()
    }).join("\n") : ""
    readonly property bool calibrated: external || (!!c.ccm && !nativeOutput)
    onCalibratedChanged: compare=2
    readonly property var rows: studio.rows
    readonly property var frame: rows[studio.current] || ({})
    readonly property int selectedCount: rows.filter(function(v){return v.checked}).length
    readonly property int errors: rows.filter(function(v){return v.status==="error"}).length
    property bool closingOk: false
    property bool finishing: false
    Timer{interval:200;running:root.finishing;repeat:true;onTriggered:if(!studio.busy&&!studio.flatBusy&&!studio.profileBusy&&!chart.controller.busy&&!lightCal.busy&&!root.macDeviceBusy){root.closingOk=true;Qt.quit()}}
    property bool cropping: false
    property real cropAngle: 0
    onCroppingChanged: if (!cropping) studio.endCrop()
    onRevisionReadyChanged: if (!revisionReady) cropping = false
    property int compare: 2
    property real divider: 0.50
    property bool leftOn: true
    property bool rightOn: true
    property bool stripOn: true
    property var profiles: []
    property string filter: "all"
    property string action: ""
    property int anchorFrame: -1
    function inFilter(row) {
        return filter === "all" || (filter === "checked" ? row.checked : row.status === filter)
    }
    // Navigate the visible frames by source index, without changing export marks.
    readonly property var navigation: {
        const index = studio.current
        if (filter === "all")
            return { back: index - 1, forward: index + 1 < rows.length ? index + 1 : -1,
                     position: index + 1, count: rows.length }
        let back = -1, forward = -1, position = 0, count = 0
        for (let i = 0; i < rows.length; ++i) {
            if (!inFilter(rows[i])) continue
            ++count
            if (i < index) back = i
            else if (i === index) position = count
            else if (forward < 0) forward = i
        }
        return { back, forward, position, count }
    }
    function stepFrame(direction) {
        const target = direction < 0 ? navigation.back : navigation.forward
        if (target < 0 || target >= rows.length) return
        anchorFrame = target
        studio.select(target)
        Qt.callLater(revealFrame)
    }
    readonly property bool canCloseFrame: studio.current >= 0 && studio.current < rows.length
        && !studio.remaining && !studio.watching && !studio.flatBusy && !studio.profileBusy && !finishing
    function closeCurrentFrame() {
        if (!canCloseFrame) return
        // Prefer the next visible frame, then the previous one. Indices shift on removal.
        const index = studio.current
        const target = navigation.forward >= 0 ? navigation.forward - 1 : navigation.back
        studio.clear(index)
        if (target < 0) filter = "all"
        else if (target !== studio.current) studio.select(target)
        anchorFrame = studio.current
        Qt.callLater(revealFrame)
    }
    function revealFrame() {
        if (stripOn && studio.current >= 0 && navigation.position > 0)
            strip.positionViewAtIndex(studio.current, ListView.Contain)
    }
    onStripOnChanged: if (stripOn) Qt.callLater(revealFrame)
    function t(a,b){return zh?a:b}
    function localizedError(message) {
        const parts = message.split(" / ")
        return zh ? parts[parts.length-1] : parts[0]
    }
    function importUrls(urls) {
        const list=[]
        for(let i=0;i<urls.length;++i)list.push(urls[i].toString())
        if(list.length===1 && /\.(icc|icm|dcp)$/i.test(list[0])){
            leftOn=true;inputPage=0
            studio.loadInputProfile(list[0])
        } else studio.add(list)
    }
    function explain(s){return !s?"":zh?s:StatusText.english(s.split(" / ")[0])}
    function refresh(){
        let paths=chart.controller.savedCalibrations()
        let choices=[]
        for(let p of paths)if(studio.profileKind(p)===c.kind)choices.push(p)
        profiles=choices
    }
    onTriChanged: compare=2
    Shortcut{sequence:StandardKey.SelectAll;onActivated:studio.check(0,root.rows.length-1,true)}
    Shortcut {
        objectName: "closeImageShortcut"
        sequence: "Ctrl+W" // Qt maps Ctrl to Command on macOS.
        autoRepeat: false
        enabled: !root.cropping && root.active && !root.finishing && !confirm.visible && !alertBox.visible && !flatOrder.visible
                 && (root.canCloseFrame || (root.isMac && !root.rows.length))
        onActivated: root.rows.length ? root.closeCurrentFrame() : root.close()
    }
    Component.onCompleted: {
        if (isMac) {
            // Use the available desktop size only at startup. AppKit can
            // report a new work area after the user has resized the window.
            const initialSize = Qt.size(width, height)
            width = initialSize.width
            height = initialSize.height
        }
        refresh()
    }
    ErrorGuide {
        id: guide
        chinese: root.zh
        visible: !root.finishing && !confirm.visible && !alertBox.visible && !flatOrder.visible
        property string area: ""
    }
    Connections {
        target: studio
        property string oldKind:""
        function onCropSourceChanged() {
            if (studio.cropRevision < 0) root.cropping = false
        }
        function onOperationResumed(area) {
            if (area === guide.area) guide.clear()
        }
        function onOperationFailed(area, message) {
            if (!guide.visible) return
            let reason = root.localizedError(message)
            let action = ""
            let target = null
            guide.area = area
            switch (area) {
            case "folder":
                guide.area = "import"
                reason = root.t("未找到可导入的 RAW 文件", "No supported RAW files found")
                action = root.t("请检查文件夹内容，或重新选择文件夹。", "Check the contents or choose another folder.")
                target = root.leftOn ? appendFolder : startFolder
                break
            case "files":
                guide.area = "import"
                reason = root.t("未找到可导入的 RAW 文件", "No supported RAW files found")
                action = root.t("请检查文件格式，重新选择原片。", "Check the format and choose the original files.")
                target = root.leftOn ? appendFiles : startFiles
                break
            case "mixedFiles":
            case "whiteFiles":
            case "singleFiles": {
                guide.area = "import"
                const mode = area === "mixedFiles" ? root.t("单张 RAW · RGB 混光", "Single RAW · Mixed RGB")
                           : area === "whiteFiles" ? root.t("单张 RAW · 白光", "Single RAW · White")
                           : root.t("对应的单张 RAW 模式", "the matching Single RAW mode")
                action = (studio.waiting || studio.rows.length)
                    ? root.t("如需导入跳过的文件，请先处理并清空当前批次，再将「输入方式」改为「%1」。",
                             "To import the skipped files, finish and clear this batch, then change Capture mode to %1.").arg(mode)
                    : root.t("请将「输入方式」改为「%1」，再重新导入。",
                             "Change Capture mode to %1 and import again.").arg(mode)
                if (root.leftOn && inputs.contentItem) inputs.contentItem.contentY = 0
                target = root.leftOn ? captureMode : leftGrip
                break
            }
            case "sequence":
                guide.area = "import"
                action = studio.watching
                    ? root.t("请补齐缺少的原片，或停止联机后核对这一组。", "Add the missing shots or stop tethering to review the group.")
                    : root.t("请补齐缺少的原片。若三张齐全，核对顺序后可清空并按文件名配组。", "Add missing shots. If all three are present, check the order, clear and group by filename.")
                target = studio.watching ? captureAutomation.folderButton : (root.leftOn ? appendFiles : startFiles)
                break
            case "unpaired":
                guide.area = "import"
                action = root.t("请补齐同一格的 R、G、B 原片。选错了？清空后再切换输入方式。",
                                "Add the missing channels from the same frame, or clear the selection and change Capture mode.")
                target = root.leftOn ? appendFiles : startFiles
                break
            case "watch": target = captureAutomation.folderButton; break
            case "profile": target = calibrationTab; break
            case "output": target = outputDirectory; break
            case "clear": target = clearPending.visible ? clearPending : clearFrames; break
            case "queue": target = queueStatus; break
            case "preview":
                target = previewError
                if (root.frame.name) reason = root.frame.name + " · " + reason
                break
            case "export":
                reason = root.t("导出失败：", "Export failed: ") + reason
                target = retryFailed
                break
            }
            guide.show(reason, target, action)
        }
        function onChanged(){if(root.c.kind!==oldKind){oldKind=root.c.kind;root.refresh()}}
        function onFlatOrderRequired(files){
            if(root.finishing)return
            flatOrder.files=files
            channelOrder.currentIndex=0
            flatOrder.open()
        }
        function onFlatRejected(message){
            if(root.finishing)return
            const parts=message.split(" / ")
            alertText.text=root.zh?parts[parts.length-1]:parts[0]
            alertBox.open()
        }
    }
    onClosing: function(e){
        if(!closingOk && (finishing || confirm.visible)){e.accepted=false;return}
        if(macDeviceBusy){
            e.accepted=false
            alertText.text=rgbLightController.otaRunning
                ?t("固件升级中，请完成后再关闭。","Wait for the firmware update before closing.")
                :t("正在核对 AIR 灯值，请稍后再关闭。","Wait for AIR verification before closing.")
            alertBox.open()
            return
        }
        if(!closingOk&&(rows.length||studio.flatBusy||studio.profileBusy||studio.watching||studio.remaining||studio.waiting||chart.unsaved||chart.controller.busy||lightCal.busy||lightDialog.visible||(isMac&&rgbLightController.shootingActive))){
            e.accepted=false;action="close";confirm.open()
        }
    }
    readonly property var meta: studio.details
    readonly property bool original: calibrated && compare===0
    readonly property bool canPickLens:!nativeOutput&&revisionReady&&meta.match!=="found"&&!!(meta.lensOptions&&meta.lensOptions.length)
    readonly property string capture: [meta.camera,meta.matchedName||meta.lens].filter(Boolean).join("    /    ")
    readonly property string applied: [meta.dist?t("畸变","Distortion"):"",meta.vig?t("暗角","Vignette"):"",
        meta.ca?t("色差","CA"):"",meta.flat?(meta.flatSource==="independent"?t("独立平场","Custom flat"):t("预设平场","CCM flat")):""].filter(Boolean).join(" · ")
    readonly property string reading: [meta.exposure,nativeOutput?"Native RGB":applied,original?meta.beforeRange:meta.range].filter(Boolean).join("   |   ")
    readonly property string lensNote: nativeOutput?t("原生输出不使用镜头校正","Off for native output"):
        !studio.revision?t("从原片读取镜头信息","From source metadata"):
        canPickLens&&!meta.knownBody&&meta.match!=="manual"?t("请核对卡口与画幅","Check mount and crop"):
        meta.match==="ambiguous"?t("多个匹配，请选择镜头","Multiple matches · Select a lens"):
        meta.match==="unknown"?(canPickLens?t("未匹配 · 可手动选择","No match · Choose manually"):t("无兼容参数，已跳过","No compatible profile")):
        meta.flat?t("已应用：","Applied: ")+applied:
        !c.dist&&!c.vig&&!c.ca?t("镜头校正已关闭","Corrections off"):
        !meta.dist&&!meta.vig&&!meta.ca?t("无对应参数，已跳过","No matching coefficients"):
        t("已应用：","Applied: ")+applied
    readonly property color accent:Theme.accent
    component LensSwitch: Btn {
        required property string field
        readonly property bool bypassed:field==="vig"&&(root.useFlat||!!root.meta.flat)
        enabled:!root.nativeOutput&&!bypassed
        highlighted:enabled&&!!root.c[field]
        glyph:field==="vig"?"vignette":field==="dist"?"warp":"prism"
        objectName:field+"Correction"
        Layout.fillWidth:true;Layout.preferredWidth:1;Layout.minimumWidth:38
        leftPadding:2;rightPadding:2
        font.pixelSize:12
        Accessible.role:Accessible.CheckBox
        Accessible.checked:highlighted
        Accessible.name:text
        ToolTip.visible:hovered||visualFocus
        ToolTip.text:bypassed?root.t("已用实拍平场，跳过暗角","Flat applied instead of vignette"):
            !highlighted||!root.revisionReady?text:root.meta[field]?root.t("已应用","Applied"):root.t("没有适用参数","No matching coefficients")
        onClicked:studio.set(field,!root.c[field])
    }
    readonly property bool revisionReady: studio.revision>0
    component Btn: ThemedButton {
        implicitHeight: 30
        Layout.minimumWidth: 28
        leftPadding: 9;rightPadding: 9
        font.pixelSize: 13
    }
    component Txt: Label {
        color:Theme.muted;font.pixelSize:13;elide:Text.ElideRight;textFormat:Text.PlainText
    }
    component Head: Txt {
        color:Theme.text;font.weight:Font.DemiBold;font.pixelSize:14;Layout.topMargin:root.shortWindow?2:4
    }
    component ToolTabs: ControlSurface {
        property alias buttons: tabRow.data
        Layout.fillWidth: true
        implicitHeight: root.shortWindow ? 48 : 58
        color: Theme.field
        outline: Theme.line
        radius: 7
        RowLayout {
            id: tabRow
            anchors.fill: parent
            anchors.margins: 3
            spacing: 3
        }
    }
    component ToolTab: Btn {
        id: control
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.preferredWidth: 1
        Accessible.role: Accessible.PageTab
        Accessible.selected: highlighted
        Accessible.name: text
        padding: 0
        leftPadding: 0; rightPadding: 0
        subtle: true
        contentItem: Column {
            spacing: 3
            topPadding: Math.max(0, (height - implicitContentHeight) / 2)
            readonly property real implicitContentHeight: emblem.height + spacing + caption.height
            StudioIcon {
                id: emblem
                anchors.horizontalCenter: parent.horizontalCenter
                symbol: control.glyph
                ink: caption.color
                implicitWidth: root.shortWindow ? 15 : 18
            }
            Txt {
                id: caption
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                text: control.text
                font.pixelSize: 12
                font.weight: control.highlighted ? Font.DemiBold : Font.Normal
                color: control.highlighted ? Theme.accent : control.hovered ? Theme.text : Theme.muted
            }
        }
    }
    component Rule: Rectangle {color:Theme.line;Layout.fillWidth:true;implicitHeight:1;Layout.topMargin:root.shortWindow?2:4;Layout.bottomMargin:2}
    component Choice: ThemedComboBox {
        property string field
        property var codes: []
        property int fallback: 0
        Layout.fillWidth:true;Layout.minimumWidth:40
        font.pixelSize:13
        currentIndex: {let i=codes.indexOf(root.c[field]);return i<0?fallback:i}
        onActivated: function(index){studio.set(field,codes[index])}
    }
    component Toggle: Btn {
        property string field
        Layout.minimumWidth:42
        highlighted:!!root.c[field]
        Layout.fillWidth:true
        Accessible.role: Accessible.CheckBox
        Accessible.checked: highlighted
        glyph:highlighted?"check":""
        onClicked:studio.set(field,!root.c[field])
    }
    component Entry: TextField {
        Layout.fillWidth:true;Layout.minimumWidth:42
        font.pixelSize:12;color:Theme.text;placeholderTextColor:Theme.dim;implicitHeight:29
        background:ControlSurface{outline:parent.activeFocus?Theme.activeBorder:Theme.border}
    }
    component OutputRow: GridLayout {
        columns:root.height>=800?1:2;rowSpacing:4
        required property string caption
        property alias field: box.field
        property alias codes: box.codes
        property alias model: box.model
        Layout.fillWidth:true
        Txt { text:parent.caption; Layout.preferredWidth:parent.columns===1?implicitWidth:root.zh?65:80; font.pixelSize:12 }
        Choice {
            id:box
            Accessible.name:parent.caption
            font.pixelSize:root.width<1210?12:13
            popup.width:Math.max(width,166)
        }
    }
    component RecipePanel: ColumnLayout {
        spacing:8
        Head{text:root.t("转档配方","Recipes")}
        ThemedComboBox {
            Layout.fillWidth:true;Layout.minimumWidth:50
            model:studio.recipes
            currentIndex:-1
            displayText:model.length?root.t("载入已存配方…","Load a recipe…"):root.t("尚未保存","No recipes")
            enabled:model.length>0
            onActivated:function(i){root.recipeName=model[i];studio.recipe(model[i],"load")}
        }
        RowLayout{
            Entry{placeholderText:root.t("配方名称","Recipe name");text:root.recipeName;onTextEdited:root.recipeName=text}
            Btn{glyph:"save";text:root.t("保存","Save");enabled:root.recipeName.trim().length>0;onClicked:studio.recipe(root.recipeName,"save")}
            Btn{
                text:"×"
                enabled:studio.recipes.indexOf(root.recipeName.trim())>=0
                Accessible.name:root.t("删除配方","Delete recipe")
                onClicked:{studio.recipe(root.recipeName,"delete");root.recipeName=""}
            }
        }
    }
    component FooterPopup: Popup {
        width:285
        y:-height-9
        padding:14
        focus:true
        closePolicy:Popup.CloseOnEscape|Popup.CloseOnPressOutsideParent
        background:ControlSurface{color:Theme.panel;outline:Theme.border;radius:8}
    }
    component PathLabel: Txt {
        Layout.fillWidth:true;Layout.maximumWidth:245;elide:Text.ElideMiddle
        color:Theme.muted
        ToolTip.visible:pathHover.hovered&&truncated; ToolTip.text:text
        HoverHandler{id:pathHover}
    }
    SpectralCalibrationDialog {id:chart;chineseUi:root.zh;onCalibrationListChanged:root.refresh()}
    RgbLightWindow{id:lights;chineseUi:root.zh}
    LightCalibrationWindow{id:lightDialog;zh:root.zh;onOpenDevice:lights.openWindow()}
    function openLight(){lightDialog.start()}
    function checkLamp(){
        let v=c.light,device=rgbLightController
        if(!v||!v.verified||c.lightLocked)return
        if(!device.connected||[device.redEnabled?device.redLevel:0,device.greenEnabled?device.greenLevel:0,device.blueEnabled?device.blueLevel:0].join()!==v.knobs.join()||
            (v.model==="AIR"?!device.airDevice:!device.productModel.toUpperCase().includes(v.model))||
            (v.device&&v.device.serial&&v.device.serial!==device.serialNumber))
            studio.set("lightLocked",true)
    }
    Connections {
        target:rgbLightController
        function onStateChanged(){root.checkLamp()}
        function onDeviceInfoChanged(){root.checkLamp()}
        function onConnectionChanged(){root.checkLamp()}
    }
    SettingsWindow{id:about;chineseUi:root.zh}
    FileDialog {
        id:files; fileMode: FileDialog.OpenFiles
        onAccepted:root.importUrls(selectedFiles)
    }
    FileDialog {
        id:flatDialog
        title:root.tri?root.t("选择 R、G、B 三张空灯板 RAW","Choose three RGB flat RAWs"):
                       root.t("选择一张空灯板 RAW","Choose a blank light panel RAW")
        fileMode:root.tri?FileDialog.OpenFiles:FileDialog.OpenFile
        onAccepted:{
            const paths=[]
            for(let i=0;i<selectedFiles.length;++i)paths.push(selectedFiles[i].toString())
            studio.loadFlat(paths,"")
        }
    }
    Popup {
        visible:studio.flatBusy||studio.profileBusy
        anchors.centerIn:parent;modal:true;focus:true;closePolicy:Popup.NoAutoClose
        padding:20
        background:Rectangle{radius:6;color:Theme.panel;border.color:Theme.border}
        contentItem:Txt{color:Theme.text;text:studio.profileBusy?root.t("正在验证输入配置…","Checking profile…"):root.t("正在分析平场光源图…","Analyzing flat-field RAWs…")}
    }
    Dialog {
        id:flatOrder
        property var files:[]
        anchors.centerIn:parent;modal:true;focus:true;width:430
        background:Rectangle{radius:6;color:Theme.panel;border.color:Theme.border}
        contentItem:ColumnLayout{
            spacing:10
            Txt{font.bold:true;color:Theme.text;text:root.t("请确认平场通道顺序","Confirm flat-field channel order")}
            Repeater{
                model:flatOrder.files
                RowLayout{
                    required property string modelData
                    required property int index
                    Txt{color:Theme.accent;font.bold:true;text:channelOrder.currentText.charAt(index)}
                    Txt{Layout.fillWidth:true;Layout.minimumWidth:10;elide:Text.ElideMiddle;text:modelData.split("/").pop()}
                }
            }
            RowLayout{
                ThemedComboBox{id:channelOrder;model:["RGB","RBG","GRB","GBR","BRG","BGR"]}
                Item{Layout.fillWidth:true}
                Btn{text:root.t("取消","Cancel");onClicked:flatOrder.close()}
                Btn{text:root.t("载入","Load");onClicked:{
                    flatOrder.close()
                    studio.loadFlat(flatOrder.files,channelOrder.currentText)
                }}
            }
        }
    }
    FileDialog {
        id:profileImport
        title:root.t("导入 CCM 预设","Import CCM preset")
        nameFilters:["CCM (*.ccm.json *.json)"]
        onAccepted:{
            let path=chart.controller.importCalibration(selectedFile.toString())
            if(path&&studio.profileKind(path)===root.c.kind){root.refresh();studio.set("ccm",path)}
            else {alertText.text=path?root.t("已导入。请切换到对应的拍摄模式。","Imported. Switch to the corresponding capture mode."):root.explain(chart.controller.statusText);alertBox.open()}
        }
    }
    Dialog{
        id:alertBox;modal:true;anchors.centerIn:parent;width:360;standardButtons:Dialog.Ok
        contentItem:Txt{id:alertText;wrapMode:Text.Wrap;elide:Text.ElideNone}
    }
    FolderDialog {
        id:folder
        property string purpose
        function choose(k){purpose=k;open()}
        onAccepted:{
            const url=selectedFolder.toString()
            if(purpose==="add")studio.add([url])
            else if(purpose==="hot")captureAutomation.acceptFolder(url)
            else studio.set(purpose,url)
        }
    }
    Dialog {
        id:confirm;objectName:"studioConfirm";modal:true;anchors.centerIn:parent;width:374
        background:Rectangle{radius:8;color:Theme.panel;border.color:Theme.border}
        contentItem:ColumnLayout {
            spacing:16
            Txt { Layout.fillWidth:true;wrapMode:Text.Wrap;elide:Text.ElideNone
                text:root.action==="close"?root.t("关闭工作区？未导出的预览和未保存的校准将关闭，队列下次打开时可继续。","Close workspace? Unsaved edits will close. Pending exports can resume next time."):
                    root.action==="clear"?root.t("清空胶片带和待配组文件？不会删除原片。","Clear frames and pending files? Originals stay on disk."):
                    root.t("删除当前 CCM 预设？","Delete the current CCM preset?")
            }
            RowLayout {
                Item{Layout.fillWidth:true}
                Btn{objectName:"studioCancel";text:root.t("取消","Cancel");onClicked:confirm.close()}
                Btn{text:root.t("确认","Confirm");redAccent:true;onClicked:{
                    confirm.close()
                    if(root.action==="close"){studio.watch(false);studio.hold(true);root.finishing=true}
                    else if(root.action==="clear")studio.clear(-1)
                    else if(chart.controller.deleteCalibration(root.c.ccm)){studio.set("ccm","");root.refresh()}
                }}
            }
        }
    }
    ColumnLayout {
        enabled:!root.finishing
        anchors.fill:parent;spacing:1
        StudioTitleBar {
            id:titleBar
            Layout.fillWidth: true
            implicitHeight: root.visibility === Window.FullScreen ? 50 : root.nativeTitleHeight
            host: root
            chinese: root.zh
            leftInset: root.visibility === Window.FullScreen ? 0 : root.nativeTitleInset
            previewControls: RowLayout {
                id:viewTools
                parent:titleBar;objectName:"previewControls";visible:!!root.frame.name;enabled:!root.cropping
                anchors.verticalCenter:parent.verticalCenter;spacing:4
                Txt{visible:root.calibrated&&titleBar.availableCenter>=330;text:root.method;color:Theme.accent;font.bold:true;Layout.rightMargin:3}
                ControlSurface {
                    visible: root.calibrated
                    implicitWidth: tabs.implicitWidth + 4
                    implicitHeight: 30
                    color: Theme.canvas
                    outline: Theme.line
                    RowLayout {
                        id: tabs
                        anchors.fill: parent; anchors.margins: 2
                        spacing: 2
                        Repeater {
                            model: [root.t("原图","Before"),root.t("对比","Split"),root.t("校准","After")]
                            Btn {
                                required property int index
                                required property string modelData
                                text: modelData;glyph:index===1?"compare":""
                                implicitHeight: 26
                                topPadding: 0; bottomPadding: 0
                                leftPadding: titleBar.availableCenter < 345 ? 5 : 9; rightPadding: leftPadding
                                enabled: root.revisionReady
                                subtle: true
                                highlighted: root.compare === index
                                Accessible.role: Accessible.PageTab
                                Accessible.selected: highlighted
                                onClicked: root.compare = index
                            }
                        }
                    }
                }
                Btn {
                    Layout.leftMargin:root.calibrated?4:0
                    text:preview.fitted?"1:1":root.t("适应","Fit")
                    enabled:root.revisionReady;onClicked:preview.reset()
                }
            }
            onLightRequested: root.openLight()
            onDeviceRequested: lights.openWindow()
        }
        RowLayout {
            Layout.fillWidth:true;Layout.fillHeight:true;spacing:1
            Rectangle {
                visible:root.leftOn;Layout.preferredWidth:root.width<1210?248:276;Layout.fillHeight:true;color:Theme.panel
                ColumnLayout {
                    anchors.fill:parent;anchors.margins:13
                    anchors.topMargin:root.shortWindow?8:13
                    anchors.bottomMargin:root.shortWindow?8:13
                    ColumnLayout {
                        Layout.fillWidth:true;Layout.rightMargin:5;spacing:6
                        enabled:!studio.watching&&!studio.flatBusy
                        Btn{id:appendFiles;glyph:"add";leadingGlyph:true;objectName:"appendFiles";text:root.t("导入文件","Add files…");primary:Theme.stone;Layout.fillWidth:true;onClicked:files.open()}
                        Btn{id:appendFolder;glyph:"folder";leadingGlyph:true;objectName:"appendFolder";text:root.t("导入文件夹","Add folder…");Layout.fillWidth:true;onClicked:folder.choose("add")}
                    }
                    Rule { visible:root.height>=800;Layout.rightMargin:5 }
                    ScrollView {
                        id:inputs; Layout.fillWidth:true;Layout.fillHeight:true;clip:true;contentWidth:availableWidth
                        ColumnLayout {
                            width:inputs.availableWidth-5;spacing:root.shortWindow?4:root.height<800?6:8
                            Head{objectName:"captureHeading";text:root.t("输入方式","Capture mode")}
                            Choice {
                                id:captureMode;objectName:"captureMode"
                                field:"kind";codes:["tri","white","mix"]
                                model:[root.t("三拍合成  ·  R + G + B","Trichrome  ·  R + G + B"),root.t("单张 RAW  ·  白光","Single RAW  ·  White"),root.t("单张 RAW  ·  RGB 混光","Single RAW  ·  Mixed RGB")]
                                enabled:!root.rows.length&&!studio.waiting&&!studio.watching
                            }
                            RowLayout {
                                visible:root.tri;enabled:!root.rows.length&&!studio.waiting&&!studio.watching
                                Choice{field:"sensor";codes:["bayer","mono"];model:[root.t("彩色 RAW","Color RAW"),root.t("单色","Mono")]}
                                Choice{field:"order";codes:["RGB","RBG","GRB","GBR","BRG","BGR"];model:codes}
                            }
                            Choice{
                                visible:root.tri;enabled:!root.rows.length&&!studio.waiting&&!studio.watching
                                field:"group";codes:["capture","name","date"]
                                model:[root.t("按拍摄时间配组","By capture time"),root.t("按文件名配组","Group by filename"),root.t("按修改时间配组","By modification time")]
                            }
                            CaptureAutomation {
                                id:captureAutomation
                                onOpenTether:function(url){studio.startTether(url)}
                                settings:root.c
                                chinese:root.zh
                                watching:studio.watching
                                onEdit:function(field,value){studio.set(field,value)}
                                onChooseFolder:folder.choose("hot")
                                onWatchRequested:function(start){studio.watch(start)}
                            }
                            ToolTabs {
                                buttons: [
                                    ToolTab {
                                        id:calibrationTab;objectName:"calibrationTab";glyph:"profile";text:root.t("校准","Calibration")
                                        highlighted:root.inputPage===0;onClicked:root.inputPage=0
                                    },
                                    ToolTab {
                                        objectName:"lensTab";glyph:"lens";text:root.t("镜头","Lens")
                                        highlighted:root.inputPage===1;onClicked:root.inputPage=1
                                    }
                                ]
                            }
                            ColumnLayout {
                                objectName:"inputPanel0"
                                visible:root.inputPage===0
                                Layout.fillWidth:true;spacing:parent.spacing
                                Head{text:root.t("颜色校准","Color calibration")+"  ·  CCM"}
                                RowLayout{
                                    enabled:!root.nativeOutput
                                    ThemedComboBox {
                                        Layout.fillWidth:true;Layout.minimumWidth:60
                                        model:[root.t("关闭","Off")].concat(root.profiles.map(function(p){return chart.controller.calibrationDisplayName(p)}))
                                        displayText:!root.c.ccm?root.t("关闭","Off"):chart.controller.calibrationDisplayName(root.c.ccm)
                                        currentIndex:!root.c.ccm?0:root.profiles.indexOf(root.c.ccm)+1
                                        onActivated:function(i){studio.set("ccm",i?root.profiles[i-1]:"")}
                                    }
                                    Btn{text:"×";visible:!!root.c.ccm;Accessible.name:root.t("删除校准预设","Delete preset");onClicked:{root.action="delete";confirm.open()}}
                                }
                                RowLayout{Btn{glyph:"input";text:root.t("导入预设","Import");onClicked:profileImport.open()}
                                Btn{
                                    Layout.fillWidth:true;glyph:"ccm";text:root.t("管理校准","Calibrate…")
                                    onClicked:{chart.controller.inputKind=root.c.kind;chart.controller.sensorMode=root.c.sensor;chart.openWindow()}
                                }}
                                Rule{}
                                InputProfilePanel {
                                    id:inputProfiles
                                    zh:root.zh
                                    profile:root.inputProfile
                                    selected:!!root.c.profileEnabled
                                    bypassed:root.nativeOutput&&!root.embedDcp
                                    embedding:root.embedDcp
                                    busy:studio.profileBusy
                                    watching:studio.watching
                                    hasFrame:root.rows.length>0
                                    applied:root.revisionReady && root.meta.inputProfile===profile.id
                                    otherCalibration:!!root.c.ccm||!!(root.c.light&&root.c.light.name)
                                    error:root.localizedError(studio.profileError)
                                    onLoadRequested:function(path){studio.loadInputProfile(path)}
                                    onRemoveRequested:studio.clearInputProfile()
                                    onToggleRequested:function(value){studio.set("profileEnabled",value)}
                                    onResumeRequested:studio.set("format","dng")
                                }
                                Rule{visible:!titleBar.showLightTools||!!(root.c.light&&root.c.light.name)}
                                Head{visible:!titleBar.showLightTools;text:root.t("RGB 光源","RGB light")}
                                RowLayout {
                                    visible:!titleBar.showLightTools
                                    LabToolButton {
                                        objectName:"lightFallback"
                                        chinese:root.zh;isLight:true;compact:true
                                        Layout.fillWidth:true;Layout.minimumWidth:0
                                        onClicked:root.openLight()
                                    }
                                    LabToolButton {
                                        objectName:"deviceFallback"
                                        chinese:root.zh;isLight:false;compact:true
                                        Layout.fillWidth:true;Layout.minimumWidth:0
                                        onClicked:lights.openWindow()
                                    }
                                }
                                RowLayout {
                                    visible:!!(root.c.light&&root.c.light.name)
                                    Txt{Layout.fillWidth:true;Layout.minimumWidth:40;color:root.accent;text:(root.nativeOutput?root.t("已跳过：","Bypassed: "):root.c.lightLocked?root.t("需复核：","Recheck: "):root.t("平衡：","Balance: "))+(root.c.light&&root.c.light.name||"")}
                                    Btn{text:"×";onClicked:studio.set("light",{})}
                                }
                            }
                            ColumnLayout {
                                objectName:"inputPanel1"
                                visible:root.inputPage===1
                                Layout.fillWidth:true;spacing:parent.spacing
                                Head{text:root.t("镜头校正","Lens correction")}
                                Txt {
                                    Layout.fillWidth:true;Layout.minimumWidth:40
                                    visible:(!root.shortWindow||!!root.frame.name)&&(!root.canPickLens||!!root.meta.lens)
                                    font.pixelSize:12;minimumPixelSize:11;fontSizeMode:Text.HorizontalFit
                                    color:root.meta.match==="found"?Theme.text:Theme.muted
                                    text:root.meta.match==="found"?root.meta.matchedName:
                                        root.meta.lens||(root.frame.name?root.t("未识别镜头","Lens not identified"):root.t("导入后自动识别","Detected on import"))
                                    wrapMode:Text.Wrap;maximumLineCount:2;elide:Text.ElideRight
                                    ToolTip.visible:nameHover.hovered&&truncated
                                    ToolTip.text:text
                                    HoverHandler{id:nameHover}
                                }
                                ThemedComboBox {
                                    id:lensPicker
                                    visible:root.canPickLens
                                    Layout.fillWidth:true;Layout.minimumWidth:70
                                    font.pixelSize:12
                                    readonly property var choices:root.meta.lensOptions||[]
                                    readonly property string sourceId:root.frame.id||""
                                    model:[root.t("不校正 · 选择镜头…","Off · Select lens…")].concat(choices.map(function(p){return p.name}))
                                    currentIndex:root.meta.lensId?1+choices.findIndex(function(p){return p.id===root.meta.lensId}):0
                                    displayText:root.meta.match==="manual"?root.meta.matchedName:root.t("选择镜头…","Select lens…")
                                    popup.width:Math.max(width,490)
                                    onSourceIdChanged:popup.close()
                                    onVisibleChanged:if(!visible)popup.close()
                                    ToolTip.visible:hovered&&!popup.visible
                                    ToolTip.text:root.meta.matchedName||root.t("仅对当前帧生效","This frame only")
                                    onActivated:function(i){
                                        if(i>=0&&i<=choices.length)studio.chooseLens(sourceId,i?choices[i-1].id:"")
                                    }
                                }
                                RowLayout{
                                    Layout.fillWidth:true;spacing:3
                                    LensSwitch{field:"dist";text:root.t("畸变","Dist.")}
                                    LensSwitch{field:"vig";text:root.t("暗角","Vign.")}
                                    LensSwitch{field:"ca";text:root.t("色差","CA")}
                                }
                                RowLayout {
                                    Layout.fillWidth:true;spacing:4
                                    Txt {
                                        Layout.fillWidth:true
                                        text:root.t("独立平场","Flat field")
                                        color:root.useFlat?Theme.accent:Theme.text
                                        ToolTip.visible:flatTip.hovered
                                        ToolTip.text:root.nativeOutput?root.t("原生格式不应用平场","Native output bypasses flats"):
                                            root.t("同一光路下拍空灯板，避免过曝。独立平场优先于预设平场与暗角。",
                                                   "Use unclipped blank-panel RAWs with the same optics. Replaces the CCM flat and vignette.")
                                        HoverHandler{id:flatTip}
                                    }
                                    Btn {
                                        visible:root.hasFlat
                                        text:root.useFlat?root.t("已开启","On"):root.t("已关闭","Off")
                                        highlighted:root.useFlat
                                        enabled:!root.nativeOutput&&!studio.watching
                                        onClicked:studio.set("flatEnabled",!root.useFlat)
                                    }
                                    Btn {
                                        glyph:root.hasFlat?"":"lightMap";text:root.hasFlat?root.t("更换…","Change…"):root.t("载入光源图…","Load flats…")
                                        enabled:!root.nativeOutput&&!studio.watching
                                        ToolTip.visible:hovered
                                        ToolTip.text:root.flatFiles||(root.tri?root.t("选择三张 RGB 空灯板 RAW","Choose three RGB flats"):root.t("选择一张空灯板 RAW","Choose one flat RAW"))
                                        onClicked:flatDialog.open()
                                    }
                                    Btn {
                                        visible:root.hasFlat;text:"×";enabled:!studio.watching
                                        Accessible.name:root.t("移除独立平场","Remove independent flat")
                                        ToolTip.visible:hovered;ToolTip.text:Accessible.name
                                        onClicked:studio.clearFlat()
                                    }
                                }
                                PathLabel{
                                    text:root.lensNote
                                    visible:!!root.frame.name
                                    font.pixelSize:11
                                    color:root.meta.match==="found"?Theme.accent:Theme.muted
                                    ToolTip.text:root.lensNote
                                    ToolTip.visible:lensHover.hovered
                                    HoverHandler{id:lensHover}
                                }
                            }
                        }
                    }
                }
            }
            PanelGrip{
                id:leftGrip
                objectName:"leftGrip"
                angle:180;expanded:root.leftOn
                hint:expanded?root.t("收起左栏","Hide input"):root.t("展开左栏","Show input")
                onClicked:root.leftOn=!root.leftOn
            }
            ColumnLayout {
                Layout.fillWidth:true;Layout.fillHeight:true;Layout.minimumWidth:350;spacing:1
                FrameEditBar {
                    id: header
                    objectName: "frameEditBar"
                    visible: !!root.frame.name
                    Layout.fillWidth: true
                    chinese: root.zh
                    capture: root.capture || root.explain(studio.info) || root.t("读取拍摄信息…","Reading capture…")
                    reading: root.reading
                    ready: root.revisionReady
                    edited: !!root.frame.geometry
                    cropped: edited && (root.frame.geometry.w < 1 || root.frame.geometry.h < 1 || !!root.frame.geometry.angle)
                    cropping: root.cropping
                    angle: root.cropAngle
                    targetCount: root.selectedCount - (root.frame.checked ? 1 : 0)
                    cropReady: cropLoader.status === Loader.Ready
                    onAngleEdited: function(degrees) { root.cropAngle = degrees }
                    onSyncSelected: preview.syncChecked()
                    onApplyCropSelected: preview.finishCrop(true, true)
                    onResetCropBox: if (cropLoader.item) cropLoader.item.reset()
                    onEdit: function(action) {
                        root.cropping = false
                        preview.fit()
                        studio.editFrame(action)
                    }
                    onStartCrop: {
                        syncNoticeTimer.stop()
                        preview.fit()
                        root.cropAngle = root.frame.geometry?.angle || 0
                        studio.prepareCrop()
                        root.cropping = true
                    }
                    onFinishCrop: function(apply) { preview.finishCrop(apply) }
                }
                Rectangle{
                    id:preview
                    color:Theme.canvas;clip:true
                    Layout.fillHeight:true;Layout.fillWidth:true
                    readonly property bool pending:root.rows.length>0&&!root.revisionReady&&!studio.info
                    readonly property bool draft:pending&&!!root.frame.thumb&&(!root.calibrated||root.compare===2)
                    property real zoom:1
                    property bool actualPixels:false
                    readonly property bool fitted:!actualPixels&&zoom===1
                    // Qt Quick uses points. Recompute 1:1 on a display change or panel resize.
                    readonly property real pixelZoom:Math.max(1,after.sourceSize.width)/Math.max(1,Screen.devicePixelRatio)/canvas.fitWidth
                    readonly property real viewZoom:actualPixels?pixelZoom:zoom
                    property real dx:0
                    property real dy:0
                    function reset(){
                        if(root.isMac){actualPixels=fitted;zoom=1}
                        else zoom=zoom===1?Math.max(1.1,after.sourceSize.width/Math.max(1,canvas.width)):1
                        dx=0;dy=0
                    }
                    function pan(x,y){
                        if(!root.isMac){dx=x;dy=y;return}
                        const mx=Math.max(0,(canvas.width-width+24)/2)
                        const my=Math.max(0,(canvas.height-height+24)/2)
                        dx=Math.max(-mx,Math.min(mx,x))
                        dy=Math.max(-my,Math.min(my,y))
                    }
                    function scaleAt(x,y,factor){
                        if(!studio.revision||factor===1)return
                        const z=viewZoom
                        const n=root.isMac
                            ? Math.min(Math.max(12,pixelZoom),Math.max(Math.min(z,1),z*factor))
                            : Math.min(12,Math.max(1,z*factor))
                        actualPixels=false;zoom=n
                        pan(n===1?0:dx*n/z+(x-width/2)*(1-n/z),
                            n===1?0:dy*n/z+(y-height/2)*(1-n/z))
                    }
                    property string frameId:root.frame.id || ""
                    function fit() { actualPixels=false;zoom=1;dx=0;dy=0 }
                    function finishCrop(apply, selected) {
                        if (!root.cropping) return
                        if (apply && (!cropLoader.item || !root.revisionReady ||
                                      !studio.applyFrameCrop(cropLoader.item.selection, root.cropAngle))) return
                        root.cropping = false
                        if (apply && selected) syncChecked()
                    }
                    function syncChecked() {
                        const n = studio.syncGeometry()
                        if (!n && syncNotice.visible && syncNotice.undoable) return
                        syncNotice.show(n ? root.t("已同步到另外 %1 张照片", "Applied to %1 other frame(s)").arg(n)
                                          : root.t("所选照片的构图已一致", "Selected frames already match"), n > 0)
                    }
                    onFrameIdChanged: {
                        root.cropping = false
                        fit()
                    }
                    Shortcut {
                        sequence: "Escape"
                        enabled: root.cropping && root.active
                        onActivated: preview.finishCrop(false)
                    }
                    Shortcut {
                        sequences: ["Return", "Enter"]
                        enabled: root.cropping && root.active
                        onActivated: preview.finishCrop(true)
                    }
                    Item{
                        id:canvas
                        anchors.centerIn:parent;anchors.horizontalCenterOffset:preview.dx;anchors.verticalCenterOffset:preview.dy
                        property real aspect:after.sourceSize.width/Math.max(1,after.sourceSize.height)
                        // Leave space to grab a full-frame crop outside the image, above the filmstrip grip.
                        readonly property int gutter:root.cropping ? 18 : 12
                        readonly property real fitWidth:Math.max(1,Math.min(parent.width-2*gutter,(parent.height-2*gutter)*aspect))
                        width:fitWidth*preview.viewZoom
                        height:aspect > 0 ? Math.max(1,Math.min(parent.height-2*gutter,fitWidth/aspect))*preview.viewZoom : 1
                        // Rotate only the photo. The handles and guide lines stay level.
                        Item {
                            anchors.fill: parent
                            clip: root.cropping
                            Image {
                                id: after
                                objectName: "displayedPreview"
                                anchors.fill: parent
                                cache: false
                                readonly property bool editing: root.cropping && studio.cropRevision > 0
                                rotation: editing ? root.cropAngle : 0
                                readonly property real radians: Math.abs(rotation) * Math.PI / 180
                                // Match the inscribed rectangle used by FrameGeometry.
                                scale: rotation && canvas.aspect > 0
                                    ? Math.cos(radians) + Math.max(canvas.aspect, 1 / canvas.aspect) * Math.sin(radians) : 1
                                opacity: root.cropping && !editing ? 0.3 : !preview.pending ? 1 : preview.draft ? 0.72 : 0.34
                                source: editing ? "image://studio/crop?" + studio.cropRevision
                                    : preview.draft ? "image://studio/thumbnail/"+studio.current+"?"+root.frame.thumb
                                    : studio.displayRevision ? "image://studio/preview?"+studio.displayRevision : ""
                            }
                        }
                        Item{
                            visible:!root.cropping&&root.revisionReady&&root.calibrated&&root.compare!==2;clip:true;height:parent.height
                            width:root.compare===0?parent.width:parent.width*root.divider
                            Image{width:canvas.width;height:canvas.height;cache:false;source:studio.revision&&root.calibrated?"image://studio/before?"+studio.revision:""}
                        }
                        Rectangle {
                            visible:!root.cropping&&studio.revision&&root.calibrated&&root.compare===1
                            x:root.divider*parent.width-1;width:2;height:parent.height;color:Theme.accent
                            Rectangle{width:32;height:32;radius:16;anchors.centerIn:parent;color:Theme.text
                                Row{
                                    anchors.centerIn:parent;spacing:3
                                    Repeater {
                                        model:[-1,1]
                                        Item{
                                            id:tipArrow
                                            required property int modelData
                                            width:7;height:12
                                            Repeater{
                                                model:[-1,1]
                                                Rectangle{
                                                    required property int modelData
                                                    width:6.5;height:1.8;radius:.9;color:Theme.accentInk
                                                    x:0;y:5+2*modelData
                                                    rotation:-tipArrow.modelData*modelData*45;antialiasing:true
                                                }
                                            }
                                        }
                                    }
                                }}
                        }
                        Loader {
                            id: cropLoader
                            anchors.fill: parent
                            active: root.cropping && studio.cropRevision > 0
                            focus: active
                            onLoaded: {
                                const g = root.frame.geometry
                                if (g) item.selection = Qt.rect(g.x, g.y, g.w, g.h)
                                item.forceActiveFocus()
                            }
                            sourceComponent: FrameCropOverlay {
                                chinese: root.zh
                                onAccepted: preview.finishCrop(true)
                            }
                        }
                    }
                    MouseArea {
                        anchors.fill:parent;enabled:!!studio.revision&&!root.cropping
                        property real px;property real py
                        property bool split:root.calibrated&&root.compare===1
                        cursorShape:enabled && split ? Qt.SplitHCursor : Qt.ArrowCursor
                        function move(x){root.divider=Math.max(0,Math.min(1,(x-canvas.x)/canvas.width))}
                        onPressed:function(m){px=m.x;py=m.y;if(split)move(px)}
                        onPositionChanged:function(m){
                            if(split)move(m.x)
                            else if(preview.viewZoom>1){preview.pan(preview.dx+m.x-px,preview.dy+m.y-py);px=m.x;py=m.y}
                        }
                        onWheel:function(w){
                            const factor=root.isMac?Math.pow(1.2,(w.pixelDelta.y||w.angleDelta.y)/120):(w.angleDelta.y>0?1.2:1/1.2)
                            preview.scaleAt(w.x,w.y,factor)
                        }
                    }
                    PinchHandler{
                        target:null;enabled:root.isMac&&!!studio.revision&&!root.cropping
                        onScaleChanged:function(delta){preview.scaleAt(centroid.position.x,centroid.position.y,delta)}
                    }
                    ControlSurface {
                        id: syncNotice
                        anchors.horizontalCenter: parent.horizontalCenter
                        anchors.bottom: parent.bottom
                        anchors.bottomMargin: 18
                        visible: syncNoticeTimer.running && !root.cropping && root.rows.length > 0
                        width: Math.min(parent.width - 16, syncRow.implicitWidth + 28)
                        height: 42
                        color: Theme.raised
                        outline: Theme.activeBorder
                        property bool undoable: false
                        function show(message, undoable) {
                            syncText.text = message
                            syncNotice.undoable = undoable
                            syncNoticeTimer.restart()
                        }
                        Timer { id: syncNoticeTimer; interval: syncNotice.undoable ? 8000 : 2500 }
                        RowLayout {
                            id: syncRow
                            anchors.centerIn: parent
                            width: parent.width - 22
                            spacing: 12
                            StudioIcon { symbol: "check"; ink: Theme.accent }
                            Txt { id: syncText; Layout.fillWidth: true; elide: Text.ElideRight }
                            Btn {
                                objectName: "undoGeometrySync"
                                visible: syncNotice.undoable
                                text: root.t("撤销同步", "Undo")
                                onClicked: {
                                    const restored = studio.undoGeometrySync()
                                    syncNotice.show(restored ? root.t("已恢复 %1 张照片", "Restored %1 frame(s)").arg(restored)
                                                             : root.t("没有可恢复的构图", "No edits to restore"), false)
                                }
                            }
                        }
                    }
                    ControlSurface {
                        objectName:"previewProgress"
                        visible:preview.pending
                        anchors.centerIn:parent
                        width:Math.min(parent.width-32,320);height:64
                        color:Theme.field;outline:Theme.border
                        Txt {
                            anchors.top:parent.top;anchors.topMargin:11
                            anchors.horizontalCenter:parent.horizontalCenter
                            width:parent.width-24;horizontalAlignment:Text.AlignHCenter
                            text:preview.draft?root.t("正在处理 · 当前为缩略图","Processing · Thumbnail")
                                :studio.displayRevision?root.t("正在处理 · 暂显上一预览","Processing · Previous preview")
                                :root.t("正在生成预览…","Rendering preview…")
                        }
                        ProgressBar {
                            anchors.bottom:parent.bottom;anchors.bottomMargin:13
                            anchors.horizontalCenter:parent.horizontalCenter;width:parent.width-32
                            indeterminate:visible
                        }
                    }
                    ColumnLayout {
                        visible:!studio.revision&&!preview.pending
                        anchors.centerIn:parent
                        width:Math.min(parent.width-40,470)
                        spacing:10
                        StudioIcon {
                            visible:!root.rows.length
                            Layout.alignment:Qt.AlignHCenter
                            Layout.bottomMargin:8
                            symbol:"image";stroke:1.2
                            implicitWidth:52;implicitHeight:52;ink:Theme.accent
                        }
                        Txt{
                            Layout.fillWidth:true;horizontalAlignment:Text.AlignHCenter
                            text:root.rows.length?root.t("预览不可用","Preview unavailable")
                                :studio.watching?root.t("等待原片","Waiting for RAWs"):root.t("将 RAW 文件拖到这里","Drop RAW files here")
                            font.pixelSize:20;font.weight:Font.DemiBold;color:Theme.text
                        }
                        Txt{
                            id:previewError
                            Layout.fillWidth:true;horizontalAlignment:Text.AlignHCenter;wrapMode:Text.Wrap;elide:Text.ElideNone
                            text:studio.info?root.localizedError(studio.info):studio.watching?root.c.hot:
                                studio.waiting?root.t("等待其余通道，继续导入即可配组","Add the remaining channels to complete the group"):
                                root.tri?root.t("三拍合成  ·  按 R、G、B 配组","Trichrome  ·  Group R, G and B exposures"):root.t("单张转档  ·  16 位 TIFF","Single capture  ·  16-bit TIFF")
                        }
                        RowLayout {
                            visible:!root.rows.length&&!studio.watching
                            Layout.alignment:Qt.AlignHCenter;Layout.topMargin:12;spacing:10
                            Btn {id:startFiles;glyph:"add";objectName:"startFiles";primary:true;implicitHeight:36;implicitWidth:136;text:root.t("选择文件","Choose files");onClicked:files.open()}
                            Btn {id:startFolder;glyph:"folder";objectName:"startFolder";implicitHeight:36;implicitWidth:136;text:root.t("选择文件夹","Choose folder");onClicked:folder.choose("add")}
                        }
                        Btn {
                            id:clearPending
                            Layout.alignment:Qt.AlignHCenter
                            visible:!root.rows.length && studio.waiting>0 && !studio.watching
                            subtle:true
                            text:root.t("清空待配组","Clear unpaired files")
                            onClicked:{root.action="clear";confirm.open()}
                        }
                    }
                    DropArea{
                        anchors.fill:parent
                        onDropped:function(d){if(d.hasUrls)root.importUrls(d.urls)}
                        Rectangle{anchors.fill:parent;anchors.margins:8;visible:parent.containsDrag;color:"transparent";border.width:2;border.color:Theme.accent;radius:8}
                    }
                }
                PanelGrip {
                    objectName:"filmGrip"
                    visible:root.rows.length>0
                    Layout.alignment:Qt.AlignHCenter
                    angle:90;expanded:root.stripOn
                    hint:expanded?root.t("收起胶片带","Hide filmstrip"):root.t("展开胶片带","Show filmstrip")
                    onClicked:root.stripOn=!root.stripOn
                }
                Rectangle{
                    objectName:"filmShelf"
                    Layout.fillWidth:true
                    implicitHeight:root.showStrip ? (root.height<760?130:156)+(filmTools.stacked?20:0) : 36
                    color:Theme.field
                    visible:root.rows.length>0
                    ColumnLayout{
                        anchors.fill:parent;anchors.margins:root.showStrip?8:4
                        GridLayout {
                            id:filmTools
                            Layout.fillWidth:true
                            readonly property bool stacked:root.showStrip && preview.width-16 < frameNav.minimumUsefulWidth+columnSpacing+filmActions.implicitWidth
                            columns: stacked ? 1 : 2
                            columnSpacing:14;rowSpacing:3
                            FrameNavigator {
                                id:frameNav
                                Layout.fillWidth:true;Layout.minimumWidth:0
                                chinese:root.zh
                                frame:root.frame
                                canBack:root.navigation.back>=0
                                canForward:root.navigation.forward>=0
                                canClose:root.canCloseFrame
                                onCloseRequested:root.closeCurrentFrame()
                                counter:(root.navigation.position ? String(root.navigation.position).padStart(2,"0") : "—")
                                        + " / " + String(root.navigation.count).padStart(2,"0")
                                onStepRequested:function(direction){root.stepFrame(direction)}
                            }
                            RowLayout {
                                id:filmActions
                                objectName:"filmActions"
                                visible:root.showStrip
                                Layout.fillWidth:filmTools.stacked
                                Item { Layout.fillWidth:filmTools.stacked;implicitWidth:0;visible:filmTools.stacked }
                                Txt {
                                    objectName:"filmSelectionCount"
                                    visible:root.rows.length>1
                                    Layout.rightMargin:4
                                    text:root.zh?"已选 "+root.selectedCount+" 张":root.selectedCount+" selected"
                                    color:Theme.accent
                                }
                                Btn{text:root.t("全选","All");onClicked:studio.check(0,root.rows.length-1,true)}
                                Btn{text:root.t("全不选","None");onClicked:studio.check(0,root.rows.length-1,false)}
                                ThemedComboBox{
                                    Layout.preferredWidth:95;model:[root.t("全部","All"),root.t("已选","Selected"),root.t("失败","Errors"),root.t("完成","Done")]
                                    readonly property var filters: ["all","checked","error","done"]
                                    currentIndex: filters.indexOf(root.filter)
                                    onActivated:function(i){root.filter=filters[i]}
                                }
                                Btn{id:clearFrames;text:root.t("清空","Clear");enabled:!studio.remaining&&!studio.watching;onClicked:{root.action="clear";confirm.open()}}
                            }
                        }
                        ListView {
                            id:strip
                            objectName:"filmThumbnails"
                            visible:root.showStrip
                            orientation:ListView.Horizontal;clip:true;Layout.fillWidth:true;Layout.fillHeight:true
                            model:root.rows
                            boundsBehavior:Flickable.StopAtBounds
                            ScrollBar.horizontal:ScrollBar{}
                            delegate:Item{
                                id:cell
                                required property int index
                                required property var modelData
                                property bool show: root.inFilter(modelData)
                                readonly property bool currentFrame:studio.current===index
                                readonly property bool failed:modelData.status==="error" || !!modelData.warning
                                visible:show;width:show?132:0;height:strip.height-6
                                ControlSurface{
                                    anchors.fill:parent;anchors.rightMargin:6
                                    color:cell.currentFrame?Theme.frameSurface:Theme.canvas
                                    lineWidth:cell.currentFrame?3:1
                                    outline:cell.currentFrame?Theme.frameBorder:cell.failed?Theme.warning:Theme.border
                                    Image{
                                        anchors.fill:parent;anchors.margins:5;anchors.bottomMargin:22;cache:false;fillMode:Image.PreserveAspectFit
                                        source:cell.modelData.thumb?"image://studio/thumbnail/"+cell.index+"?"+cell.modelData.thumb:""
                                    }
                                    Txt{anchors.bottom:parent.bottom;anchors.bottomMargin:5;anchors.left:parent.left;anchors.leftMargin:6;width:parent.width-14;font.pixelSize:11;text:cell.modelData.name;elide:Text.ElideMiddle
                                        color:cell.currentFrame?Theme.frameInk:Theme.muted;font.bold:cell.currentFrame}
                                    MouseArea{
                                        anchors.fill:parent;hoverEnabled:true
                                        ToolTip.visible:containsMouse;ToolTip.delay:500
                                        ToolTip.text:cell.modelData.files.join("\n")+"\n"+(cell.modelData.error||cell.modelData.output||cell.modelData.warning||"")+"\n"+(cell.modelData.report||"")
                                        onClicked:function(m){
                                            if((m.modifiers&Qt.ShiftModifier)&&root.anchorFrame>=0)studio.check(root.anchorFrame,cell.index,true)
                                            else{
                                                if(m.modifiers&(Qt.ControlModifier|Qt.MetaModifier))studio.check(cell.index,cell.index,!cell.modelData.checked)
                                                root.anchorFrame=cell.index
                                            }
                                            studio.select(cell.index)
                                        }
                                    }
                                    Btn{width:22;height:22;x:5;y:5;leftPadding:0;rightPadding:0;padding:0;highlighted:cell.modelData.checked
                                        Accessible.role: Accessible.CheckBox
                                        Accessible.checked: highlighted
                                        Accessible.name: root.t("选中导出：","Select for export: ")+cell.modelData.name
                                        contentItem: StudioIcon { symbol:"check"; ink:Theme.accent; visible:cell.modelData.checked; scale:0.74 }
                                        onClicked:studio.check(cell.index,cell.index,!cell.modelData.checked)}
                                    Txt{anchors.right:parent.right;anchors.margins:6;y:4;font.bold:true;color:cell.failed?Theme.error:Theme.accent
                                        text:cell.failed?"!":cell.modelData.status==="done"?"●":cell.modelData.status==="queued"?"…":""}
                                }
                            }
                        }
                    }
                }
            }
            PanelGrip{
                objectName:"rightGrip"
                angle:0;expanded:root.rightOn
                hint:expanded?root.t("收起右栏","Hide output"):root.t("展开右栏","Show output")
                onClicked:root.rightOn=!root.rightOn
            }
            Rectangle {
                visible:root.rightOn;Layout.preferredWidth:root.width<1210?248:276;Layout.fillHeight:true;color:Theme.panel
                ColumnLayout {
                    anchors.fill:parent;anchors.margins:13;spacing:8
                    StudioHistogram {
                        Layout.fillWidth:true
                        bins:root.original&&root.meta.before?root.meta.before:root.meta.after||[]
                        title:root.t("直方图","Histogram")+(root.calibrated?(root.original?root.t(" · 原图"," · Before"):root.t(" · 校准"," · After")):"")
                        description:root.t("整张 sRGB 预览  ·  白线为相对亮度  ·  对数刻度","Full sRGB preview  ·  White: relative luminance  ·  Log scale")
                    }
                    ToolTabs {
                        buttons: [
                            ToolTab {
                                objectName:"outputTab";glyph:"output";text:root.t("输出","Output")
                                highlighted:root.outputPage===0;onClicked:root.outputPage=0
                            },
                            ToolTab {
                                objectName:"recipeTab";glyph:"correct";text:root.t("配方","Recipes")
                                highlighted:root.outputPage===1;onClicked:root.outputPage=1
                            }
                        ]
                    }
                    ScrollView{
                        id:outputs;Layout.fillWidth:true; Layout.fillHeight:true;clip:true;contentWidth:availableWidth
                        ColumnLayout {
                            width:outputs.availableWidth-5;spacing:root.height<800?6:8
                            ColumnLayout {
                                objectName:"outputPanel0"
                                visible:root.outputPage===0
                                Layout.fillWidth:true;spacing:parent.spacing
                                Head{text:root.t("导出设置","Output")+"    ·    16 bit"}
                                Choice{
                                    objectName:"outputFormat"
                                    visible:root.tri
                                    Accessible.name:root.t("导出格式","Output format")
                                    field:"format";codes:root.tri?["dng","tiff","tiff_native_linear","dng_dcp"].concat(root.canEmbed?["dng_profile"]:[]):["tiff"]
                                    model:root.tri?[root.t("DNG · 色彩转换","DNG · Rendered"),root.t("TIFF · 嵌入输出 ICC","TIFF · Output ICC"),root.t("TIFF · 原生线性（无 ICC）","TIFF · Native (no ICC)"),root.t("DNG · DCP 制档","DNG · DCP profiling")].concat(root.canEmbed?[root.t("DNG · 嵌入 DCP","DNG · Embed DCP")]:[]):["TIFF"]
                                }
                                Txt{
                                    objectName:"singleOutputFormat"
                                    visible:!root.tri;Layout.fillWidth:true;Layout.minimumWidth:0
                                    wrapMode:Text.Wrap;elide:Text.ElideNone
                                    text:root.t("单张导出 TIFF，嵌入输出 ICC。三拍合成可选 DNG。",
                                                "Single RAW exports TIFF with an output ICC. DNG is available for three-shot capture.")
                                }
                                Txt{
                                    objectName:"outputInputProfile"
                                    visible:root.external&&!root.nativeOutput;Layout.fillWidth:true;Layout.minimumWidth:0
                                    color:inputProfiles.applied?Theme.accent:Theme.muted
                                    text:root.t("输入配置 ","Input profile ")+inputProfiles.kind+"  ·  "+inputProfiles.status
                                }
                                Txt{
                                    visible:root.nativeOutput;Layout.fillWidth:true;wrapMode:Text.Wrap;elide:Text.ElideNone;color:Theme.warning
                                    text:root.embedDcp?root.t("保留原生 RGB 并嵌入 DCP，跳过平场与镜头校正。","Embeds DCP with native RGB. Flat and lens corrections are skipped.")
                                        :root.t("保留原生 RGB，跳过输入校准、平场和镜头校正。","Native RGB skips input profiles, flat and lens corrections.")
                                }
                                ColumnLayout{
                                    Layout.fillWidth:true;visible:root.c.format==="tiff"
                                    spacing:root.height<800?5:8
                                    OutputRow{caption:root.t("输出色域","Color space");field:"space";codes:["prophoto_linear","acescg_linear","rec_2020_linear","adobe_rgb","display_p3","srgb"];model:["ProPhoto RGB","AP1 / ACEScg","Rec.2020","Adobe RGB","Display P3","sRGB"]}
                                    OutputRow{caption:root.t("编码曲线","Curve");field:"curve";codes:["1.0","1.8","2.2","2.4","2.6","sRGB"];model:["Linear  ·  1.0","Gamma 1.8","Gamma 2.2","Gamma 2.4","Gamma 2.6","sRGB"]}
                                    OutputRow{caption:root.t("高光预留","Headroom");field:"headroom";codes:[0,0.5,1,2,3];model:["0 EV","−0.5 EV","−1 EV","−2 EV","−3 EV"]}
                                    Toggle{field:"zip";text:root.t("ZIP 无损压缩","Lossless ZIP")}
                                }
                                Rule{}
                                Head{objectName:"namingHeading";text:root.t("文件与命名","Files & naming")}
                                RowLayout{
                                    Btn{id:outputDirectory;objectName:"outputDirectory";glyph:"folder";text:root.t("选择输出目录…","Choose output…");Layout.fillWidth:true;onClicked:folder.choose("output")}
                                    Btn{text:root.t("默认","Reset");onClicked:studio.set("output","")}
                                }
                                PathLabel{text:root.c.output||root.t("原片目录 / RGB","Source folder / RGB")}
                                RowLayout{
                                    Txt{text:root.t("后缀","Suffix")}
                                    Entry{objectName:"outputSuffix";text:root.c.suffix;onEditingFinished:studio.set("suffix",text)}
                                }
                            }
                            RecipePanel { objectName:"recipePanel"; visible:root.outputPage===1; Layout.fillWidth:true }
                        }
                    }
                    Rule{}
                    RowLayout{
                        Btn{glyph:"image";text:root.t("导出当前帧","Current");enabled:!!root.rows.length&&!root.cropping;Layout.fillWidth:true;onClicked:studio.enqueue("current")}
                        Btn{glyph:"stack";text:root.t("全部导出","Export all");enabled:!!root.rows.length&&!root.cropping;Layout.fillWidth:true;onClicked:studio.enqueue("all")}
                    }
                    Btn {
                        objectName:"exportSelected";glyph:"output"
                        Layout.fillWidth:true;implicitHeight:38;primary:true
                        enabled:!root.cropping&&root.selectedCount>0&&!studio.flatBusy&&!studio.profileBusy
                        text:root.t("导出所选","Export selected")+"   ·   "+root.selectedCount
                        ToolTip.visible:hovered
                        ToolTip.text:root.t("逐帧保留旋转、翻转和裁剪。镜头与平场会逐帧检查兼容性。",
                                            "Each checked frame keeps its rotation, flips and crop. Lens and flat compatibility is checked per frame.")
                        onClicked:studio.enqueue("selected")
                    }
                }
            }
        }
        Rectangle{
            Layout.fillWidth:true;implicitHeight:42;color:Theme.bg
            RowLayout{
                anchors.fill:parent;anchors.topMargin:5;anchors.leftMargin:15;anchors.rightMargin:15
                TonePicker {
                    chinese:root.zh
                    current:root.uiTone
                    onSelected:function(value){studio.uiTone=value}
                }
                Rectangle{implicitWidth:1;implicitHeight:15;color:Theme.border;Layout.leftMargin:5;Layout.rightMargin:5}
                Btn {
                    objectName:"recipeShortcut"
                    visible:root.compactRecipes
                    implicitHeight:28
                    text:root.t("转档配方","Recipes")
                    highlighted:recipeOptions.visible
                    onVisibleChanged:if(!visible)recipeOptions.close()
                    onClicked:recipeOptions.visible?recipeOptions.close():recipeOptions.open()
                    FooterPopup {
                        id:recipeOptions
                        objectName:"recipePopup"
                        contentItem:RecipePanel{}
                    }
                }
                Rectangle{visible:root.compactRecipes;implicitWidth:1;implicitHeight:15;color:Theme.border;Layout.leftMargin:6;Layout.rightMargin:6}
                Txt{color:Theme.accent;text:root.finishing?root.t("当前任务完成后退出…","Finishing current job…"):studio.busy?root.t("正在导出…","Exporting…"):studio.watching?root.t("联机中","Watching"):root.t("工作区","Workspace")}
                Txt{Layout.fillWidth:true;Layout.minimumWidth:0;elide:Text.ElideMiddle;text:root.zh?root.localizedError(studio.status):root.explain(studio.status)}
                Txt{text:root.t("待配组  ","Unpaired  ")+studio.waiting}
                Rectangle{implicitWidth:1;implicitHeight:15;color:Theme.border;Layout.leftMargin:10;Layout.rightMargin:6}
                Txt{id:queueStatus;text:root.t("队列  ","Queue  ")+studio.remaining;Accessible.role:Accessible.StaticText}
                Btn{glyph:studio.paused?"play":"pause";objectName:"pauseQueue";implicitHeight:26;subtle:true;highlighted:studio.paused;text:studio.paused?root.t("继续","Resume"):root.t("暂停","Pause");onClicked:studio.hold(!studio.paused)}
                Btn{id:retryFailed;enabled:!root.cropping;implicitHeight:26;text:root.t("重试失败项  ","Retry failed  ")+root.errors;visible:root.errors>0;onClicked:studio.enqueue("retry")}
                Rectangle{implicitWidth:1;implicitHeight:15;color:Theme.border;Layout.leftMargin:10;Layout.rightMargin:6}
                Btn{objectName:"languageChinese";implicitHeight:26;subtle:true;text:"中文";highlighted:root.zh;onClicked:studio.set("zh",true)}
                Btn{objectName:"languageEnglish";implicitHeight:26;subtle:true;text:"English";highlighted:!root.zh;onClicked:studio.set("zh",false)}
                Rectangle{implicitWidth:1;implicitHeight:15;color:Theme.border;Layout.leftMargin:4;Layout.rightMargin:3}
                Btn {
                    objectName:"aboutButton"
                    implicitHeight:27
                    subtle:true
                    glyph:"info";leftPadding:5;rightPadding:5
                    text:root.t("关于","About")
                    onClicked:about.openWindow()
                }
            }
            ProgressBar {
                id: exportProgress
                objectName: "exportProgress"
                anchors.top: parent.top
                width: parent.width; height: 6; padding: 0
                readonly property int queued: studio.remaining
                readonly property int total: studio.batchTotal
                visible: queued > 0 || linger.running
                onQueuedChanged: if (queued > 0) linger.stop(); else if (total) linger.restart()
                Timer { id: linger; interval: 520 }
                value: total ? Math.max(0, total - queued) / total : 0
                Accessible.name: root.t("导出进度", "Export progress")
                background: Rectangle { color: Theme.line }
                contentItem: Item {
                    clip: true
                    // Only settled jobs count towards the solid fill. The moving
                    // mark is confined to the one frame being written.
                    Rectangle {
                        height: parent.height
                        width: parent.width * exportProgress.position
                        color: Theme.accent
                        Behavior on width {
                            enabled: exportProgress.value > 0
                            NumberAnimation { duration: 220; easing.type: Easing.OutCubic }
                        }
                    }
                    Rectangle {
                        visible: studio.busy && exportProgress.queued > 0
                        height: parent.height
                        readonly property real slotSize: parent.width / Math.max(1, exportProgress.total)
                        width: Math.min(160, slotSize * 0.32)
                        property real phase: 0
                        x: parent.width * exportProgress.position + phase * (slotSize - width)
                        color: Theme.accent
                        opacity: 0.8
                        SequentialAnimation on phase {
                            running: studio.busy && exportProgress.visible
                            loops: Animation.Infinite
                            NumberAnimation { from: 0; to: 1; duration: 1050; easing.type: Easing.InOutSine }
                            NumberAnimation { from: 1; to: 0; duration: 1050; easing.type: Easing.InOutSine }
                        }
                    }
                }
            }
        }
    }
}
