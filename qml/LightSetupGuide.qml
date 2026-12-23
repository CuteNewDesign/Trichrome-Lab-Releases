import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The window confirms any replacement of a live measurement.
Item {
    id: guide
    required property string step
    required property bool zh
    signal choose(string choice)
    signal openLamps()
    signal openRecords()
    required property int lampCount
    required property int recordCount
    readonly property bool camera:step==="camera"
    readonly property bool shooting:step==="capture"
    readonly property int current:camera?0:shooting?1:2
    function t(a,b){return zh?a:b}
    readonly property var options:camera ? [
        ["color",t("彩色相机","Color camera"),
         t("能直接拍彩色照片。即使设为黑白风格，也选这一项。","Choose this if the camera can capture color, even when using a black-and-white picture style."),
         t("拜耳彩色 RAW","Bayer color RAW")],
        ["mono",t("单色相机","Monochrome camera"),
         t("传感器只记录明暗。校准和正式拍摄都要逐灯拍摄，每次只亮一色。","For a sensor that records brightness only. Use one light at a time for both calibration and film capture."),
         t("仅三合一","Three shots only")]
    ] : shooting ? [
        ["tri",t("三合一","Three shots"),
         t("校准时三灯同开，拍一张混光 RAW。正式拍摄时每次只亮一色，红、绿、蓝各拍一张。","Calibrate with one RAW under all three lights. For each film frame, take a separate exposure under each light."),
         t("正式拍摄  ·  每格 3 张","Film  ·  3 shots per frame")],
        ["single",t("单张混光","Single shot"),
         t("校准时三灯同开，拍一张混光 RAW。正式拍摄也保持三灯同开，每格拍一张。","Calibrate with one RAW under all three lights. Keep them on together for one exposure per film frame."),
         t("正式拍摄  ·  每格 1 张","Film  ·  1 shot per frame")]
    ] : [
        ["quick",t("对齐到光源","Align to light source"),
         t("三灯同开，拍摄空白光源。若无法自动对焦，请切换到手动对焦（MF）。导入后自动测量。","Photograph the blank light panel with all three lights on. If autofocus fails, use manual focus (MF). Measurement is automatic."),
         t("空板  ·  绿通道基准","Panel  ·  Green reference")],
        ["base",t("对齐到片基","Align to film base"),
         t("放入同卷已冲洗的未曝光片基，导入后框选片基。拍摄底片时仍用 5500 K。此模式不适合制作 DCP 或 ICC。","Select the clear developed film base from this roll after import. Keep 5500 K for film capture. Not for DCP or ICC profiling."),
         t("片基  ·  蓝通道基准","Film base  ·  Blue reference")]
    ]

    ColumnLayout {
        width:Math.min(800,guide.width-76)
        anchors.centerIn:parent
        spacing:16
        RowLayout {
            spacing:10
            Repeater {
                model:[guide.t("相机类型","Camera"),guide.t("拍摄方式","Capture"),
                       guide.t("校准目标","Goal")]
                RowLayout {
                    id:crumb
                    required property string modelData
                    required property int index
                    spacing:8
                    Rectangle {visible:crumb.index>0;implicitWidth:21;implicitHeight:1;color:Theme.border}
                    Label {
                        text:"0"+(crumb.index+1)+"   "+crumb.modelData;font.pixelSize:12
                        font.bold:crumb.index===guide.current
                        color:crumb.index===guide.current?Theme.accent:crumb.index<guide.current?Theme.muted:Theme.dim
                    }
                }
            }
        }
        Label {
            Layout.fillWidth:true;font.bold:true;font.pixelSize:24;color:Theme.text;wrapMode:Text.Wrap
            text:guide.camera?guide.t("你使用的是哪种相机？","Which camera are you using?"):
                guide.shooting?guide.t("每格底片准备怎么拍？","How will you capture each frame?"):
                guide.t("用什么作为校准参考？","Which calibration reference will you use?")
        }
        RowLayout {
            spacing:16;Layout.fillWidth:true
            Repeater {
                model:guide.options
                AbstractButton {
                    id:card
                    required property var modelData
                    readonly property string code:modelData[0]
                    objectName:"choice-"+code
                    Layout.fillWidth:true;Layout.preferredWidth:1
                    Layout.preferredHeight:guide.height<550?213:238
                    hoverEnabled:true;focusPolicy:Qt.StrongFocus
                    text:modelData[1]
                    Accessible.description:modelData[2]
                    onClicked:guide.choose(code)
                    background:ControlSurface {
                        color:!card.enabled?Theme.field:card.down?Theme.active:card.hovered?Theme.raised:Theme.panel
                        outline:card.hovered||card.visualFocus?Theme.accent:Theme.line
                    }
                    contentItem:ColumnLayout {
                        spacing:8
                        RowLayout {
                            Layout.leftMargin:22;Layout.topMargin:20;Layout.rightMargin:22
                            Row {
                                spacing:5;Layout.alignment:Qt.AlignVCenter
                                Repeater {
                                    model:card.code==="mono"?["#969696","#bfbfbf","#e1e1e1"]:
                                         card.code==="quick"?["#77b68d"]:card.code==="base"?["#82a7d8"]:
                                         card.code==="single"?["#e1e1e1"]:["#d7837f","#77b68d","#82a7d8"]
                                    ControlSurface {
                                        required property string modelData
                                        required property int index
                                        objectName:"lamp-"+card.code+"-"+index
                                        width:11;height:width;radius:2
                                        color:modelData;outline:"transparent";lineWidth:0
                                    }
                                }
                            }
                            Item{Layout.fillWidth:true}
                            Label{text:card.modelData[3];color:card.enabled?Theme.accent:Theme.dim;font.pixelSize:12}
                        }
                        Item{Layout.preferredHeight:guide.height<550?11:24}
                        Label{Layout.leftMargin:22;color:card.enabled?Theme.text:Theme.dim;text:card.text;font.bold:true;font.pixelSize:19}
                        Label{
                            Layout.fillWidth:true;Layout.leftMargin:22;Layout.rightMargin:22
                            text:card.modelData[2];wrapMode:Text.Wrap;color:Theme.muted;font.pixelSize:13;lineHeight:1.2
                        }
                        Label {
                            visible:card.code==="base";Layout.leftMargin:22;Layout.rightMargin:22
                            Layout.fillWidth:true;wrapMode:Text.Wrap;color:Theme.warning;font.pixelSize:13
                            text:guide.t("不适合制作 DCP 或 ICC。","Not suitable for DCP or ICC profiling.")
                        }
                        Item{Layout.fillHeight:true}
                        Label {
                            Layout.leftMargin:22;Layout.bottomMargin:18;font.bold:true;font.pixelSize:13;color:Theme.accent
                            text:card.code==="color"||guide.shooting?guide.t("下一步","Next"):guide.t("开始校准","Start calibration")
                        }
                    }
                }
            }
        }
        RowLayout {
            visible:guide.camera
            Layout.alignment:Qt.AlignHCenter
            spacing:14
            ThemedButton {
                objectName:"openLampPresets"
                Layout.preferredWidth:196;Layout.preferredHeight:38
                text:guide.t("灯光预设","Lamp presets")+"    "+guide.lampCount
                font.bold:true;font.pixelSize:14
                baseColor:Theme.stone?Theme.lightSurface:"#ffc47e"
                foregroundColor:Theme.stone?Theme.lightInk:"#30200e";outlineColor:baseColor
                hoverColor:Theme.stone?Theme.lightHover:"#ffd59e"
                pressedColor:Theme.stone?Theme.lightPressed:"#efa75e"
                onClicked:guide.openLamps()
            }
            ThemedButton {
                objectName:"openCalRecords"
                Layout.preferredWidth:196;Layout.preferredHeight:38
                text:guide.t("校准记录","Records")+"    "+guide.recordCount
                font.bold:true;font.pixelSize:14;primary:true
                onClicked:guide.openRecords()
            }
        }
        RowLayout {
            Layout.fillWidth:true;Layout.minimumHeight:34;spacing:12
            Label {
                Layout.fillWidth:true;color:Theme.muted;wrapMode:Text.Wrap;font.pixelSize:12
                horizontalAlignment:guide.camera?Text.AlignHCenter:Text.AlignLeft
                text:guide.camera?guide.t("不确定？普通彩色相机请选择左侧。","Not sure? Most cameras capture color."):
                    guide.shooting?guide.t("两种方式均拍一张混光 RAW。校准时固定白平衡 5500 K。","Use one mixed-light RAW. Keep white balance at 5500 K during calibration."):
                    guide.t("M 档  ·  镜头最佳光圈（建议 f/4–f/8）  ·  最低原生 ISO（如 64、80 或 100）  ·  固定白平衡 5500 K","Manual  ·  Sharpest aperture (try f/4–f/8)  ·  Lowest native ISO (e.g. 64, 80 or 100)  ·  WB fixed at 5500 K")
            }
            ThemedButton {
                objectName:"choice-delivery"
                visible:guide.step==="intent"
                text:guide.t("检查交付文件…","Check files…")
                onClicked:guide.choose("delivery")
            }
        }
    }
}
