import QtQuick
import QtQuick.Controls

Rectangle {
    id: view
    required property var controller
    required property bool chinese
    required property bool overlay
    required property bool compare
    color: Theme.canvas; border.color: Theme.border; radius: 6; clip: true
    property real zoom: 1
    property real offsetX: 0
    property real offsetY: 0
    property real split: .5
    property int selected: -1
    readonly property bool loaded: controller.previewDataUrl.length > 0
    readonly property bool wiping: compare && controller.solved && loaded
    readonly property var corners: controller.cornerPoints
    readonly property var labels: controller.cornerLabels
    readonly property var patches: controller.patchOverlay
    readonly property var grid: controller.gridLines
    readonly property real ratio: Math.max(1,controller.imageWidth) / Math.max(1,controller.imageHeight)
    readonly property real fitWidth: Math.max(1,Math.min(width-20,(height-20)*ratio))
    readonly property real iw: fitWidth * zoom
    readonly property real ih: iw / ratio
    readonly property real ix: (width-iw)/2 + offsetX
    readonly property real iy: (height-ih)/2 + offsetY
    readonly property real edgeL: Math.max(0,ix)
    readonly property real edgeR: Math.min(width,ix+iw)
    readonly property real divider: edgeL+(edgeR-edgeL)*split
    function clamp(x,a,b) { return Math.min(b,Math.max(a,x)) }
    function px(p) { return ix+p.x*iw }
    function py(p) { return iy+p.y*ih }
    function pan(x,y) {
        const mx=Math.max(0,(iw-width)/2+10), my=Math.max(0,(ih-height)/2+10)
        offsetX=clamp(x,-mx,mx); offsetY=clamp(y,-my,my)
    }
    function fit() { zoom=1; offsetX=0; offsetY=0 }
    function scaleAt(x,y,factor) {
        if (!loaded) return
        const u=(x-ix)/iw, v=(y-iy)/ih
        zoom=clamp(zoom*factor,1,24)
        pan(x-width/2+(.5-u)*iw,y-height/2+(.5-v)*ih)
    }
    function hit(x,y) {
        if(wiping) return -1
        let best=21, which=-1
        for(let i=0;i<corners.length;++i) {
            const d=Math.hypot(x-px(corners[i]),y-py(corners[i]))
            if(d<best) {best=d;which=i}
        }
        return which
    }
    function moveCorner(i,x,y) {
        if(i<0 || i>=corners.length) return
        const points=[corners[0],corners[1],corners[2],corners[3]]
        points[i]=Qt.point(clamp(x,0,1),clamp(y,0,1))
        // Keep the interactive projective grid convex, even during quick drags.
        for(let n=0;n<4;n++) {
            const a=points[n], b=points[(n+1)%4], c=points[(n+2)%4]
            if((b.x-a.x)*(c.y-b.y)-(b.y-a.y)*(c.x-b.x)<0.000001) return
        }
        controller.setCorner(i,points[i].x,points[i].y)
        if(!detailTimer.running) detailTimer.start()
    }
    function resetView() { fit(); selected=-1; split=.5; loupe.source="" }
    onWidthChanged: pan(offsetX,offsetY)
    onHeightChanged: pan(offsetX,offsetY)
    onWipingChanged: { selected=-1; split=.5 }
    Connections {
        target: view.controller
        function onChannelsChanged() { view.resetView() }
    }
    Keys.onPressed: function(event) {
        if (event.key===Qt.Key_Escape) {selected=-1;event.accepted=true;return}
        if(selected<0 || selected>=corners.length || wiping) return
        const dx=event.key===Qt.Key_Left?-1:event.key===Qt.Key_Right?1:0
        const dy=event.key===Qt.Key_Up?-1:event.key===Qt.Key_Down?1:0
        if(!dx&&!dy) return
        const step=(event.modifiers & Qt.ShiftModifier)?10:1
        const p=corners[selected]
        moveCorner(selected,p.x+step*dx/controller.imageWidth,p.y+step*dy/controller.imageHeight)
        event.accepted=true
    }

    Image {
        x: view.ix; y: view.iy; width: view.iw; height: view.ih
        source: view.wiping ? view.controller.afterPreviewDataUrl : view.controller.previewDataUrl
        cache: false; smooth: true
    }
    Item {
        visible: view.wiping
        width: view.divider; height: parent.height; clip: true
        Image {
            x: view.ix; y: view.iy; width: view.iw; height: view.ih
            source: view.wiping ? view.controller.beforePreviewDataUrl : ""
            cache: false; smooth: true
        }
    }
    Label {
        visible: !view.loaded
        anchors.centerIn: parent; color: Theme.muted
        text: view.controller.inputKind!=="tri" ? (view.chinese?"载入一张色卡 RAW":"Load one chart RAW") : view.chinese ? "载入 R、G、B 三张色卡照片" : "Load the R, G and B chart images"
    }
    // Draw only at viewport resolution. Grid is perspective projected; gold
    // squares are the exact axis-aligned pixel windows used by the sampler.
    Canvas {
        id: guide
        anchors.fill: parent
        visible: view.loaded && !view.wiping && view.corners.length===4
        onVisibleChanged: requestPaint()
        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()
        Connections {
            target: view
            function onIxChanged(){ guide.requestPaint() }
            function onIyChanged(){ guide.requestPaint() }
            function onIwChanged(){ guide.requestPaint() }
            function onIhChanged(){ guide.requestPaint() }
            function onGridChanged(){ guide.requestPaint() }
            function onPatchesChanged(){ guide.requestPaint() }
            function onCornersChanged(){ guide.requestPaint() }
            function onSelectedChanged(){ guide.requestPaint() }
            function onOverlayChanged(){ guide.requestPaint() }
        }
        onPaint: {
            const ctx=getContext("2d")
            ctx.reset(); ctx.clearRect(0,0,width,height)
            if(!visible || view.corners.length!==4) return
            const pts=view.corners
            function stroke(color,w) {ctx.lineWidth=w;ctx.strokeStyle=color;ctx.stroke()}
            function outline(color,w) {stroke("rgba(0,0,0,0.86)",w+2.5);stroke(color,w)}
            function tag(s,x,y,ink) {
                ctx.font=Qt.platform.os==="windows" ? 'bold 11px "' + Qt.application.font.family + '"' : "bold 11px sans-serif"
                ctx.textAlign="center";ctx.textBaseline="middle"
                const w=ctx.measureText(s).width+8
                ctx.fillStyle="rgba(10,15,19,0.87)";ctx.fillRect(x-w/2,y-8,w,16)
                ctx.fillStyle=ink;ctx.fillText(s,x,y)
            }
            if(view.overlay) {
                const lines=view.grid
                ctx.beginPath()
                for(let i=0;i+1<lines.length;i+=2) {
                    ctx.moveTo(view.px(lines[i]),view.py(lines[i]))
                    ctx.lineTo(view.px(lines[i+1]),view.py(lines[i+1]))
                }
                outline("rgba(123,237,255,0.83)",1.1)
                ctx.beginPath()
                for(let j=0;j<4;j++) {
                    const x=view.px(pts[j]),y=view.py(pts[j])
                    if(j===0) ctx.moveTo(x,y); else ctx.lineTo(x,y)
                }
                ctx.closePath();outline("#54ecff",2)
                const boxes=view.patches
                for(let k=0;k<boxes.length;++k) {
                    const p=boxes[k], x=view.px(p),y=view.py(p), side=p.sizeN*view.iw
                    if(x+side<0 || y+side<0 || x-side>width || y-side>height) continue
                    ctx.beginPath();ctx.rect(x-side/2,y-side/2,side,side)
                    outline("#ffdf50",1.8)
                    if(view.iw/view.controller.chartCols>52) {
                        tag(p.name,x,y-side/2-11,"#fff4bb")
                        ctx.fillStyle=p.color; ctx.fillRect(x+15,y-side/2-15,8,8)
                        ctx.strokeStyle="white";ctx.lineWidth=1;ctx.strokeRect(x+15,y-side/2-15,8,8)
                    }
                }
            }
            for(let i=0;i<4;++i) {
                const x=view.px(pts[i]),y=view.py(pts[i])
                const ink=i===view.selected?"#ffe06a":"#ffffff"
                ctx.beginPath();ctx.arc(x,y,10,0,Math.PI*2);outline(ink,2)
                ctx.beginPath();ctx.moveTo(x-15,y);ctx.lineTo(x-3,y)
                ctx.moveTo(x+3,y);ctx.lineTo(x+15,y);ctx.moveTo(x,y-15);ctx.lineTo(x,y-3)
                ctx.moveTo(x,y+3);ctx.lineTo(x,y+15);outline(ink,1.4)
                if(x>=0&&x<=width&&y>=0&&y<=height)
                    tag((i+1)+"  "+(view.labels[i]?.name || ""),view.clamp(x,26,width-26),
                        view.clamp(y+(i<2?-27:27),9,height-9),ink)
            }
        }
    }
    Item {
        visible: view.wiping
        x: view.edgeL; y: Math.max(0,view.iy)
        width: view.edgeR-x; height: Math.min(view.height,view.iy+view.ih)-y
        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom; anchors.bottomMargin: 10
            visible: parent.width > implicitWidth + 20
            implicitWidth: gainText.implicitWidth + 20; implicitHeight: 26
            color: "#d5222427"; radius: 5
            Text {
                id: gainText
                anchors.centerIn: parent
                color: "white"; font.pixelSize: 12
                text: (view.chinese?"固定增益   ":"Fixed gains   ") + ["R","G","B"].map(
                    (role,i) => role+" ×"+Number(view.controller.previewGains[i]).toFixed(2)).join("    ")
            }
        }
        Rectangle { x: view.divider-parent.x-1; width: 2; height: parent.height; color: "white" }
        Rectangle {
            x: view.divider-parent.x-17; y: (parent.height-34)/2
            width: 34; height: 34; radius: 17; color: "#dd24272a"; border.color: "white"
            Text { anchors.centerIn: parent; text: "↔"; color: "white"; font.pixelSize: 21 }
        }
        Label { x: 10; y: 9; visible: view.divider-view.edgeL>implicitWidth+18
            text: view.chinese?"未校准":"Uncalibrated"; color:"white"; style: Text.Outline; styleColor: "black" }
        Label { anchors.right: parent.right; anchors.rightMargin: 10; y: 9
            visible: view.edgeR-view.divider>implicitWidth+18
            text: view.controller.flatMode==="measured_film" ? (view.chinese?"实拍平场 + CCM":"Flat + CCM") : (view.chinese?"已校准 · CCM":"CCM applied"); color:"white"; style: Text.Outline; styleColor:"black" }
    }

    Timer {
        id: detailTimer; interval: 16
        onTriggered: if(view.selected>=0) loupe.source=view.controller.cornerDetail(view.selected)
    }
    Rectangle {
        visible: view.selected>=0 && view.selected<view.corners.length && !view.wiping && view.activeFocus && loupe.status===Image.Ready
        x: view.selected>=0 && view.selected<view.corners.length && view.px(view.corners[view.selected])>view.width/2 ? 12 : view.width-width-12
        y: 12; width: 168; height: 168; color: Theme.canvas; radius: 5; border.color: "#ffe06a"
        Image { id: loupe; anchors.centerIn: parent; width:162; height:162; smooth:false; cache:false }
        Repeater {
            model: 4
            Rectangle {
                required property int index
                width: index<2?24:3; height: index<2?3:24
                x: 84-width/2+(index===0?-16:index===1?16:0)
                y: 84-height/2+(index===2?-16:index===3?16:0)
                color: "#ffeb58"; border.color:"black"
            }
        }
    }
    MouseArea {
        id: dragSurface
        anchors.fill: parent; enabled: view.loaded; hoverEnabled: true
        property int corner: -1
        property bool wipeDrag: false
        property real startX
        property real startY
        property real baseX
        property real baseY
        cursorShape: corner>=0 || view.hit(mouseX,mouseY)>=0 ? Qt.CrossCursor
            : wipeDrag || (view.wiping && (view.zoom===1 || Math.abs(mouseX-view.divider)<20)) ? Qt.SizeHorCursor
            : view.zoom>1 ? (pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor) : Qt.ArrowCursor
        function slide(mx) { view.split=view.clamp((mx-view.edgeL)/Math.max(1,view.edgeR-view.edgeL),0,1) }
        onPressed: function(mouse) {
            view.forceActiveFocus()
            startX=mouse.x;startY=mouse.y
            corner=view.hit(mouse.x,mouse.y);view.selected=corner
            wipeDrag=view.wiping && (view.zoom===1 || Math.abs(mouse.x-view.divider)<20)
            if(corner>=0) {
                baseX=view.corners[corner].x; baseY=view.corners[corner].y
                loupe.source=view.controller.cornerDetail(corner)
            } else if(wipeDrag) slide(mouse.x)
            else {baseX=view.offsetX;baseY=view.offsetY}
        }
        onPositionChanged: function(mouse) {
            if(!pressed) return
            if(corner>=0) view.moveCorner(corner,baseX+(mouse.x-startX)/view.iw,baseY+(mouse.y-startY)/view.ih)
            else if(wipeDrag) slide(mouse.x)
            else view.pan(baseX+mouse.x-startX,baseY+mouse.y-startY)
        }
        onReleased: {corner=-1;wipeDrag=false}
        onCanceled: {corner=-1;wipeDrag=false}
        onDoubleClicked: function(mouse) { if(view.wiping) view.split=.5; else if(corner<0) view.fit() }
        onWheel: function(wheel) {
            const delta=Qt.platform.os==="osx" ? (wheel.pixelDelta.y||wheel.angleDelta.y) : (wheel.angleDelta.y||wheel.pixelDelta.y)
            if(!pressed && delta) view.scaleAt(wheel.x,wheel.y,Math.pow(1.2,delta/120))
            wheel.accepted=true
        }
    }
    PinchHandler {
        target: null
        enabled: Qt.platform.os === "osx" && view.loaded && !dragSurface.pressed
        onScaleChanged: function(delta) { view.scaleAt(centroid.position.x,centroid.position.y,delta) }
    }
}
