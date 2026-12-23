import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Shapes

Rectangle {
    id: vp
    objectName:"filmViewport"
    property bool film:false
    property bool dropper:false
    readonly property var baseBox:lightCal.config.baseArea||[]
    readonly property bool composite:lightCal.shown==="RGB"
    readonly property var pixelBox:lightCal.readings[composite?"R":lightCal.shown]?.roiPixels||[]
    onBaseBoxChanged:if(!baseBox.length)dropper=false
    required property bool chinese
    color:Theme.canvas;radius:6;clip:true
    property bool editingScan:false
    readonly property var sampleBox: lightCal.config.roi
    readonly property var scanBox: lightCal.config.scan
    property var draft: []
    readonly property bool locked: lightCal.busy || lightCal.verifying || lightCal.phase==="saved"
    function t(a,b){return chinese?a:b}
    function setBox(b){
        if(film){lightCal.sampleFilm(b);return}
        if(b[2]<.021||b[3]<.021)return
        if(editingScan){
            let r=sampleBox
            if(b[0]>r[0]||b[1]>r[1]||b[0]+b[2]<r[0]+r[2]||b[1]+b[3]<r[1]+r[3])return
        }
        lightCal.change(editingScan?"scan":"roi",b)
    }
    // Keep the toolbar and cursor on the same 24-unit grid at every display scale.
    component FilmGlyph: Shape {
        id: glyph
        required property bool pipette
        property bool pointer: false
        property color ink: Theme.text
        readonly property string contour: pipette
            ? "M3 21 L4 17 L12 9 L10 7 L12 5 L13.5 6.5 L16.5 3.5 A2.83 2.83 0 0 1 20.5 7.5 L17.5 10.5 L19 12 L17 14 L15 12 L7 20 Z"
            : "M8 3 H4 Q3 3 3 4 V8 M16 3 H20 Q21 3 21 4 V8 M21 16 V20 Q21 21 20 21 H16 M8 21 H4 Q3 21 3 20 V16 M8 12 H16 M12 8 V16"
        width: 24; height: 24
        preferredRendererType: Shape.CurveRenderer
        antialiasing: true
        Accessible.ignored: true
        // A dark outer keyline keeps the white pointer legible over clear film.
        ShapePath {
            strokeWidth: 3.2
            strokeColor: glyph.pointer ? "#12161a" : "transparent"
            joinStyle: ShapePath.RoundJoin
            fillColor: "transparent"
            PathSvg { path: glyph.contour }
        }
        ShapePath {
            strokeWidth: glyph.pointer ? 1.35 : 1.8
            strokeColor: glyph.ink
            fillColor: glyph.pointer ? "#192025" : "transparent"
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathSvg { path: glyph.contour + (glyph.pipette ? " M12 9 L15 12" : "") }
        }
    }
    component FilmTool: ThemedButton {
        id: tool
        required property bool pipette
        implicitWidth: 36; implicitHeight: 32
        padding: 0; leftPadding: 0; rightPadding: 0
        Accessible.name: text
        Accessible.checked: highlighted
        ToolTip.text: text
        ToolTip.visible: (hovered || visualFocus) && enabled
        ToolTip.delay: 350
        contentItem: Item {
            FilmGlyph {
                anchors.centerIn: parent
                scale: 0.9
                pipette: tool.pipette
                ink: !tool.enabled ? Theme.switchOff : tool.highlighted ? Theme.accent : Theme.text
            }
        }
    }
    RowLayout{
        id:toolbar
        anchors.left:parent.left;anchors.right:parent.right;anchors.top:parent.top;anchors.margins:9
        FilmTool {
            objectName: "filmSelectTool"
            visible: vp.film
            pipette: false
            text: vp.t("框选片基", "Select film base")
            enabled: !vp.locked
            highlighted: !vp.dropper
            onClicked: vp.dropper = false
        }
        FilmTool {
            objectName: "filmDropper"
            visible: vp.film
            pipette: true
            text: vp.t("吸管 · 读取 8×8 像素均值", "Eyedropper · average 8×8 pixels")
            enabled: !vp.locked && vp.baseBox.length > 0
            highlighted: vp.dropper
            onClicked: vp.dropper = true
        }
        ThemedButton{
            visible:!vp.film
            text:vp.t("取样框","Sample")
            highlighted:!vp.editingScan
            onClicked:vp.editingScan=false
        }
        ThemedButton{
            visible:!vp.film
            text:vp.t("扫描区","Scan area")
            enabled:!vp.locked
            highlighted:vp.editingScan
            onClicked:vp.editingScan=true
        }
        Label{
            visible:vp.film&&vp.baseBox.length>0&&vp.pixelBox.length>0
            color:Theme.muted;font.pixelSize:11
            text:vp.pixelBox.length?vp.pixelBox[2]+" × "+vp.pixelBox[3]+" px":""
        }
        Item{Layout.fillWidth:true}
        Label {
            visible: vp.film && vp.composite
            text: vp.t("RGB 合成预览", "RGB composite")
            color: Theme.accent
            font.pixelSize: 12
            font.weight: Font.DemiBold
        }
        ThemedButton{visible:!vp.film;enabled:!vp.locked;text:vp.t("重置","Reset");onClicked:{
            lightCal.change("scan",[0,0,1,1]);lightCal.change("roi",[.4,.4,.2,.2])
        }}
        ThemedButton{text:"RGB";visible:!(vp.film&&vp.composite)&&!!lightCal.advice.extracted&&lightCal.config.mode==="tri";onClicked:lightCal.showRole("RGB")}
    }
    Image{
        id:image
        anchors.top:toolbar.bottom;anchors.bottom:hint.top;anchors.left:parent.left;anchors.right:parent.right
        anchors.margins:10;cache:false;fillMode:Image.PreserveAspectFit
        source:visible&&lightCal.revision?"image://lightmeter/preview?"+lightCal.revision:""
        Item{
            width:image.paintedWidth;height:image.paintedHeight;anchors.centerIn:parent
            visible:lightCal.revision>0&&lightCal.config.mode!=="delivery"&&lightCal.shown!=="Preview"
            Repeater{
                model:vp.film?0:2
                Rectangle{
                    required property int index
                    readonly property bool scan:index===0
                    readonly property var rect:vp.draft.length && vp.editingScan===scan?vp.draft:(scan?vp.scanBox:vp.sampleBox)
                    x:rect[0]*parent.width;y:rect[1]*parent.height
                    width:rect[2]*parent.width;height:rect[3]*parent.height
                    color:"transparent";border.color:Theme.canvas;border.width:3
                    Rectangle{anchors.fill:parent;anchors.margins:1;border.color:parent.scan?"#56e6e4":"#ffd55b";color:"transparent"}
                    Rectangle{
                        color:"#ba10151a";x:2;y:2;width:label.implicitWidth+8;height:16
                        Text{id:label;anchors.centerIn:parent;color:parent.parent.scan?"#56e6e4":"#ffd55b";font.pixelSize:10;text:(parent.parent.scan?"SCAN  ":"ROI  ")+Math.round(100*parent.parent.rect[2])+" × "+Math.round(100*parent.parent.rect[3])+"%"}
                    }
                }
            }
            Rectangle{
                id:region
                readonly property var area:vp.draft.length?vp.draft:vp.baseBox
                visible:vp.film&&area.length>0
                x:(area[0]||0)*parent.width;y:(area[1]||0)*parent.height
                width:(area[2]||0)*parent.width;height:(area[3]||0)*parent.height
                color:"transparent";border.color:"#ffbd57";border.width:1
                Rectangle{anchors.fill:parent;anchors.margins:-1;z:-1;color:"transparent";border.color:"#aa151515"}
            }
            Rectangle{
                // Draw an enlarged reticle around the exact source-pixel patch.
                visible:vp.film&&vp.baseBox.length>0&&vp.pixelBox[2]===8&&vp.pixelBox[3]===8
                x:(vp.sampleBox[0]+vp.sampleBox[2]/2)*parent.width-width/2
                y:(vp.sampleBox[1]+vp.sampleBox[3]/2)*parent.height-height/2
                width:Math.max(10,vp.sampleBox[2]*parent.width)
                height:Math.max(10,vp.sampleBox[3]*parent.height)
                color:"transparent";border.color:"#fff";border.width:2
                Rectangle{anchors.fill:parent;anchors.margins:-1;color:"transparent";border.color:"#111"}
            }
            MouseArea{
                id:sampling
                objectName:"filmSamplingSurface"
                anchors.fill:parent;enabled:!vp.locked
                hoverEnabled:vp.film&&vp.dropper
                cursorShape:picker.visible?Qt.BlankCursor:Qt.CrossCursor
                property var original
                property real sx
                property real sy
                property bool moving
                function clamp(v,a,b){ return Math.max(a,Math.min(v,b)) }
                onPressed:function(e){
                    if(vp.film){
                        sx=e.x/width;sy=e.y/height
                        if(vp.dropper)lightCal.pickFilmPoint(sx,sy)
                        return
                    }
                    original=vp.editingScan?vp.scanBox:vp.sampleBox
                    sx=e.x/width;sy=e.y/height
                    moving=!(e.modifiers&Qt.ShiftModifier)&&original[2]<.999&&original[3]<.999&&sx>=original[0]&&sx<=original[0]+original[2]&&sy>=original[1]&&sy<=original[1]+original[3]
                }
                onPositionChanged:function(e){
                    if(!pressed||(vp.film&&vp.dropper))return
                    let lim=vp.film||vp.editingScan?[0,0,1,1]:vp.scanBox
                    let x=clamp(e.x/width,lim[0],lim[0]+lim[2]),y=clamp(e.y/height,lim[1],lim[1]+lim[3])
                    if(moving){
                        vp.draft=[clamp(original[0]+x-sx,lim[0],lim[0]+lim[2]-original[2]),clamp(original[1]+y-sy,lim[1],lim[1]+lim[3]-original[3]),original[2],original[3]]
                    }else{
                        let startX=clamp(sx,lim[0],lim[0]+lim[2]),startY=clamp(sy,lim[1],lim[1]+lim[3])
                        vp.draft=[Math.min(startX,x),Math.min(startY,y),Math.abs(x-startX),Math.abs(y-startY)]
                    }
                }
                onReleased:{if(vp.draft.length)vp.setBox(vp.draft);vp.draft=[]}
                onCanceled:vp.draft=[]
                FilmGlyph {
                    id: picker
                    objectName: "filmDropperCursor"
                    visible: sampling.enabled && sampling.hoverEnabled && sampling.containsMouse
                    pipette: true
                    pointer: true
                    ink: "white"
                    // The tip at (3, 21) stays at the click even near the right edge.
                    x: sampling.mouseX - 3
                    y: sampling.mouseY - 21
                    transform: Scale {
                        origin.x: 3; origin.y: 21
                        xScale: sampling.mouseX > sampling.width - 21 ? -1 : 1
                    }
                }
            }
        }
    }
    Label{
        anchors.centerIn:image;visible:!lightCal.revision
        color:Theme.dim;text:vp.t("选择右侧通道，导入 RAW","Select a slot to add a RAW")
    }
    Label{
        id:hint
        anchors.left:parent.left;anchors.right:parent.right;anchors.bottom:parent.bottom;anchors.margins:9
        horizontalAlignment:Text.AlignHCenter;font.pixelSize:11;wrapMode:Text.Wrap;color:vp.editingScan?"#71cece":Theme.muted
        text:lightCal.busy?vp.t("正在计算选区均值…","Measuring the selection…"):
            lightCal.shown==="Preview"?vp.t("仅可预览 · 未分配","Preview only · not assigned"):
            vp.film&&!vp.locked?(vp.dropper?
                vp.t("在框内点击 · 读取原图 8×8 像素均值","Click inside the box · average of 8×8 source pixels"):
                vp.t("拖框选取未曝光的片基，避开齿孔和影像 · 可再用吸管点取","Draw on clear film, avoiding holes and images · then pick a spot")):
            lightCal.config.mode==="delivery"?vp.t("整组保持光路与拍摄参数不变","Keep optics and capture settings fixed"):
            lightCal.verifying?vp.t("复测使用首组取样框和原增益","Verification uses the original sample and gains"):
            vp.editingScan?vp.t("拖框避开齿孔、片夹和漏光 · 扫描区须包住取样框","Frame the scan area around the sample, excluding film edges and leaks"):
            vp.t("框内拖动 · 框外拖划重选 · 所有原片共用","Drag to move · draw outside to resize · shared across exposures")
    }
}
