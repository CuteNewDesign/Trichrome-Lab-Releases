import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Delivery and legacy fine-tuning retain the checklist. New captures use LightExposureCoach.
Rectangle {
    id: guide
    color:Theme.bg;radius:7
    required property bool zh
    required property var cfg
    required property bool checking
    required property string title
    required property var paths
    readonly property bool delivery:cfg.mode==="delivery"
    readonly property bool fine:cfg.mode==="fine"&&!checking
    readonly property bool pro:cfg.model==="PRO"
    readonly property bool base:cfg.ref==="base"
    readonly property var steps:buildSteps()
    function t(a,b){return zh?a:b}
    function buildSteps(){
        let s=[]
        if(!delivery&&cfg.mode!=="fine")return s
        if(delivery){
            s.push(["MIX · WB",t("三灯一起亮，拍空板，用这张照片设置相机自定义白平衡。","Turn on all three lights. Shoot a blank panel and set custom WB in the camera."),["wbMix"]])
            s.push([t("MIX · 色卡与空板","MIX · Chart and flat"),t("放入透射色卡拍一张，再移走色卡拍一张空板。组内曝光和机位不变。","Shoot the chart. Remove it and shoot the flat. Keep the same framing and exposure."),["chartMix","flatMix"]])
            if(pro)s.push([t("W · 独立白光","W · Separate white light"),t("切到独立白光，重新拍空板设 WB，再拍色卡和空板。","Switch to white light. Repeat the WB, chart and flat sequence."),["wbWhite","chartWhite","flatWhite"]])
            s.push([t("检查交付文件","Check files"),t("按右侧标记导入全部原片。WB 参考只用于检查，无需交付。","Load all RAWs by role on the right. Keep WB references locally."),[]])
            return s
        }
        s.push([checking?t("保持原来的拍摄条件","Keep the original setup"):base?t("放入同卷片基","Insert the film base"):t("准备空白灯板","Prepare a blank panel"),
            (base?t("使用同卷已冲洗的未曝光片基，填写卷号。","Use processed, unexposed film from this roll. Enter its ID. "):t("拍摄空白光源。若无法自动对焦，请切换到手动对焦（MF）。","Photograph the blank light panel. If autofocus fails, use manual focus (MF). "))+
            t("固定机位、光圈、快门和 ISO。","Lock framing, aperture, shutter and ISO."),[]])
        if(fine)s.push([t("逐灯拍摄 3 张 RAW","Shoot 3 separate RAWs"),
            t("每次只亮一色，保持记录中的灯值。","Use one light at a time at the recorded levels."),["R","G","B"]])
        s.push([fine?t("再拍 1 张混光 MIX","Add one MIX frame"):t("拍 1 张混光 MIX","Shoot one MIX frame"),
            t("同时开启 R、G、B，按正式曝光拍一张 RAW。","Turn on R, G and B together. Shoot one RAW at working exposure. ")+
            (fine?t("可选：关掉全部灯，补拍一张同曝光的环境光。","Optional: switch all lights off for an ambient frame."):checking?t("请重新拍摄，不复用首张。","Use a fresh exposure."):t("不要分三次拍。","Do not shoot separate channels.")),["MIX"]])
        s.push([checking?t("验证新参考","Verify the retake"):t("导入并测量","Import and measure"),
            (base?t("导入后，把取样框和扫描区都放在干净片基内，避开齿孔、边字和漏光。","Keep both the sample and scan boxes inside clear film, away from perforations, markings and light leaks. "):
                  t("在右侧导入原片，检查取样框和扫描区。","Load the RAWs on the right. Check the sample and scan area. "))+
            (checking?t("用新照片验证首组结果。","Verify with the new files."):
             t("按读数调整灯值并重拍。","Adjust the lights as indicated and retake.")),[]])
        return s
    }
    ScrollView {
        id: scroller
        anchors.fill:parent;anchors.margins:18;clip:true;contentWidth:availableWidth
        ColumnLayout {
            width:scroller.availableWidth-6;spacing:16
            Label {text:guide.checking?guide.t("独立复测","Verification"):guide.t("拍摄清单","Shot list");color:Theme.accent;font.pixelSize:13;font.bold:true}
            Label {text:guide.title;color:Theme.text;font.pixelSize:20;font.bold:true;Layout.fillWidth:true;wrapMode:Text.Wrap}
            Repeater {
                model:guide.steps
                Rectangle {
                    id:card
                    required property var modelData
                    required property int index
                    property bool done:modelData[2].length>0&&modelData[2].every(function(k){return !!guide.paths[k]})
                    radius:7;Layout.fillWidth:true;implicitHeight:info.implicitHeight+26
                    color:Theme.raised;border.color:done?Theme.activeBorder:Theme.line
                    Rectangle {
                        x:12;y:12;width:24;height:24;radius:12;color:card.done?Theme.accent:Theme.active
                        Label {anchors.centerIn:parent;color:card.done?Theme.accentInk:Theme.accent;text:card.done?"✓":String(card.index+1);font.bold:true}
                    }
                    ColumnLayout {
                        id:info
                        anchors.top:parent.top;anchors.topMargin:13;anchors.left:parent.left;anchors.leftMargin:47
                        anchors.right:parent.right;anchors.rightMargin:12;spacing:5
                        Label {Layout.fillWidth:true;text:card.modelData[0];font.pixelSize:14;font.bold:true;color:Theme.text;wrapMode:Text.Wrap}
                        Label {Layout.fillWidth:true;text:card.modelData[1];font.pixelSize:13;color:Theme.muted;lineHeight:1.2;wrapMode:Text.Wrap}
                    }
                }
            }
        }
    }
}
