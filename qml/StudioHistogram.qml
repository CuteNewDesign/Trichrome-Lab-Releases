pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: plot
    required property var bins
    required property string title
    required property string description
    readonly property var inks: [Theme.histogramRed, Theme.histogramGreen, Theme.histogramBlue, Theme.histogramLuma]
    spacing: 8
    RowLayout {
        Layout.fillWidth: true
        Label {
            text: plot.title
            color: Theme.text
            font.weight: Font.DemiBold
            font.pixelSize: 13
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            elide: Text.ElideRight
        }
        Repeater {
            model:["R","G","B","Y"]
            Label {
                required property int index
                required property string modelData
                color:plot.inks[index];text:modelData;font.pixelSize:11;font.bold:true
                leftPadding:4
            }
        }
    }
    Rectangle {
        Layout.fillWidth: true
        implicitHeight: Math.max(86, Math.min(130, width*.45))
        Accessible.role: Accessible.Graphic
        Accessible.name: plot.title
        Accessible.description: plot.description
        color:Theme.canvas;radius:6;border.color:Theme.line
        ToolTip.visible: tip.hovered && !!plot.description
        ToolTip.text: plot.description
        HoverHandler {id:tip}
        Canvas {
            id: graph
            anchors.fill:parent;anchors.margins:5
            antialiasing:true
            property var data:plot.bins
            readonly property color gridInk: Theme.line
            onGridInkChanged: requestPaint()
            onDataChanged: requestPaint()
            onVisibleChanged: if(visible)requestPaint()
            onWidthChanged: requestPaint()
            onHeightChanged: requestPaint()
            onPaint:{
                let ctx=getContext("2d")
                ctx.clearRect(0,0,width,height)
                let w=width-2,h=height-3
                if(w<=0||h<=0)return
                ctx.lineWidth=1
                ctx.strokeStyle=gridInk
                ctx.beginPath()
                for(let i=1;i<4;++i){
                    let x=Math.round(i*w/4)+.5, y=Math.round(i*h/4)+.5
                    ctx.moveTo(x,1);ctx.lineTo(x,h+1)
                    ctx.moveTo(1,y);ctx.lineTo(w+1,y)
                }
                ctx.stroke()
                if(!data||data.length!==1024)return
                // A shared log scale keeps fine detail visible next to film perforations.
                let peak=1
                for(let n of data) peak=Math.max(peak,n)
                let scale=h/Math.log(1+peak)
                ctx.lineJoin="round";ctx.lineCap="round"
                for(let pass=0;pass<2;pass++)for(let c=0;c<4;c++){
                    let ink=plot.inks[c],offset=c*256
                    ctx.beginPath()
                    ctx.moveTo(1,h+1)
                    for(let i=0;i<256;i++)ctx.lineTo(1+i*w/255,h+1-scale*Math.log(1+data[offset+i]))
                    ctx.lineTo(w+1,h+1)
                    if(pass===0){
                        let grad=ctx.createLinearGradient(0,0,0,h)
                        grad.addColorStop(0,ink);grad.addColorStop(1,"transparent")
                        ctx.globalAlpha=c===3 ? 0.18:.43
                        ctx.fillStyle=grad;ctx.closePath();ctx.fill()
                    }else{
                        ctx.globalAlpha=c===3 ? 0.9:.86
                        ctx.strokeStyle=ink;ctx.lineWidth=c===3?1.05:1.15;ctx.stroke()
                    }
                }
                ctx.globalAlpha=1
            }
        }
        Rectangle{
            height:1;anchors.left:parent.left;anchors.right:parent.right;anchors.bottom:parent.bottom;anchors.margins:5
            gradient:Gradient{orientation:Gradient.Horizontal
                GradientStop{position:0;color:Theme.field}
                GradientStop{position:1;color:Theme.muted}
            }
        }
    }
}
