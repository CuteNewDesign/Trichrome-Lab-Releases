import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts

Window {
    id:win
    objectName:"lightWindow"
    width:Math.min(1220,Math.max(1000,Screen.desktopAvailableWidth-60))
    height:Math.min(842,Math.max(650,Screen.desktopAvailableHeight-90))
    minimumWidth:970;minimumHeight:610
    color:Theme.bg;title:t("RGB 光源校准","RGB light calibration")
    flags:Qt.Window
    Shortcut {
        sequences: [StandardKey.Close]
        enabled: Qt.platform.os === "osx" && win.active && !win.blocked
                 && !win.completionVisible && !confirmBox.visible && !lampLibrary.visible && !library.visible
        onActivated: win.close()
    }
    property bool zh:true
    property string target:"MIX"
    property int selected:-1
    property bool confirmed:false
    property bool dialsChecked:false
    property bool physicallyMatched:false
    property string note:""
    readonly property var cfg:lightCal.config
    readonly property var report:lightCal.advice
    readonly property bool delivery:cfg.mode==="delivery"
    readonly property bool three:cfg.mode==="tri"
    readonly property bool fine:cfg.mode==="fine"
    readonly property bool mixed:cfg.mode==="quick"
    property string captureChoice:"single"
    readonly property bool completionVisible:completion.visible
    readonly property bool mixSaved:(mixed||!!report.lightsOnly)&&lightCal.phase==="saved"
    readonly property bool sampling:guided&&cfg.ref==="base"&&lightCal.revision>0&&count>0&&!mixSaved
        &&lightCal.shown!=="Preview"&&(!cfg.mono||lightCal.shown==="RGB")
    readonly property bool sampleReady:cfg.ref!=="base"||!!cfg.baseArea
    property string savedMixName:""
    readonly property bool customWbNeeded:mixed&&!cfg.mono&&cfg.ref==="panel"
    readonly property string completionExposure:t(
        "拍摄底片时，只用快门调节曝光。保持光圈、ISO 和光源参数不变。",
        "When photographing film, adjust exposure with the shutter speed only. Keep aperture, ISO and light settings unchanged.")
    readonly property var savedLevels:report.knobs||mixShot.knobs||[]
    readonly property var mixShot:lightCal.readings.MIX||({})
    readonly property string measuredAir:mixShot.device?.serial || ""
    readonly property bool deviceMissing:!!measuredAir&&(!linkedAir||measuredAir!==cfg.device?.serial)
    readonly property string finishWarning:{
        if(!guided||mixSaved||!sampleReady||lightCal.busy||count!==requiredCount||lightCal.verifying)return ""
        if(three){
            const problem=lightCal.frameWarning
            if(problem)return translate(problem)
            if(!guideData.allReady)return ""
            if(!confirmed)return t("请在右侧确认三张原片的通道和顺序。","Confirm the frame order on the right.")
            if(!validDials||airDraft||unconfirmedAir||linkedAir&&(!syncedAir||airReadFailed))
                return t("请核对实际拍摄灯值。","Check the captured light levels.")
            return ""
        }
        if(guideData.state!=="ready")return ""
        if(!mixShot.capture?.available||!(mixShot.capture.iso>0&&mixShot.capture.exposure_seconds>0))
            return t("请导入含 ISO 和快门信息的相机 RAW。","Use a camera RAW with ISO and shutter information.")
        if(deviceMissing)return t("请重新连接拍摄时的 AIR。","Reconnect the AIR used for this shot.")
        if(mixShot.device?.off)return t("拍摄时有灯关闭，请三灯齐亮后重拍。","A light was off. Turn all three on and retake.")
        if(airUnsafe||airDraft||!validDials||mixShot.knobs?.join()!==cfg.knobs.join())
            return t("请恢复拍摄时的三路灯值，或用当前灯值重拍。","Restore the light levels used for this shot or take a new RAW.")
        return ""
    }
    readonly property bool canFinish:guided&&!mixSaved&&!blocked&&!completionVisible&&!lightCal.verifying&&
        sampleReady&&count===requiredCount&&guideData.allReady===true&&!finishWarning&&!showReport
    ErrorGuide { id:notice; chinese:win.zh; preferredTop:116 }
    function warn(reason,control){
        note=reason
        if(visible&&!inputError.visible)notice.show(reason,control)
    }
    // React to transitions, not the AIR polling timer or every backend refresh.
    // A pending order confirmation is a normal step, not a failed calibration.
    readonly property string airProblem:{
        if(!isAir||!rgbLightController.connected)return ""
        if(rgbLightController.faultMessage)return t("设备故障：","Device fault: ")+rgbLightController.faultMessage
        if(airReadFailed)return t("无法确认 AIR 灯值，请检查设备连接。","Cannot verify AIR levels. Check the connection.")
        if(unconfirmedAir)return t("AIR 实际灯值与设置不符，请核对后重新应用。","AIR output differs. Check the levels and apply again.")
        return ""
    }
    readonly property string calibrationProblem:{
        if(!visible||choosing||mixSaved||completionVisible||inputError.visible)return ""
        if(airProblem)return airProblem
        if(showReport&&report.ok===false)return (zh&&report.messageZh)||report.message
        if(three&&!confirmed&&!lightCal.frameWarning)return ""
        return finishWarning
    }
    property string lastProblem:""
    readonly property Item airAction:rgbLightController.connected?applyAir:connectAir
    onCalibrationProblemChanged:Qt.callLater(refreshProblem)
    function refreshProblem(){
        if(lastProblem===calibrationProblem)return
        if(lastProblem&&notice.message===lastProblem)notice.clear()
        lastProblem=calibrationProblem
        if(!lastProblem||(notice.active&&notice.message===note)||library.visible||lampLibrary.visible||confirmBox.visible)return
        let control=finishHint
        if(airProblem)control=airStatus
        else if(showReport)control=reportHint
        else if(deviceMissing||airDraft)control=airAction
        else if(!validDials||mixed&&mixShot.knobs){
            for(let i=0;i<dials.count;i++){
                const dial=dials.itemAt(i)
                if(dial&&(!dial.valid||mixed&&mixShot.knobs?.[i]!==cfg.knobs[i])){
                    control=dial.editor
                    break
                }
            }
        }
        notice.show(lastProblem,control)
    }
    onNoteChanged:if(!note)notice.clear()
    onStepChanged:notice.clear()
    readonly property bool formalThree:three||(mixed&&cfg.capture==="tri")
    readonly property var selectedRecord:lightCal.saved.length?lightCal.profile(selected):({})
    readonly property var loaded:lightCal.readings[lightCal.shown]||({})
    readonly property var exposure:loaded.capture||({})
    readonly property bool accepted:lightCal.phase==="verified"||(delivery&&!!report.ok&&lightCal.phase==="measured")
    function t(a,b){return zh?a:b}
    function translate(v){
        let s=v||"",i=s.lastIndexOf(" / ")
        return i<0?s:zh?s.slice(i+3):s.slice(0,i)
    }
    function label(key){
        return ({ambient:t("灯灭 · 可选","Optional off"),wbMix:"MIX · WB",chartMix:"MIX · "+t("色卡","Chart"),flatMix:"MIX · "+t("空板","Flat"),wbWhite:"W · WB",chartWhite:"W · "+t("色卡","Chart"),flatWhite:"W · "+t("空板","Flat")})[key]||key
    }
    function roleColor(key){return ({R:"#ed8585",G:"#86d5a3",B:"#85b3ff",G1:"#86d5a3",G2:"#6fc9b3"})[key]||Theme.text}
    function tuple(a,d){return a?a.map(function(x){return Number(x).toFixed(d)}).join("   /   "):""}
    function levelDigits(v){return String(v).padStart(3,"0")}
    function lightLevel(v){return levelDigits(v)+"%"}
    function rgbLevels(k){
        return k&&k.length===3 ? "R "+lightLevel(k[0])+"   G "+lightLevel(k[1])+"   B "+lightLevel(k[2]) : ""
    }
    function percent(v){return (100*Number(v)).toFixed(2)+"%"}
    signal openDevice()
    property string step:"camera"
    readonly property bool choosing:step!=="workspace"
    property bool guideRequested:false
    property bool previewRequested:false
    property bool showFiles:false
    property var airApply:null
    property var unconfirmedAir:null
    property string lampName:""
    property string recordName:""
    function lampSummary(preset){
        const k=preset.knobs
        return k ? preset.model+"     "+rgbLevels(k) : ""
    }
    property string pendingText:""
    property var pendingAction:null
    readonly property bool validDials:dials.count===3&&[0,1,2].every(function(i){let field=dials.itemAt(i);return !!field&&field.valid})
    property bool pollingAir:false
    property var airDraft:null
    readonly property bool linkedAir:isAir&&rgbLightController.airDevice
    readonly property var dialLevels:linkedAir&&airDraft?airDraft:cfg.knobs
    readonly property bool blocked:lightCal.busy||!!airApply||(rgbLightController.airPending&&!pollingAir)
    readonly property bool isAir:cfg.model==="AIR"
    readonly property string offChannels: [
        rgbLightController.redEnabled ? "" : "R",
        rgbLightController.greenEnabled ? "" : "G",
        rgbLightController.blueEnabled ? "" : "B"
    ].filter(Boolean).join(" ")
    readonly property bool showGuide:guided||!lightCal.revision||guideRequested||
        (!previewRequested&&lightCal.shown!=="Preview"&&(guided||(count<requiredCount&&!showReport)))
    readonly property bool showReport:!mixed&&!!report.message&&!showFiles
    readonly property string modeName:three?t("三合一 · 分色拍摄","Three-shot RGB"):
        delivery?t("DCP / ICC 交付检查","DCP / ICC file check"):
        fine?t("旧记录 · 逐灯精调","Legacy · Fine tune"):
        formalThree?t("三合一 · 单张校准","Three shots · One calibration RAW"):t("RGB 混光","RGB mix")
    readonly property string sensorName:cfg.mono?t("单色相机","Monochrome"):t("彩色相机","Color camera")
    readonly property bool multi:three||delivery||(fine&&!lightCal.verifying)
    readonly property int requiredCount:lightCal.roles.filter(function(r){return r!=="ambient"}).length
    readonly property int count:lightCal.roles.filter(function(r){return r!=="ambient"&&!!lightCal.paths[r]}).length
    readonly property bool ready:count===requiredCount&&(!multi||confirmed)&&(mixed||cfg.ref!=="base"||!!cfg.roll)
    readonly property bool guided:three||mixed
    readonly property var guideOrder:three?(cfg.ref==="base"?["B","G","R"]:["G","R","B"]):["MIX"]
    readonly property string guideKey:[cfg.mode,cfg.capture,cfg.ref,cfg.mono,cfg.model,lightCal.verifying].join("/")
    property int guideIndex:0
    readonly property string guideRole:guideOrder[guideIndex]||guideOrder[0]
    readonly property var guideData:guided&&lightCal.readings[guideRole]?lightCal.exposureGuide(guideRole):({})
    readonly property bool airAvailable:linkedAir&&(rgbLightController.airReady||
        (pollingAir&&!rgbLightController.otaRunning&&!rgbLightController.shootingActive&&!rgbLightController.faultMessage))
    readonly property bool canLight:!blocked&&airAvailable&&validDials
    property bool inboxAmbiguous:false
    property string lastIncoming:""
    property var firstSeen:({})
    property bool syncedAir:false
    readonly property bool airUnsafe:linkedAir&&(!syncedAir||airReadFailed||
        (mixed?!!offChannels:three&&!lightsMatch))
    readonly property string arrivalKey:[guideRole,cfg.knobs.join(),linkedAir,
        linkedAir?offChannels:"",airUnsafe].join("/")
    readonly property bool inboxActive:visible&&guided&&!choosing&&!previewRequested
            &&!mixSaved&&!completionVisible&&!showReport
            &&!inputError.visible&&!confirmBox.visible&&!lampLibrary.visible&&!library.visible&&!picker.visible&&!folder.visible&&!groupPicker.visible
    readonly property bool receiving:inboxActive&&!!lightCal.folder&&!inboxAmbiguous
    onReceivingChanged:if(receiving)Qt.callLater(receiveNext)
    readonly property var activeLights:[
        rgbLightController.redEnabled?rgbLightController.redLevel:0,
        rgbLightController.greenEnabled?rgbLightController.greenLevel:0,
        rgbLightController.blueEnabled?rgbLightController.blueLevel:0
    ]
    readonly property bool lightsMatch:linkedAir&&dialLevels.every(function(v,i){
        return activeLights[i]===(three&&["R","G","B"][i]!==guideRole?0:v)
    })
    onGuideKeyChanged:{
        resetGuide();airDraft=null;unconfirmedAir=null
        if(lightCal.folder)watchFolder(guided?lightCal.folder:"")
    }
    onLinkedAirChanged:{
        syncedAir=false;airReadFailed=false
        if(!linkedAir){airDraft=null;airApply=null;unconfirmedAir=null}
    }
    function resetGuide(){
        guideIndex=0;previewRequested=false
    }
    function focusDial(channel){
        const dial=dials.itemAt(["R","G","B"].indexOf(channel))
        if(!dial||blocked||mixSaved)return
        const field=dial.editor
        const scroll=setup.contentItem
        const top=field.mapToItem(scroll.contentItem,0,0).y
        scroll.contentY=Math.max(0,Math.min(top,Math.max(scroll.contentY,top+field.height-setup.availableHeight)))
        field.forceActiveFocus()
        field.selectAll()
    }
    function selectGuide(role){
        if(blocked||!guided||guideOrder.indexOf(role)<0)return
        note="";previewRequested=false
        guideIndex=guideOrder.indexOf(role)
        if(lightCal.paths[role]&&lightCal.shown!==role)lightCal.showRole(role)
    }
    function togglePreview(){
        if(showGuide){
            if(guided&&lightCal.paths[guideRole]&&!showReport)lightCal.showRole(guideRole)
            guideRequested=false;previewRequested=true
        }else{
            guideRequested=true;previewRequested=false
            if(guided&&guideOrder.some(r=>lightCal.paths[r]&&!lightCal.readings[r]))
                lightCal.refreshSamples()
        }
    }
    function guideImport(url){
        if(!blocked&&guided&&url&&!completionVisible&&!mixSaved)assign(guideRole,url.toString())
    }
    function confirmCompletion(){completion.close()}
    function guideNext(){
        if(mixed||canFinish){
            if(!canFinish)return
            note=""
            if(mixed?lightCal.finishMix(recordName.trim()):lightCal.finishLights(recordName.trim(),confirmed)){
                savedMixName=lightCal.saved[0]
                recordName=""
                selected=0
                inboxAmbiguous=false
                previewRequested=false
                guideRequested=true
                completion.open()
            }
            return
        }
        if(blocked||!guided||!validDials||!["ready","limit"].includes(guideData.state))return
        for(let j=0;j<guideIndex;j++){
            const earlier=guideOrder[j]
            if(!["ready","limit"].includes(lightCal.exposureGuide(earlier).state)){
                selectGuide(earlier)
                warn(t("请先核对 "+earlier+" 通道，再确认整组。","Check "+earlier+" before confirming the set."),sourceSlots.itemAt(j)?.pickerButton)
                return
            }
        }
        if(guideIndex+1<guideOrder.length){
            selectGuide(guideOrder[guideIndex+1]);return
        }
        if(cfg.ref==="base"&&!cfg.roll){
            warn(t("请先在左侧填写胶卷编号。","Enter the roll ID on the left first."),rollField);return
        }
        confirmed=true;showFiles=false;note=""
        lightCal.measure(true)
    }
    function setLevel(role,value){
        const i=["R","G","B"].indexOf(role)
        if(blocked||i<0||dialLevels[i]===value)return
        const levels=dialLevels.slice()
        levels[i]=value
        dialsChecked=false
        if(linkedAir)airDraft=levels
        else if(guided)lightCal.updateLampLevels(levels)
        else change("knobs",levels)
    }
    // Baseline once. Each successful import consumes only its own file.
    function watchFolder(path){
        inboxAmbiguous=false;lastIncoming="";note=""
        lightCal.watch(path)
    }
    function receiveNext(){
        if(!receiving||blocked||pollingAir||!lightCal.candidates.length)return
        const files=lightCal.candidates
        // A second RAW may still be uploading. Never guess the intended
        // frame from which file happened to settle first.
        if(Object.keys(firstSeen).length>files.length)return
        const tag=lightCal.fileRole(files[0])
        // A failed or duplicate import must not loop on changed().
        if(files.length!==1||files[0]===lastIncoming||airUnsafe||firstSeen[files[0]]!==arrivalKey||
                (tag&&(tag==="RGB"?"MIX":tag)!==guideRole)){
            inboxAmbiguous=true
            return
        }
        lastIncoming=files[0]
        guideImport(lastIncoming)
    }
    function chooseArrival(path){
        watchFolder(lightCal.folder)
        if(path)guideImport(path)
    }
    onBlockedChanged:if(!blocked&&receiving)Qt.callLater(receiveNext)
    onPollingAirChanged:if(!pollingAir&&receiving)Qt.callLater(receiveNext)
    function lightOne(){
        const i=["R","G","B"].indexOf(guideRole)
        if(!canLight||!three||i<0||!dialLevels[i]||confirmBox.visible)return
        let levels=[0,0,0];levels[i]=dialLevels[i]
        airRequest(levels,guideRole)
    }
    function start(){
        if(!visible)step="camera"
        show();raise();requestActivate()
    }
    function ask(message,action){
        pendingText=message;pendingAction=action;confirmBox.open()
    }
    function replaceSet(action){
        if(lightCal.hasWork&&!mixSaved)ask(t("将清空当前测量和已选原片。原始文件不会删除。继续吗？","Clear the current measurement and file selection? Your original files will be kept."),action)
        else action()
    }
    function clearFlags(){
        notice.clear()
        confirmed=false;physicallyMatched=false;note="";showFiles=false;guideRequested=false;previewRequested=false
    }
    function change(key,value){
        if(blocked||(key==="knobs"?cfg.knobs.join()===value.join():cfg[key]===value))return
        function apply(){
            if(key==="knobs"||key==="model")dialsChecked=false
            if(key==="model")lampName=""
            if(key!=="roll"||cfg.roll)resetGuide()
            clearFlags();lightCal.change(key,value)
        }
        if(key==="roll"&&cfg.ref==="base"&&!cfg.roll&&!lightCal.verifying)apply()
        else replaceSet(apply)
    }
    // Keep navigation separate from the measurement until the final choice.
    function back(){
        if(blocked||confirmBox.visible)return
        if(mixSaved){
            lightCal.reset();clearFlags();resetGuide();step="camera"
            return
        }
        if(step==="workspace"){
            captureChoice=formalThree?"tri":"single"
            step=cfg.mono?"camera":three?"capture":"intent"
        }else if(step==="intent")step="capture"
        else if(step==="capture")step="camera"
    }
    function choose(choice){
        if(blocked||confirmBox.visible)return
        if(step==="camera"&&choice==="color"){
            step="capture"
            return
        }
        if(step==="capture"&&(choice==="single"||choice==="tri")){
            captureChoice=choice
            step="intent"
            return
        }
        const mono=step==="camera"&&choice==="mono"
        if(!mono&&
           !(step==="intent"&&["quick","base","delivery"].indexOf(choice)>=0))return
        const mode=mono?"tri":choice==="base"?"quick":choice
        const ref=choice==="base"?"base":"panel"
        if(mode===cfg.mode&&mono===cfg.mono&&(mode!=="quick"||(cfg.ref===ref&&cfg.capture===captureChoice))){
            step="workspace"
            return
        }
        replaceSet(function(){
            win.clearFlags();win.resetGuide()
            win.dialsChecked=false
            lightCal.change("mode",mode)
            lightCal.change("mono",mono)
            if(mode==="quick")lightCal.change("capture",win.captureChoice)
            if(mode==="quick"||mode==="tri")lightCal.change("ref",ref)
            win.step="workspace"
        })
    }
    function restoreLevels(){
        if(linkedAir){airDraft=lightCal.lampDefaults();return}
        if(guided){lightCal.updateLampLevels(lightCal.lampDefaults());return}
        function restore(){
            win.dialsChecked=false;win.lampName="";win.note=""
            if(win.cfg.knobs.join()!==lightCal.lampDefaults().join()){win.clearFlags();win.resetGuide()}
            lightCal.resetLampLevels()
        }
        if(cfg.knobs.join()===lightCal.lampDefaults().join())restore()
        else replaceSet(restore)
    }
    function assign(key,url){
        if(blocked)return
        clearFlags()
        if(guided&&guideOrder.includes(key))guideIndex=guideOrder.indexOf(key)
        lightCal.assign(key,url)
    }
    function pick(key){target=key;picker.open()}
    function saveLamp(){
        if(!validDials||confirmBox.visible)return
        let name=lampName.trim()
        note=""
        const overwrite=lightCal.lampNames.indexOf(name)>=0
        function save(){
            if(!lightCal.saveLamp(name,overwrite))warn(translate(lightCal.message),nameField)
            else notice.clear()
        }
        if(overwrite)ask(t("覆盖灯光预设「","Replace lamp preset “")+name+t("」？","”?"),save)
        else save()
    }
    function recallLamp(name){
        let item=lightCal.lampPreset(name)
        if(linkedAir&&item.model==="AIR"){
            airDraft=item.knobs;lampName=name;lampLibrary.close();return
        }
        function use(){
            clearFlags();resetGuide()
            if(lightCal.useLamp(name)){
                lampName=name;dialsChecked=false;lampLibrary.close()
            }else{
                lampLibrary.close()
                warn(translate(lightCal.message),editLamp)
            }
        }
        if(item.model!==cfg.model||item.knobs.join()!==cfg.knobs.join())replaceSet(use)
        else use()
    }
    function airRequest(levels,single){
        if(!canLight||confirmBox.visible)return
        note=""
        // Hold only an explicit click during a background query. Never turn a
        // failed poll, a changed set of dials or a reconnect into a write.
        airApply={levels:(levels||dialLevels).slice(),single:single||"",key:guideKey,
                  dials:dialLevels.join(),serial:rgbLightController.serialNumber}
        if(!pollingAir)sendAirApply()
    }
    function sendAirApply(){
        const request=airApply
        if(!request)return
        const a=request.levels
        if(!visible||choosing||lightCal.busy||!linkedAir||!rgbLightController.airReady||
           request.key!==guideKey||request.dials!==dialLevels.join()||request.serial!==rgbLightController.serialNumber||
           (request.single&&request.single!==guideRole)||!rgbLightController.applyAirLevels(a[0],a[1],a[2])){
            airApply=null
            warn(t("未发送灯值，请确认当前设置后重新应用。","Levels were not sent. Review the settings and apply again."),airAction)
        }
    }
    // Poll only when idle. A draft stays in the editor until explicitly
    // applied. Photo metadata always comes from the last confirmed device state.
    Timer {
        interval:1500;repeat:true;triggeredOnStart:true
        running:win.visible&&!win.choosing&&win.linkedAir
        onTriggered:{
            if(!rgbLightController.airReady||win.blocked||win.pollingAir)return
            win.pollingAir=true
            if(!rgbLightController.readAirLevels())win.pollingAir=false
        }
    }
    Connections {
        target:rgbLightController
        function onAirLevelsFinished(ok,r,g,b){
            const poll=win.pollingAir,request=win.airApply
            win.pollingAir=false
            if(!poll||!ok)win.airApply=null
            if(!win.linkedAir||(!request&&!poll))return
            if(!ok){
                win.airReadFailed=true
                if(!poll)win.unconfirmedAir=request.levels
                else if(request)win.warn(win.t("状态查询未完成，未发送灯值。请稍后重新应用。","Status query failed. No levels sent. Apply again when ready."),win.airAction)
                return
            }
            win.airReadFailed=false;win.syncedAir=true
            const recovered=poll&&win.unconfirmedAir?.join()===win.activeLights.join()
            if((!poll&&!request.single)||(recovered&&win.airDraft?.join()===win.unconfirmedAir.join()))
                win.airDraft=null
            if(!poll||recovered)win.unconfirmedAir=null
            // A confirmed write reports the output (zero for OFF). Keep the
            // device's retained brightness in the dials, just as a poll does.
            const levels=[r||rgbLightController.redLevel,g||rgbLightController.greenLevel,
                          b||rgbLightController.blueLevel]
            lightCal.updateAirLevels(levels,{model:rgbLightController.productModel,
                firmware:rgbLightController.firmwareVersion,serial:rgbLightController.serialNumber,
                temperature:rgbLightController.temperatureC,off:win.offChannels})
            if(poll){if(request)win.sendAirApply();return}
            if(request.single)win.note=win.t("AIR 已核验，仅亮 "+request.single+" 灯。请按快门。","AIR verified. Only "+request.single+" is on. Press the shutter.")
            else win.note=win.t("AIR 已应用并回读一致。请保持 3 秒再断电。","AIR verified. Wait 3 seconds before powering off.")
        }
    }
    property bool airReadFailed:false
    onClosing:{notice.clear();if(pollingAir)airApply=null;watchFolder("")}
    FileDialog{id:groupPicker;fileMode:FileDialog.OpenFiles;onAccepted:{
        win.clearFlags();win.resetGuide()
        let list=[];for(let f of selectedFiles)list.push(f.toString())
        lightCal.assignSet(list)
    }}
    FileDialog{id:picker;fileMode:FileDialog.OpenFile;onAccepted:win.assign(win.target,selectedFile.toString())}
    FolderDialog{id:folder;onAccepted:{win.watchFolder(selectedFolder.toString())}}
    component L:Label{color:Theme.muted;font.pixelSize:12;elide:Text.ElideRight}
    component H:L{color:Theme.text;font.bold:true;font.pixelSize:13}
    component Wrap:L{Layout.fillWidth:true;wrapMode:Text.Wrap;elide:Text.ElideNone}
    component Line:Rectangle{Layout.fillWidth:true;height:1;color:Theme.line;Layout.topMargin:4;Layout.bottomMargin:4}
    component B:ThemedButton{
        font.pixelSize:12;leftPadding:9;rightPadding:9;implicitHeight:30;Layout.minimumWidth:36
        baseColor:Theme.surface;checkedColor:Theme.active;checkedBorderColor:Theme.activeBorder;pressedColor:Theme.pressed
    }
    component Field:TextField{
        Layout.fillWidth:true;Layout.minimumWidth:50;font.pixelSize:12;color:Theme.text;implicitHeight:30
        placeholderTextColor:Theme.dim;background:ControlSurface{}
    }
    component Mode:ThemedComboBox{
        Layout.fillWidth:true;Layout.minimumWidth:60;font.pixelSize:12
    }
    component Mark: B{
        property bool active:false
        Layout.fillWidth:true;highlighted:active
        text:(active?"●  ":"○  ")+caption
        property string caption
    }

    ColumnLayout {
        anchors.fill:parent;spacing:1
        Rectangle {
            Layout.fillWidth:true;implicitHeight:55;color:Theme.panel
            visible:win.step!=="camera"||lightCal.draftAvailable||lightCal.hasWork
            RowLayout {
                anchors.fill:parent;anchors.leftMargin:18;anchors.rightMargin:18;spacing:9
                B{objectName:"wizardBack";visible:win.step!=="camera";enabled:!win.blocked;text:win.mixSaved?win.t("新校准","New calibration"):win.t("上一步","Back");onClicked:win.back()}
                H{
                    visible:!win.choosing&&win.guided
                    Layout.fillWidth:true;Layout.minimumWidth:0
                    horizontalAlignment:Text.AlignHCenter
                    text:win.sensorName+"    /    "+win.modeName
                }
                Item{visible:win.choosing||!win.guided;Layout.fillWidth:true}
                B{visible:win.choosing&&lightCal.hasWork;enabled:!win.blocked;text:win.t("继续当前校准","Continue calibration");onClicked:win.step="workspace"}
                B{
                    visible:!win.choosing&&!win.mixSaved;text:win.t("保存草稿","Save draft");enabled:!win.blocked
                    onClicked:{
                        win.note=""
                        lightCal.saveDraft()
                        if(lightCal.message.startsWith("Cannot save draft"))win.warn(win.translate(lightCal.message),this)
                    }
                }
                B{visible:lightCal.draftAvailable;text:win.t("继续草稿","Resume");enabled:!win.blocked;onClicked:win.replaceSet(function(){
                    win.clearFlags();win.resetGuide();win.dialsChecked=false;win.lampName="";lightCal.resume();win.step="workspace"
                    if(win.guided&&win.count)lightCal.refreshSamples()
                })}
            }
        }
        LightSetupGuide {
            visible:win.choosing;enabled:!win.blocked
            Layout.fillWidth:true;Layout.fillHeight:true
            step:win.step;zh:win.zh
            lampCount:lightCal.lampNames.length;recordCount:lightCal.saved.length
            onOpenLamps:{
                lampLibrary.picked=lightCal.lampNames.includes(win.lampName)?win.lampName:lightCal.lampNames[0]||""
                lampLibrary.open()
            }
            onOpenRecords:{
                win.physicallyMatched=false;win.note="";win.selected=-1
                if(lightCal.saved.length)win.selected=0
                library.open()
            }
            onChoose:function(choice){win.choose(choice)}
        }
        RowLayout {
            visible:!win.choosing;Layout.fillWidth:true;Layout.fillHeight:true;spacing:7;Layout.margins:8
            Rectangle {
                Layout.preferredWidth:264;Layout.fillHeight:true;color:Theme.panel;radius:7
                ScrollView {
                    id:setup;anchors.fill:parent;anchors.margins:12;contentWidth:availableWidth;clip:true
                    ColumnLayout {
                        width:setup.availableWidth-5;spacing:win.height<660?5:win.height<720?7:10;enabled:!win.blocked
                        H{text:win.guided?win.t("校准目标","Alignment"):win.sensorName;color:Theme.accent}
                        Wrap{visible:!win.guided;text:win.modeName;color:Theme.text;font.pixelSize:14;font.bold:true}
                        RowLayout {
                            visible:win.guided||win.fine
                            B{Layout.fillWidth:true;text:win.t("对齐到光源","Panel");highlighted:win.cfg.ref==="panel";onClicked:win.change("ref","panel")}
                            B{Layout.fillWidth:true;text:win.t("对齐到片基","Film base");highlighted:win.cfg.ref==="base";onClicked:win.change("ref","base")}
                        }
                        Wrap{
                            visible:win.cfg.ref==="base";color:Theme.warning
                            text:win.t("优先提高弱通道信噪比，不适合制作 DCP 或 ICC。","Prioritizes weak-channel SNR. Not suitable for DCP or ICC profiling.")
                        }
                        Field{id:rollField;visible:win.cfg.ref==="base";placeholderText:win.mixed?win.t("胶卷编号（可选）","Roll ID (optional)"):win.t("胶卷编号（复测必填）","Roll ID for verification");text:win.cfg.roll;onEditingFinished:win.change("roll",text.trim())}
                        Line{}
                        H{text:win.t("灯板型号","Light model")}
                        RowLayout {
                            B{Layout.fillWidth:true;text:"RGB PRO";highlighted:!win.isAir;onClicked:win.change("model","PRO")}
                            B{objectName:"selectAir";Layout.fillWidth:true;text:"RGB AIR";highlighted:win.isAir;onClicked:win.change("model","AIR")}
                        }
                        Wrap{
                            lineHeight:1.15
                            text:win.isAir&&win.three?win.t("逐灯拍摄用中间的单灯按钮。「应用全部灯值」会点亮所有非零通道。","Use the center button for one light. Apply all turns on every nonzero channel."):
                                win.isAir?win.t("连接后自动同步灯值。点击应用会点亮所有非零通道。","Levels sync automatically when connected. Apply turns on all nonzero channels."):
                                win.t("手动调节 PRO，填入实际灯值。","Adjust PRO manually and enter the actual levels below.")
                        }
                        RowLayout {
                            H{text:win.airDraft?win.t("待应用","Edited"):win.linkedAir?win.t("实时灯值","Live"):win.t("当前灯值","Levels")}
                            Item{Layout.fillWidth:true}
                            L{text:win.t("0–100%","0–100%")}
                            B{text:win.t("恢复初值","Defaults");implicitHeight:24;onClicked:win.restoreLevels()}
                        }
                        RowLayout {
                            Layout.fillWidth:true;spacing:6
                            Repeater {
                                id:dials;model:["R","G","B"]
                                RowLayout {
                                    id:dial
                                    property alias editor:levelField
                                    readonly property bool valid:levelField.text.length>0&&Number(levelField.text)<=100
                                    required property int index
                                    required property string modelData
                                    spacing:4
                                    H{text:dial.modelData;color:win.roleColor(text)}
                                    Field {
                                        id:levelField;objectName:"dial-"+dial.modelData
                                        horizontalAlignment:Text.AlignHCenter
                                        Layout.minimumWidth:40;leftPadding:3;rightPadding:15
                                        L{anchors.right:parent.right;anchors.rightMargin:4;anchors.verticalCenter:parent.verticalCenter;text:"%"}
                                        maximumLength:3;selectByMouse:true;color:dial.valid?Theme.text:Theme.error
                                        validator:RegularExpressionValidator{regularExpression:/[0-9]{0,3}/}
                                        function restore(){text=win.levelDigits(win.dialLevels[dial.index])}
                                        onActiveFocusChanged:if(activeFocus)selectAll()
                                        Component.onCompleted:restore()
                                        Connections {
                                            target:win
                                            function onDialLevelsChanged(){if(!levelField.activeFocus)levelField.restore()}
                                        }
                                        onEditingFinished:{
                                            if(!dial.valid){
                                                win.warn(win.t(dial.modelData+" 灯值请填写 0 至 100 的整数。","Enter a whole number from 0 to 100 for "+dial.modelData+"."),levelField)
                                            }else{
                                                if(win.validDials&&win.note===notice.message)win.note=""
                                                win.setLevel(dial.modelData,Number(text))
                                            }
                                            if(dial.valid)restore()
                                        }
                                    }
                                }
                            }
                        }
                        RowLayout {
                            visible:win.isAir
                            B{id:connectAir;Layout.fillWidth:true;visible:!rgbLightController.connected;text:win.t("连接 AIR…","Connect AIR…");onClicked:win.openDevice()}
                            B{Layout.fillWidth:true;visible:!!win.airDraft;text:win.t("取消编辑","Cancel edit");onClicked:win.airDraft=null}
                            B{id:applyAir;objectName:"applyAir";Layout.fillWidth:true;visible:rgbLightController.connected;enabled:win.canLight;highlighted:enabled&&!win.three;text:win.three?win.t("应用全部灯值","Apply all"):win.t("应用到 AIR","Apply to AIR");onClicked:win.airRequest()}
                        }
                        Wrap{
                            id:airStatus;objectName:"airStatus"
                            visible:win.isAir&&rgbLightController.connected
                            color:!win.airReadFailed&&!win.unconfirmedAir&&win.airAvailable&&!(win.mixed&&win.offChannels)?Theme.muted:Theme.warning
                            text:{
                                const device=rgbLightController
                                const version=device.protocolVersion
                                if(!version)return win.t("正在读取设备信息…","Reading device info…")
                                const label=win.t("协议 ","Protocol ")+version+"  ·  "
                                if(!device.airProtocolSupported)return label+win.t("仅支持 1.3 和 1.4","Requires 1.3 or 1.4")
                                if(!device.airDevice)return label+win.t("未识别为 RGB AIR","RGB AIR not recognized")
                                if(device.faultMessage)return label+win.t("请检查设备故障","Check device fault")
                                if(device.otaRunning)return label+win.t("固件升级中","Updating firmware")
                                if(device.shootingActive)return label+win.t("拍摄中","Shooting")
                                if(win.airApply)return label+win.t("核对灯值中…","Verifying levels…")
                                if(win.airReadFailed)return label+(win.unconfirmedAir?
                                    win.t("应用未确认，正在重读状态","Apply unconfirmed. Checking status"):
                                    win.t("状态未更新，正在重读","Refreshing device status"))
                                if(!device.airReady&&!win.pollingAir)return label+win.t("同步中…","Syncing…")
                                if(win.unconfirmedAir)return label+win.t("实际灯值与上次应用不符","Output differs from the last request")
                                return label+(win.offChannels?win.offChannels+win.t(" 已关闭"," off"):win.t("三路已开启","All on"))
                            }
                        }
                        Line{}
                        RowLayout{
                            Layout.fillWidth:true
                            H{Layout.fillWidth:true;text:win.t("灯光预设","Lamp preset")}
                            B{
                                visible:lightCal.lampNames.length>0
                                text:win.t("载入…","Load…")
                                onClicked:{
                                    lampLibrary.picked=lightCal.lampNames.includes(win.lampName)?win.lampName:lightCal.lampNames[0]||""
                                    lampLibrary.open()
                                }
                            }
                            B{
                                id:editLamp;checkable:true;objectName:"editLampPreset"
                                text:checked?win.t("收起","Hide"):win.t("另存…","Save as…")
                                onClicked:if(checked)nameField.forceActiveFocus()
                            }
                        }
                        Field {
                            visible:editLamp.checked
                            id:nameField;maximumLength:40;placeholderText:win.t("如：反转片、负片、Gold 200","Slide, Negative, Gold 200…")
                            text:win.lampName;onTextEdited:win.lampName=text
                        }
                        B{visible:editLamp.checked;Layout.fillWidth:true;text:win.t("保存到软件","Save in app");enabled:win.validDials&&!win.airDraft&&!!win.lampName.trim();onClicked:win.saveLamp()}
                        Line{}
                        B{Layout.fillWidth:true;id:more;checkable:true;text:checked?win.t("收起备注","Hide notes"):win.t("拍摄备注（可选）","Setup notes (optional)")}
                        Field{visible:more.checked;placeholderText:win.t("倍率 / 光路 / 预热时间…","Optics / magnification…");text:win.cfg.rig;onEditingFinished:win.change("rig",text.trim())}
                    }
                }
            }
            ColumnLayout {
                Layout.fillWidth:true;Layout.fillHeight:true;spacing:6
                RowLayout {
                    visible:lightCal.revision>0&&!win.guided
                    L{Layout.fillWidth:true;Layout.minimumWidth:20;text:win.modeName+"    ·    "+win.count+" / "+win.requiredCount}
                    B{enabled:!win.blocked;text:win.showGuide?win.t("返回预览","Preview"):win.t("拍摄步骤","Shot list");onClicked:win.togglePreview()}
                }
                LightViewport{
                    visible:win.sampling;film:true;chinese:win.zh;enabled:!win.blocked
                    Layout.fillWidth:true;Layout.fillHeight:true;Layout.minimumHeight:150
                }
                LightExposureCoach {
                    visible:win.guided;Layout.fillWidth:true;Layout.fillHeight:!win.sampling
                    Layout.preferredHeight:win.sampling?Math.max(200,Math.min(254,win.height*0.31))+(win.canFinish?40:0):-1
                    sampling:win.sampling;host:win;meter:lightCal
                }
                LightShotGuide {
                    visible:win.showGuide&&!win.guided;Layout.fillWidth:true;Layout.fillHeight:true
                    cfg:win.cfg;paths:lightCal.paths;zh:win.zh;checking:lightCal.verifying;title:win.modeName
                }
                LightViewport{visible:!win.showGuide;Layout.fillWidth:true;Layout.fillHeight:true;Layout.minimumHeight:145;chinese:win.zh;enabled:!win.blocked}
                Rectangle{
                    visible:!win.showGuide;Layout.fillWidth:true;implicitHeight:win.height<710?153:180;color:Theme.panel;radius:6
                    ColumnLayout{
                        anchors.fill:parent;anchors.margins:10;spacing:3
                        RowLayout{
                            H{color:win.roleColor(lightCal.shown);text:win.label(lightCal.shown)||"RAW"}
                            L{Layout.fillWidth:true;horizontalAlignment:Text.AlignRight;font.pixelSize:11;text:[win.exposure.model,
                                win.exposure.iso?"ISO "+win.exposure.iso:"",win.exposure.f_number?"f/"+Number(win.exposure.f_number).toFixed(1):"",
                                win.exposure.exposure_seconds?(win.exposure.exposure_seconds<1?"1/"+Math.round(1/win.exposure.exposure_seconds):Number(win.exposure.exposure_seconds).toFixed(2))+" s":"",
                                win.loaded.rawBits?win.loaded.rawBits+" bit":""].filter(Boolean).join("   ·   ")}
                        }
                        RowLayout{
                            Layout.fillWidth:true
                            L{text:win.t("感光平面 · 中值","Plane · Median");Layout.fillWidth:true}
                            Repeater{
                                model:[win.guided?win.t("RAW 极值","RAW max"):"P99.9",win.t("余量 EV","EV left"),win.t("剪切","Clip"),win.t("扫描剪切","Scan clip")]
                                L{required property string modelData;text:modelData;Layout.preferredWidth:win.width<1070?52:66;font.pixelSize:11;horizontalAlignment:Text.AlignRight}
                            }
                        }
                        Repeater{
                            model:win.loaded.planes||[]
                            RowLayout{
                                id:line
                                required property var modelData
                                Layout.fillWidth:true
                                H{text:line.modelData.name;Layout.preferredWidth:24;color:win.roleColor(text)}
                                Rectangle{
                                    Layout.fillWidth:true;Layout.minimumWidth:16;height:5;radius:2;color:Theme.canvas
                                    Rectangle{height:5;radius:2;width:parent.width*Math.min(1,Math.max(0,line.modelData.median));color:win.roleColor(line.modelData.name)}
                                }
                                L{text:win.percent(line.modelData.median);Layout.preferredWidth:55;horizontalAlignment:Text.AlignRight}
                                Repeater{
                                    model:[win.guided?"scanMax":"p999","headroom","clip","scanClip"]
                                    L{
                                        required property string modelData
                                        property real v:modelData==="headroom"&&win.guided?
                                            (line.modelData.scanMax>0?Math.max(0,-Math.log2(line.modelData.scanMax)):-1):Number(line.modelData[modelData])
                                        Layout.preferredWidth:win.width<1070?52:66;horizontalAlignment:Text.AlignRight
                                        color:modelData==="scanMax"?(v>=1?Theme.warning:Theme.text):modelData==="headroom"?Theme.text:v>=(modelData==="p999" ? 0.90 :1e-15)?Theme.warning:Theme.text
                                        text:modelData==="scanMax"?(isFinite(v)?Math.round(255*Math.max(0,Math.min(1,v))):"—"):modelData==="headroom"?(v<0?"—":v.toFixed(2)):v>0&&v<.0001?"<0.01%":win.percent(v)
                                    }
                                }
                                ToolTip.visible:statsHover.hovered
                                ToolTip.text:"N "+line.modelData.count+"    μ "+Number(line.modelData.mean).toFixed(5)+"   P90−P10 / P50   "+win.percent(line.modelData.uniformity)
                                HoverHandler{id:statsHover}
                            }
                        }
                        Wrap{visible:!win.loaded.planes;text:lightCal.shown==="RGB"?win.t("合成预览 · 点击 R、G、B 分别查看全部感光平面","Composite · click an R, G or B slot to inspect its planes"):win.t("原始读数不受预览处理影响","Metering is independent of preview processing")}
                        Item{Layout.fillHeight:true}
                    }
                }
            }
            Rectangle {
                Layout.preferredWidth:win.width<1100?247:270;Layout.fillHeight:true;color:Theme.panel;radius:7
                ColumnLayout {
                    anchors.fill:parent;anchors.margins:12;spacing:8;enabled:!win.blocked
                    RowLayout {
                        H{Layout.fillWidth:true;color:Theme.accent;text:win.mixSaved?win.t("校准记录","Calibration record"):win.showReport?win.t("测量结果","Results"):win.t("导入原片","Import RAWs")}
                        B{visible:!!win.report.message&&!win.mixed;text:win.showReport?win.t("查看原片","Files"):win.t("测量结果","Results");onClicked:win.showFiles=!win.showFiles}
                        H{visible:!win.report.message;text:win.count+" / "+win.requiredCount}
                    }
                    Line{}
                    ScrollView {
                        id:filesScroll;clip:true;visible:!win.showReport&&!win.mixSaved;Layout.fillWidth:true;Layout.fillHeight:true;contentWidth:availableWidth
                        ColumnLayout {
                            width:filesScroll.availableWidth-6;spacing:7
                            B{visible:win.three||(win.fine&&!lightCal.verifying);Layout.fillWidth:true;text:win.t("整组导入 · 按文件名识别","Load named set…");onClicked:{groupPicker.open()}}
                            Repeater{
                                id:sourceSlots
                                model:win.guided?win.guideOrder:lightCal.roles
                                RowLayout{
                                    id:slotRow
                                    property alias pickerButton:sourceButton
                                    required property string modelData
                                    property string path:lightCal.paths[modelData]||""
                                    Layout.fillWidth:true;spacing:4
                                    B{
                                        id:sourceButton;objectName:"sourceSlot_"+slotRow.modelData
                                        textElide:Text.ElideMiddle
                                        Layout.fillWidth:true;Layout.preferredWidth:95;Layout.minimumWidth:86
                                        highlighted:(win.guided?win.guideRole:lightCal.shown)===slotRow.modelData
                                        text:win.label(slotRow.modelData)+"   ·   "+(slotRow.path?slotRow.path.split(/[\\/]/).pop():win.t("选择或拖入…","Choose / drop…"))
                                        onClicked:{
                                            if(win.guided)win.selectGuide(slotRow.modelData)
                                            if(!slotRow.path||win.mixed)win.pick(slotRow.modelData)
                                            else if(!win.guided){win.guideRequested=false;win.previewRequested=true;lightCal.showRole(slotRow.modelData)}
                                        }
                                        ToolTip.text:slotRow.path;ToolTip.visible:hovered&&!!slotRow.path
                                        DropArea{anchors.fill:parent;onDropped:function(d){if(d.urls.length===1)win.assign(slotRow.modelData,d.urls[0].toString())}}
                                    }
                                    B{Layout.preferredWidth:26;Layout.minimumWidth:26;leftPadding:0;rightPadding:0;visible:!!slotRow.path;text:"×";onClicked:win.assign(slotRow.modelData,"")}
                                }
                            }
                            Mark{visible:win.multi&&(!win.guided||win.count===win.requiredCount);caption:win.t("确认同组、角色及拍摄顺序","Confirm group, roles and order");active:win.confirmed;onClicked:win.confirmed=!win.confirmed}
                            Line{}
                            H{visible:win.guided;text:win.t("联机文件夹","Tether folder")}
                            Wrap{
                                visible:win.guided&&!lightCal.folder
                                text:win.t("自动接收相机软件保存的原片。","Receive new files from your capture app.")
                            }
                            B{
                                Layout.fillWidth:true
                                text:lightCal.folder?win.t("停止自动接收","Stop watching"):win.t("选择联机文件夹…","Choose capture folder…")
                                highlighted:!!lightCal.folder
                                onClicked:lightCal.folder?win.watchFolder(""):folder.open()
                            }
                            Rectangle{
                                visible:win.guided&&!!lightCal.folder
                                Layout.fillWidth:true;radius:6;color:Theme.field
                                implicitHeight:inboxText.implicitHeight+22
                                ColumnLayout{
                                    id:inboxText
                                    anchors.centerIn:parent;width:parent.width-22;spacing:6
                                    Wrap{
                                        font.bold:true;color:win.inboxAmbiguous?Theme.warning:Theme.accent
                                        text:win.inboxAmbiguous?win.t("请选择本次试拍","Select the intended RAW"):
                                            lightCal.busy?win.t("正在读取 RAW…","Reading RAW…"):
                                            !win.receiving?win.t("返回曝光引导后自动接收","Resume in the guide"):
                                            win.airUnsafe?win.t("请核对 AIR 连接和亮灯状态","Check AIR and active lights"):
                                            win.t("已就位，可以按快门了","Ready. Press the shutter.")
                                    }
                                    Wrap{
                                        text:win.inboxAmbiguous?win.t("有多张原片或拍摄状态待核对。请确认灯值、通道和文件。","Check the file, channel and light levels before importing."):
                                            win.t("自动接收下一张 ","Watching for the next ")+win.guideRole+" RAW"
                                    }
                                    Wrap{text:lightCal.folder;font.pixelSize:11;wrapMode:Text.WrapAnywhere}
                                }
                            }
                            Mode{
                                id:inbox
                                visible:!!lightCal.folder&&(!win.guided||win.inboxAmbiguous)
                                model:lightCal.candidates
                                displayText:currentText?currentText.split("/").pop():win.t("等待新文件…","Waiting for files…")
                            }
                            RowLayout{
                                visible:win.inboxAmbiguous
                                B{Layout.fillWidth:true;text:win.t("忽略本批","Skip batch");onClicked:win.chooseArrival("")}
                                B{Layout.fillWidth:true;text:win.t("导入所选","Import");enabled:!!inbox.currentText;highlighted:true;onClicked:win.chooseArrival(inbox.currentText)}
                            }
                            RowLayout{
                                visible:!!lightCal.folder&&!win.guided
                                Mode{id:assignTo;model:lightCal.roles}
                                B{text:win.t("导入","Import");enabled:!!inbox.currentText&&!!assignTo.currentText;onClicked:win.assign(assignTo.currentText,inbox.currentText)}
                            }
                            Wrap{
                                readonly property var sample:lightCal.readings[win.guideRole]||({})
                                visible:win.guided&&!!sample.knobs
                                text:win.t("导入时灯值","Levels at import")+"\n"+win.rgbLevels(sample.knobs)+
                                    (sample.device&&sample.device.off?"\n"+sample.device.off+win.t(" 当时已关闭，显示保留亮度"," off at import. Stored levels shown."):"")
                            }
                        }
                    }
                    ScrollView {
                        id:reportScroll;clip:true;visible:win.showReport;Layout.fillWidth:true;Layout.fillHeight:true;contentWidth:availableWidth
                        ColumnLayout {
                            width:reportScroll.availableWidth-5;spacing:10
                            ColumnLayout {
                                objectName:"mixed-signal"
                                visible:win.mixed&&!!win.report.mix
                                Layout.fillWidth:true;spacing:6
                                Wrap {text:win.report.balancePeaks?win.t("扫描区直方图主峰","Scan histogram peaks"):win.t("取样区 RAW 均值","Mean RAW signal")}
                                Repeater {
                                    model:win.mixed?(win.report.balancePeaks||win.report.mix||[]):[]
                                    RowLayout {
                                        id:channel
                                        required property real modelData
                                        required property int index
                                        readonly property string key:["R","G","B"][index]
                                        Layout.fillWidth:true;spacing:8
                                        H {text:channel.key;color:win.roleColor(text);Layout.preferredWidth:14}
                                        Rectangle {
                                            Layout.fillWidth:true;implicitHeight:7;radius:2;color:Theme.canvas
                                            Rectangle {
                                                height:parent.height;radius:2
                                                width:parent.width*Math.min(1,Math.max(0,channel.modelData))
                                                color:win.roleColor(channel.key)
                                            }
                                        }
                                        L {text:win.report.balancePeaks?Math.round(channel.modelData*255):win.percent(channel.modelData);Layout.preferredWidth:58;horizontalAlignment:Text.AlignRight}
                                    }
                                }
                            }
                            Wrap {
                                id:reportHint
                                font.pixelSize:13;lineHeight:1.25
                                color:win.report.ok?Theme.text:Theme.warning
                                text:(win.zh?win.report.messageZh:win.report.message)||""
                            }
                            Repeater{
                                model:[["extracted",win.t("合成原值","Composite")],["mix",win.t("实测 MIX","Actual MIX")],["predicted",win.t("预测 MIX","Predicted MIX")],["residual",win.t("叠加误差","Residual")],["ratios",win.t("相对光量 ×","Relative output ×")],["gains",win.t("平衡增益","Balance gains")],["balanced",win.t("平衡后","Balanced")]]
                                ColumnLayout{
                                    required property var modelData
                                    property var array:win.report[modelData[0]]
                                    visible:!!array&&array.length>0&&!(win.mixed&&modelData[0]==="mix")
                                    L{text:modelData[1]+"   ·   R / G / B";font.pixelSize:11}
                                    H{text:!array?"":modelData[0]==="residual"?array.map(win.percent).join(" / "):win.tuple(array,3);color:Theme.accent}
                                }
                            }
                            H{visible:win.report.spread!==undefined;text:win.t("中性离散度  ","Neutral spread  ")+win.percent(win.report.spread||0)}
                            Wrap{visible:!!win.report.ratios;text:win.t("光量倍率不是旋钮百分比，调整后重拍。","Output ratios are not dial percentages. Retake after adjusting.")}
                            Wrap{visible:!!win.report.submission;text:(win.report.submission||[]).map(function(s){return s.split("/").pop()}).join("\n")}
                            Wrap{visible:!!win.report.matrix4;text:win.t("交叉响应  ·  R / G / B 灯","Response  ·  R / G / B lamps")+"\n"+(win.report.matrix4||[]).map(function(a,i){return ["R","G1","G2","B"][i]+"   "+win.tuple(a,3)}).join("\n")}
                        }
                    }
                    Line{}
                    ColumnLayout {
                        visible:win.mixSaved
                        Layout.fillWidth:true;Layout.fillHeight:true;spacing:10
                        H{Layout.fillWidth:true;text:win.savedMixName;textFormat:Text.PlainText}
                        Wrap{text:win.t("保存的灯值","Saved levels")}
                        H{Layout.fillWidth:true;text:win.rgbLevels(win.savedLevels)}
                        Wrap{text:win.t("返回校准首页，点「校准记录」查看保存的参数。","Open Records on the calibration home screen to review the settings.")}
                        Item{Layout.fillHeight:true}
                    }
                    Wrap{id:finishHint;visible:!!win.finishWarning;color:Theme.warning;text:win.finishWarning}
                    B{Layout.fillWidth:true;visible:lightCal.hasWork;text:win.t("重新采集","New set");onClicked:win.replaceSet(function(){win.clearFlags();win.resetGuide();lightCal.reset()})}
                    B{
                        Layout.fillWidth:true;enabled:win.ready&&win.validDials;highlighted:enabled&&!win.guided
                        visible:!win.showReport&&!win.mixed&&!win.mixSaved&&win.sampleReady&&(!win.guided||win.count===win.requiredCount)
                        text:win.delivery?win.t("检查交付文件","Check files"):lightCal.verifying?win.t("验证新参考","Verify new set"):win.t("测量并复测增益…","Measure for verification…")
                        onClicked:{win.showFiles=false;win.note="";lightCal.measure(win.confirmed)}
                    }
                    Wrap{visible:win.showReport&&win.report.pointAligned===false;color:Theme.warning
                        text:win.t("未精确对齐。若需调整，请返回原片核对，修改后重新拍摄。","Peaks differ. Review the RAWs and retake after adjusting.")}
                    B{Layout.fillWidth:true;visible:win.showReport&&!win.mixed&&!win.delivery&&lightCal.phase==="measured"&&!!win.report.ok;highlighted:true
                        text:win.t("开始独立复测","Start verification");onClicked:{win.clearFlags();win.resetGuide();win.dialsChecked=false;lightCal.startCheck()}}
                    Mark{visible:win.showReport&&!win.delivery&&win.accepted;caption:win.report.pointAligned===false?win.t("确认保留偏差和实际灯值","Keep offsets and levels"):win.t("确认记录的三路灯值","Confirm recorded levels");active:win.dialsChecked;onClicked:win.dialsChecked=!win.dialsChecked}
                    Field{id:preset;visible:win.showReport&&win.accepted;placeholderText:win.t("校准记录名称","Record name")}
                    B{Layout.fillWidth:true;visible:win.showReport&&win.accepted;highlighted:enabled
                        text:win.delivery?win.t("保存交付清单","Save checklist"):win.t("保存校准记录","Save verified record")
                        enabled:(win.delivery||win.dialsChecked)&&preset.text.trim().length>0;onClicked:{lightCal.archive(preset.text);win.selected=0}}
                }
            }
        }
        Wrap {
            visible:!!text;Layout.leftMargin:16;Layout.bottomMargin:9;Layout.rightMargin:16;color:win.mixSaved&&!win.note?Theme.accent:win.note||lightCal.message?Theme.warning:Theme.muted
            text:win.airApply||(rgbLightController.airPending&&!win.pollingAir)?win.t("正在核对 AIR 灯值…","Verifying AIR settings…"):lightCal.busy?
                win.t("正在读取原片…","Reading RAWs…"):win.note||win.translate(lightCal.message)||
                (win.choosing||win.guided?"":win.t("同组保持曝光不变。","Keep exposure fixed across the set."))
        }
    }
    CalibrationComplete { id:completion; host:win }
    Dialog {
        id:inputError
        objectName:"calibrationError"
        property string reason:""
        modal:true;anchors.centerIn:parent
        width:Math.min(440,win.width-48);padding:20
        onOpened:errorOK.forceActiveFocus()
        background:Rectangle{color:Theme.panel;radius:7;border.color:Theme.border}
        contentItem:ColumnLayout {
            spacing:14
            H{text:win.t("校准未完成","Calibration incomplete");color:Theme.warning;font.pixelSize:17}
            Wrap{text:inputError.reason;textFormat:Text.PlainText;color:Theme.text;font.pixelSize:14}
            B{id:errorOK;Layout.alignment:Qt.AlignRight;text:win.t("知道了","OK");onClicked:inputError.close()}
        }
    }
    Dialog {
        id:lampLibrary
        objectName:"lampLibrary"
        property string picked:""
        modal:true;anchors.centerIn:parent;width:494;padding:20
        background:Rectangle{radius:8;color:Theme.panel;border.color:Theme.border}
        contentItem:ColumnLayout {
            spacing:12
            H{text:win.t("灯光预设","Lamp presets");font.pixelSize:16}
            ListView{
                id:lampList
                visible:count>0
                Layout.fillWidth:true;Layout.preferredHeight:Math.min(286,contentHeight)
                model:lightCal.lampNames;clip:true;spacing:6
                currentIndex:lightCal.lampNames.indexOf(lampLibrary.picked)
                ScrollBar.vertical:ScrollBar{}
                delegate:ThemedButton{
                    id:entry
                    required property string modelData
                    width:lampList.width-13;height:45
                    readonly property string levels:win.lampSummary(lightCal.lampPreset(modelData))
                    highlighted:lampLibrary.picked===modelData
                    Accessible.name:modelData+"  "+levels
                    ToolTip.visible:hovered||visualFocus
                    ToolTip.delay:350
                    ToolTip.text:levels
                    contentItem:RowLayout{
                        spacing:12
                        Label{
                            Layout.fillWidth:true;Layout.minimumWidth:24
                            text:entry.modelData;textFormat:Text.PlainText
                            color:Theme.text;font.bold:true;elide:Text.ElideMiddle
                        }
                        Label{text:entry.levels;color:entry.highlighted?Theme.accent:Theme.muted}
                    }
                    onClicked:lampLibrary.picked=modelData
                }
            }
            Wrap{visible:!lampLibrary.picked;text:win.t("暂无预设。完成校准时会自动保存灯板型号和三色亮度。","No presets yet. Finish calibration to save the panel model and RGB levels automatically.")}
            Wrap{visible:!!lampLibrary.picked;text:win.t("载入只更新软件中的灯值。PRO 在灯板上调节，AIR 需点击「应用到 AIR」。","Loading does not change the lamp. Adjust PRO on the panel or choose Apply to AIR.")}
            RowLayout {
                B{text:win.t("删除","Delete");visible:!!lampLibrary.picked;onClicked:{
                    let name=lampLibrary.picked
                    win.ask(win.t("删除灯光预设「","Delete lamp preset “")+name+win.t("」？","”?"),function(){
                        if(lightCal.removeLamp(name)){
                            lampLibrary.picked=lightCal.lampNames[0]||""
                            if(win.lampName===name)win.lampName=""
                        }else{
                            lampLibrary.close()
                            win.warn(win.translate(lightCal.message),editLamp)
                        }
                    })
                }}
                Item{Layout.fillWidth:true}
                B{text:win.t("返回","Back");onClicked:lampLibrary.close()}
                B{text:win.t("载入","Load");visible:!!lampLibrary.picked;highlighted:true;onClicked:win.recallLamp(lampLibrary.picked)}
            }
        }
    }
    Dialog {
        id:confirmBox;objectName:"lightConfirmation"
        modal:true;anchors.centerIn:parent;width:360;padding:20
        background:Rectangle{radius:8;color:Theme.panel;border.color:Theme.border}
        contentItem:ColumnLayout {
            spacing:18
            Wrap{text:win.pendingText;textFormat:Text.PlainText;font.pixelSize:14}
            RowLayout {
                Item{Layout.fillWidth:true}
                B{text:win.t("取消","Cancel");onClicked:confirmBox.reject()}
                B{text:win.t("确认","Confirm");highlighted:true;onClicked:confirmBox.accept()}
            }
        }
        onAccepted:{let action=win.pendingAction;win.pendingAction=null;if(action)action()}
        onRejected:win.pendingAction=null
    }
    Dialog {
        id:library
        modal:true;anchors.centerIn:parent;width:480
        background:Rectangle{radius:8;color:Theme.panel;border.color:Theme.border}
        contentItem:ColumnLayout{
            spacing:12
            H{text:win.t("校准记录与清单","Records and checklists")}
            Mode{id:choose;visible:lightCal.saved.length>0;model:lightCal.saved;currentIndex:win.selected;onActivated:win.selected=currentIndex}
            Wrap{
                text:{
                    let item=win.selectedRecord, a=item.config
                    if(!a)return win.t("还没有保存记录","No saved records")
                    return a.model+"    "+a.mode+"    "+(a.mono?"Mono":"Bayer")+"    "+(a.ref==="base"?(a.roll||win.t("片基","Film base")):win.t("空板","Panel"))+"\n"+
                        (a.rig||"")+"  "+item.created+"\n"+(a.mode==="delivery"?(item.advice.submission||[]).join("\n"):
                        win.rgbLevels(a.knobs)+"    ·    "+(item.camera.model||""))
                }
            }
            Wrap{visible:!!win.selectedRecord.config&&win.selectedRecord.config.mode==="tri";text:win.t("应用三拍平衡将关闭当前 CCM；不写入灯板。原生 TIFF 和 DCP 制档不使用此增益。","Applying three-shot balance disables CCM. No device writes. Native TIFF and DCP profiling bypass it.")}
            Mark{visible:!!win.selectedRecord.config&&win.selectedRecord.config.mode==="tri";caption:win.t("确认同灯值、光路、参考与卷号","Confirm same dials, optics, reference and roll");active:win.physicallyMatched;onClicked:win.physicallyMatched=!win.physicallyMatched}
            Wrap{id:recordWarning;visible:!!win.note;text:win.note;color:Theme.warning}
            RowLayout{
                B{text:win.t("返回","Back");onClicked:library.close()}
                Item{Layout.fillWidth:true}
                B{text:win.t("查看记录","Recall");enabled:!lightCal.busy&&win.selected>=0;onClicked:{win.replaceSet(function(){win.clearFlags();win.resetGuide();win.lampName="";lightCal.recall(win.selected);win.savedMixName=lightCal.saved[win.selected]||"";win.dialsChecked=false;win.step="workspace";library.close()})}}
                B{text:win.t("应用三拍平衡","Apply balance");highlighted:true;enabled:win.physicallyMatched&&!lightCal.busy
                    visible:!!win.selectedRecord.config&&win.selectedRecord.config.mode==="tri"
                    onClicked:{
                        let value=lightCal.balance(win.selected)
                        if(!value.verified||studio.cfg.kind!=="tri"||studio.cfg.sensor!==value.sensor_mode||["tiff_native_linear","dng_dcp"].indexOf(studio.cfg.format)>=0){
                            win.note=win.t("请选择匹配的三拍传感器和 TIFF · ICC / 渲染 DNG。","Choose matching three-shot sensor and ICC TIFF or rendered DNG.")
                            notice.pointTo(recordWarning);return
                        }
                        if(rgbLightController.connected){
                            let levels=[rgbLightController.redEnabled?rgbLightController.redLevel:0,rgbLightController.greenEnabled?rgbLightController.greenLevel:0,rgbLightController.blueEnabled?rgbLightController.blueLevel:0]
                            if(levels.join()!==value.knobs.join()||(value.model==="AIR"?!rgbLightController.airDevice:!rgbLightController.productModel.toUpperCase().includes(value.model))||(value.device&&value.device.serial&&value.device.serial!==rgbLightController.serialNumber)){
                                win.note=win.t("已连接的设备或灯值与配方不一致。","Device or dial settings differ.")
                                notice.pointTo(recordWarning);return
                            }
                        }
                        studio.set("light",value);win.note="";library.close();win.close()
                    }}
            }
        }
    }
    onSelectedChanged:{physicallyMatched=false;note=""}
    Connections{
        target:lightCal
        function onInputFailed(reason){
            if(!win.visible)return
            notice.clear()
            inputError.reason=win.translate(reason)
            inputError.open()
        }
        function onInboxScanned(pending){
            // Keep the state from first detection, including while the file
            // is growing. Recheck it just before automatic assignment.
            let seen={}
            for(const path of pending)
                seen[path]=win.firstSeen[path]||win.arrivalKey
            win.firstSeen=seen
            if(!pending.length)win.inboxAmbiguous=false
            if(win.receiving)Qt.callLater(win.receiveNext)
        }
        function onChanged(){
            if(!lightCal.saved.length)win.selected=-1
            if(!win.count)win.recordName=""
            if(!lightCal.candidates.length&&win.lastIncoming){
                win.lastIncoming=""
                win.firstSeen=({})
            }
            if(win.receiving&&lightCal.candidates.length)Qt.callLater(win.receiveNext)
        }
    }
}
