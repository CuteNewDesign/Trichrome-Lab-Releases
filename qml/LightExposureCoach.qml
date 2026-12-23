import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: coach
    objectName: "exposureCoach"
    required property var host
    required property var meter
    property bool sampling: false
    color: Theme.panel
    radius: 7
    border.color: drop.containsDrag ? Theme.accent : "transparent"

    readonly property bool compact: height < 560 || width < 480
    readonly property int pad: sampling ? 10 : compact ? 14 : 23
    readonly property string role: host.guideRole
    readonly property bool mix: role === "MIX"
    readonly property bool base: host.cfg.ref === "base"
    readonly property bool locked: meter.verifying || host.guideIndex > 0 || !!host.cfg.lockedTarget
    readonly property var dataMap: host.guideData
    readonly property bool waiting: sampling && !host.sampleReady
    readonly property bool partialSet: base && host.cfg.mono && !sampling && host.count > 0 && !complete
    readonly property bool diagnostic: host.cfg.mono && !base && dataMap.state === "check"
    readonly property bool measured: !!dataMap.state && !waiting
    readonly property bool complete: host.mixSaved || (host.showReport && !!host.report.ok)
    readonly property bool trouble: host.showReport && !host.report.ok
    readonly property var reading: meter.readings[role] || ({})
    readonly property var histogram: mix && reading.balanceHistogram || []
    readonly property bool hasHistogram: !base && histogram.length === 3
    readonly property string anchor: base ? "B" : "G"
    readonly property var levels: host.mixSaved && reading.knobs ? reading.knobs : host.cfg.knobs
    readonly property int lampIndex: ["R","G","B"].indexOf(role)
    readonly property int level: levels[lampIndex] || 0
    readonly property bool lampsSet: mix ? levels.every(v => v > 0) : level > 0
    readonly property var reference: meter.verifying ? meter.referenceCapture :
        (meter.readings[host.guideOrder[0]] || {}).capture || ({})
    readonly property var capture: measured ? reading.capture || ({}) : locked ? reference : ({})
    readonly property bool firstShot: !measured && !locked
    readonly property bool missingAnchor: !mix && locked && !meter.verifying && !meter.readings[host.guideOrder[0]]
    readonly property bool ok: measured && dataMap.state === "ready"
    readonly property bool limited: dataMap.state === "limit"
    readonly property int goal: waiting ? -1 : dataMap.target ?? host.cfg.lockedTarget ?? -1
    readonly property bool centered: !!dataMap.pointTolerance
    readonly property bool finish: host.canFinish && !waiting
    readonly property string importRole: partialSet ? host.guideOrder.find(k => !meter.readings[k]) || role :
        !mix && measured && dataMap.lamp ? dataMap.lamp : role
    readonly property bool aligned: host.report.pointAligned === true
    readonly property var values: {
        if (waiting) return [-1,-1,-1]
        if (dataMap.codes) return dataMap.codes
        const readings = meter.readings
        return ["R","G","B"].map(function(channel,i) {
            const key = mix ? "MIX" : channel
            const data = readings[key] ? meter.exposureGuide(key) : ({})
            return data.codes ? data.codes[i] : -1
        })
    }
    readonly property bool hasLevels: values.some(v => v >= 0)
    readonly property bool preparing: !sampling && !hasLevels && !complete && !trouble && !measured
    readonly property int gap: preparing && !compact ? Math.min(28, Math.round(height / 30)) : compact ? 8 : 12
    readonly property bool last: host.guideIndex + 1 === host.guideOrder.length
    readonly property bool canAdvance: measured && (ok || (!mix && limited)) && !complete && !trouble && !finish &&
                                       (!dataMap.allReady || meter.verifying)
    readonly property string colorName: role === "G" ? t("绿灯", "green") :
        role === "B" ? t("蓝灯", "blue") : role === "R" ? t("红灯", "red") : t("混光", "MIX")
    readonly property string stage: meter.verifying ? t("独立复测", "Verification") :
        mix ? (base ? t("同卷片基", "Film base") : t("空白灯板", "Blank panel")) + "   ·   RGB " + host.cfg.model :
        locked ? t("保持曝光 · 调灯", "Hold exposure · Tune light") :
        t("基准灯 · 记录曝光", "Reference · Record exposure")
    function t(zh,en) { return host.zh ? zh : en }
    function shutter(seconds) {
        if (!seconds) return "—"
        if (seconds < 1 && Math.abs(Math.round(1 / seconds) * seconds - 1) < .01)
            return "1/" + Math.round(1 / seconds) + " s"
        return Number(seconds.toPrecision(3)) + " s"
    }
    function headline() {
        if (complete && meter.phase === "saved") return t("校准记录已保存", "Calibration saved")
        if (waiting) return t("请在预览中选取片基", "Select clear film in the preview")
        if (partialSet) return t("请导入完整的三张原片", "Load all three channels")
        if (complete && !aligned) return t("三路读数仍有偏差", "Channels still differ")
        if (complete) return host.accepted ? t("复测通过，可以保存", "Verified and ready to save") :
            t("首组测量完成", "First measurement complete")
        if (trouble && (!measured || ok)) return t("请检查本组原片", "Check the set")
        if (host.finishWarning) return t("请核对拍摄设置", "Check capture settings")
        if (measured) return t(dataMap.titleZh, dataMap.title)
        if (missingAnchor) return t("请先拍基准灯 " + host.guideOrder[0], "Shoot " + host.guideOrder[0] + " first")
        if (!lampsSet) return t("先填写实际灯值", "Set the light levels first")
        if (mix) return t("三灯齐亮，拍一张 RAW", "Turn on RGB and shoot one RAW")
        return t("只开" + colorName + " " + host.lightLevel(level) + "，拍一张原片", "Shoot with " + colorName + " only at " + host.lightLevel(level))
    }
    function direction() {
        if (partialSet) return t("导齐红、绿、蓝三张原片后，在合成的彩色预览上框选片基。", "Load R, G and B, then select clear film on the color preview.")
        if (host.mixSaved && host.cfg.mono) return t("三色灯值已保存，可在校准首页的「校准记录」中查看。", "Review saved levels in Records on the calibration home screen.")
        if (host.mixSaved) return host.customWbNeeded
            ? t("请在相机中拍摄空白光源，设置自定义白平衡。", "Photograph the blank light panel to set custom white balance.")
            : t("拍摄底片时保持白平衡 5500 K，只用快门调节曝光。", "Keep white balance at 5500 K and adjust only the shutter speed for film.")
        if (waiting) return t("框选同卷透明片基，避开齿孔、边字和画面。可用吸管精确取样。",
                              "Select clear film away from perforations, markings and the image. Use the eyedropper for a precise sample.")
        if (complete) {
            if (meter.phase === "saved") return t("可在校准首页的「校准记录」中查看。", "Open Records on the calibration home screen to review it.")
            if (!aligned) return t("下方显示与目标的差值。点右侧「查看原片」，回到对应通道微调。继续复测会保留这些偏差。", "See the offsets below. Choose Files to fine-tune a channel. Continuing keeps these differences.")
            if (host.accepted) return t("在右侧确认三路实际灯值，填写名称，保存校准记录。", "Confirm the three light levels, name the record and save it on the right.")
            return t("保持当前曝光、灯值和取样位置，在右侧开始独立复测。请重新拍摄，不能复用首组照片。",
                     "Keep the exposure, lights and sample area fixed. Start verification on the right with new photographs.")
        }
        if (trouble && (!measured || ok)) return t("查看右侧结果，点选通道核对原片、曝光和光源。",
            "See the results on the right. Select a channel to check exposure, assignment and sampling.")
        if (measured) {
            if (host.finishWarning) return host.finishWarning
            if (!mix && dataMap.allReady && !finish && !meter.verifying)
                return t("确认三张属于同一组，并核对 R、G、B 对应的文件和灯值。", "Confirm the R, G and B files and light levels belong together.")
            const detail = t(dataMap.detailZh, dataMap.detail)
            if (!mix && last && ok)
                return detail + t("确认三张属于同一组，且文件与拍摄灯色一一对应。", " Confirm the three frames belong together and match their light colors.")
            return detail
        }
        if (missingAnchor) return t("在下方选择基准灯，先拍摄参考原片。", "Choose the reference light below and shoot it first.")
        if (!lampsSet) return t("拍摄用的灯必须大于 0%。核对左侧灯值和灯板实际亮度。", "Use a level above 0% for each required light. Match the levels on the left to the panel.")
        if (meter.verifying) return t("沿用首组相机设置、灯值和机位。按下快门，导入一张新照片。","Keep the original camera settings, levels and framing. Shoot and import a fresh RAW.")
        if (locked) return t("沿用 " + host.guideOrder[0] + " 灯的相机设置，关闭另外两色。曝光不合适时只调本灯。",
            "Match the " + host.guideOrder[0] + " frame settings. Turn off the other lights. Adjust this light only.")
        return base ? t("放入同卷已冲洗的空白片基，导入后选取透明区域。", "Insert developed, clear film from this roll. Select it after import.") :
                      t("拍摄空白光源。若无法自动对焦，请切换到手动对焦（MF）。", "Photograph the blank light panel. If autofocus fails, use manual focus (MF).")
    }
    component Copy: Label {
        Layout.fillWidth: true
        color: Theme.muted
        font.pixelSize: coach.compact ? 12 : 13
        wrapMode: Text.Wrap
        textFormat: Text.PlainText
        lineHeight: 1.12
    }
    component Action: ThemedButton {
        Layout.fillWidth: true
        Layout.minimumWidth: 44
        font.pixelSize: 13
        implicitHeight: coach.compact ? 33 : 39
        leftPadding: 7
        rightPadding: 7
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: coach.pad
        spacing: coach.sampling ? 5 : coach.compact ? 9 : 16
        RowLayout {
            visible: !coach.sampling
            Layout.fillWidth: true
            spacing: 8
            StudioIcon {
                symbol: coach.base ? "film" : "light"
                ink: Theme.stone ? Theme.stoneLight : Theme.accent
            }
            Copy {
                color: Theme.accent
                font.bold: true
                text: (coach.mix ? "" : "0" + (host.guideIndex + 1) + " / 03     ") + coach.stage
            }
            ThemedButton {
                id: tips
                objectName: "coachTips"
                text: checked ? coach.t("收起提示", "Hide tips") : coach.t("拍摄提示", "Shot tips")
                checkable: true
                implicitHeight: 27
                leftPadding: 10
                rightPadding: 10
                font.pixelSize: 12
                onClicked: body.contentItem.contentY = 0
            }
        }
        RowLayout {
            visible: coach.sampling && !coach.waiting
            spacing: 6
            Repeater {
                model: ["R","G","B"]
                Label {
                    required property string modelData
                    required property int index
                    readonly property int code: coach.values[index] ?? -1
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    font.bold: true
                    font.pixelSize: 16
                    color: host.roleColor(modelData)
                    text: modelData + "  " + (code < 0 ? "—" : code)
                }
            }
            Copy {
                Layout.fillWidth: false
                text: coach.t("片基均值", "Film-base means")
            }
        }
        // Before the first reading, keep the instructions, settings and import
        // together. Once results arrive, the action stays pinned below the plot.
        Item { visible: coach.preparing; Layout.fillHeight: true; Layout.preferredHeight: 0 }
        ScrollView {
            id: body
            Layout.fillWidth: true
            Layout.fillHeight: !coach.preparing
            Layout.preferredHeight: coach.preparing ? Math.ceil(contentHeight) : -1
            Layout.minimumHeight: 0
            clip: true
            contentWidth: availableWidth
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            Connections {
                target: coach
                function onRoleChanged() { tips.checked = false; body.contentItem.contentY = 0 }
                function onMeasuredChanged() { tips.checked = false; body.contentItem.contentY = 0 }
                function onSamplingChanged() { tips.checked = false; body.contentItem.contentY = 0 }
                function onCompleteChanged() { body.contentItem.contentY = 0 }
                function onDataMapChanged() { body.contentItem.contentY = 0 }
            }
            Connections {
                target: host
                function onGuideKeyChanged() { tips.checked = false; body.contentItem.contentY = 0 }
            }
            ColumnLayout {
                width: body.availableWidth - (body.contentHeight > body.height + 1 ? 5 : 0)
                spacing: coach.sampling ? 3 : coach.gap
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: coach.sampling ? 3 : 7
                    Copy {
                        objectName: "exposureHeadline"
                        font.pixelSize: coach.sampling ? 16 : coach.compact ? 19 : 24
                        font.bold: true
                        color: (coach.complete ? coach.aligned : coach.ok && !coach.trouble && !host.finishWarning) ? Theme.accent :
                            coach.trouble || coach.measured || !coach.lampsSet ? Theme.warning : Theme.text
                        text: coach.headline()
                    }
                    Copy { text: coach.direction() }
                }
                ColumnLayout {
                    objectName: "coachChecklist"
                    visible: tips.checked && !coach.sampling
                    Layout.fillWidth: true
                    spacing: 7
                    Repeater {
                        model: [
                            [coach.t("曝光","Exposure"), coach.t("固定机位，关闭自动 ISO，避免高光或暗部截断。",
                                "Keep framing fixed. Disable Auto ISO and avoid clipping at either end.")],
                            [coach.t("调灯","Lights"), coach.mix
                                ? coach.t("白平衡固定 5500 K。保持曝光，只按读数调整灯值。", "Use 5500 K WB. Hold exposure and adjust only the lights.")
                                : coach.t("每次只开一盏灯，整组使用相同曝光。", "Use one light at a time with the same exposure for all three.")],
                            [coach.t("取样","Sample"), coach.base
                                ? coach.t("在透明片基上取样，避开齿孔、边字和漏光。", "Sample clear film away from markings, holes and light leaks.")
                                : coach.t("导入后自动读取光源，无需框选。", "Panel readings are automatic. No selection needed.")]
                        ]
                        RowLayout {
                            required property var modelData
                            Layout.fillWidth: true
                            spacing: 12
                            Label {
                                Layout.preferredWidth: host.zh ? 36 : 66
                                Layout.alignment: Qt.AlignTop
                                font.pixelSize: 12
                                color: Theme.accent
                                text: parent.modelData[0]
                            }
                            Copy { text: parent.modelData[1] }
                        }
                    }
                }
                RowLayout {
                    visible: !coach.sampling || !coach.mix
                    spacing: 7
                    Repeater {
                        model: coach.mix ? ["R","G","B"] : host.guideOrder
                        ThemedButton {
                            id: channel
                            required property string modelData
                            readonly property int value: coach.levels[["R","G","B"].indexOf(modelData)]
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            Layout.minimumWidth: 45
                            implicitHeight: coach.sampling ? 26 : coach.compact ? 36 : 46
                            enabled: !host.blocked && !host.mixSaved
                            objectName: "coachChannel_" + modelData
                            ToolTip.text: coach.mix ? coach.t("编辑 " + modelData + " 灯亮度", "Edit " + modelData + " level") :
                                coach.t("查看 " + modelData + " 通道", "View " + modelData + " channel")
                            ToolTip.visible: (hovered || visualFocus) && !coach.complete
                            ToolTip.delay: 350
                            highlighted: !coach.mix && coach.role === modelData
                            baseColor: Theme.field
                            checkedColor: Theme.field
                            checkedBorderColor: host.roleColor(modelData)
                            text: modelData + "   " + host.lightLevel(value) + (!coach.waiting && !coach.mix && meter.readings[modelData] ?
                                (meter.exposureGuide(modelData).state === "ready" ? "   ✓" : "   ·") : "")
                            contentItem: Label {
                                color: host.roleColor(channel.modelData)
                                horizontalAlignment: Text.AlignHCenter
                                verticalAlignment: Text.AlignVCenter
                                text: channel.text
                                font.pixelSize: coach.compact ? 13 : 15
                                font.bold: true
                            }
                            onClicked: coach.mix ? host.focusDial(modelData) : host.selectGuide(modelData)
                        }
                    }
                }
                Rectangle {
                    Layout.fillWidth: true
                    visible: !coach.sampling && (!coach.missingAnchor || coach.measured)
                    implicitHeight: settings.implicitHeight + (coach.compact ? 14 : 18)
                    radius: 6
                    color: Theme.field
                    ColumnLayout {
                        id: settings
                        anchors.centerIn: parent
                        width: parent.width - 26
                        spacing: coach.compact ? 6 : 10
                        Copy {
                            font.pixelSize: 12
                            text: coach.measured ? coach.t("本张曝光  ·  EXIF", "Frame exposure  ·  EXIF") :
                                coach.locked ? coach.t("保持基准曝光  ·  M 档", "Match reference  ·  Manual") :
                                coach.t("建议设置  ·  关闭自动 ISO", "Suggested  ·  Auto ISO off") +
                                    (coach.mix ? coach.t("  ·  白平衡 5500 K", "  ·  WB 5500 K") : "")
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Repeater {
                                model: coach.firstShot
                                    ? [coach.t("M 档", "M mode"), "f/4–f/8", coach.t("最低原生 ISO", "Lowest native ISO")]
                                    : [coach.shutter(coach.capture.exposure_seconds),
                                       "f/" + (coach.capture.f_number ? Number(Number(coach.capture.f_number).toFixed(1)) : "—"),
                                       "ISO " + (coach.capture.iso || "—")]
                                ColumnLayout {
                                    id: setting
                                    required property string modelData
                                    required property int index
                                    Layout.fillWidth: true
                                    Layout.preferredWidth: 1
                                    Layout.alignment: Qt.AlignTop
                                    spacing: 4
                                    Label {
                                        Layout.fillWidth: true
                                        text: setting.modelData
                                        color: setting.index === 0 ? Theme.accent : Theme.text
                                        font.pixelSize: coach.compact ? 16 : 20
                                        font.bold: true
                                        fontSizeMode: Text.HorizontalFit
                                        minimumPixelSize: 12
                                    }
                                    Copy {
                                        visible: coach.firstShot
                                        font.pixelSize: 12
                                        text: setting.index === 0
                                            ? coach.t("手动曝光", "Manual exposure")
                                            : setting.index === 1 ? coach.t("选镜头最佳光圈", "Sharpest aperture")
                                                                  : coach.t("如 64、80 或 100", "e.g. 64, 80 or 100")
                                    }
                                }
                            }
                        }
                        Copy {
                            visible: !coach.firstShot && !coach.capture.exposure_seconds
                            font.pixelSize: 12
                            text: coach.reading.format === "mono_tiff"
                                  ? coach.t("TIFF 无曝光记录，请确认整组拍摄设置一致。", "No TIFF exposure data. Confirm settings match across all three files.")
                                  : coach.t("未读到快门，请核对相机。", "No shutter metadata. Check the camera.")
                        }
                    }
                }
                ColumnLayout {
                    objectName: "coachReadings"
                    visible: !coach.sampling && coach.hasLevels
                    Layout.fillWidth: true
                    spacing: coach.compact ? 5 : 10
                    RowLayout {
                        Copy {
                            text: coach.base ? coach.t("片基均值", "Film-base means") :
                                coach.mix ? coach.t("线性 RAW 主峰", "Linear RAW peaks") :
                                host.cfg.mono ? coach.t("中心区域中位数", "Center median") :
                                coach.t("光源最高值  ·  线性读数", "Panel maxima  ·  Linear")
                            color: Theme.text; font.bold: true
                        }
                        ThemedButton {
                            id: evScale
                            objectName: "balanceEv"
                            visible: coach.hasHistogram
                            checkable: true
                            implicitHeight: 24; leftPadding: 8; rightPadding: 8
                            text: "EV"
                            Accessible.name: coach.t("相对于基准通道的曝光档位", "Stops relative to the reference channel")
                        }
                        Label {
                            text: coach.diagnostic ? coach.t("仅供参考", "For reference") :
                                coach.centered ? coach.t("读数中心  ", "Midpoint  ") + coach.goal :
                                coach.goal > 0 ? coach.anchor + coach.t(" 基准  ", " reference  ") + coach.goal + " / 255" : ""
                            color: Theme.accent
                            font.pixelSize: coach.compact ? 14 : 17
                            font.bold: true
                        }
                    }
                    Rectangle {
                        id: chart
                        visible: coach.hasHistogram
                        Layout.fillWidth: true
                        implicitHeight: coach.compact ? 79 : 116
                        radius: 5
                        color: Theme.field
                        readonly property int upper: coach.hasHistogram ? coach.histogram[0].length - 1 : 255
                        readonly property real zero: coach.hasHistogram ? coach.reading.balancePeaks[coach.base?2:1]*255 : 0
                        readonly property bool stops: evScale.checked && zero > 0
                        readonly property int span: {
                            if (!stops) return 2
                            let extent = Math.abs(Math.log2(coach.goal / zero))
                            for (const peak of coach.reading.balancePeaks)
                                if (peak > 0) extent = Math.max(extent, Math.abs(Math.log2(peak*255/zero)))
                            return Math.max(2, Math.ceil(extent + .05))
                        }
                        function position(code) {
                            if (!stops) return code/upper
                            return code > 0 ? .5 + Math.log2(code/zero)/(2*span) : 0
                        }
                        onStopsChanged: curves.requestPaint()
                        onSpanChanged: curves.requestPaint()
                        onZeroChanged: curves.requestPaint()
                        Canvas {
                            id: curves
                            objectName: "balanceCurves"
                            anchors.fill: parent
                            anchors.margins: 9
                            anchors.bottomMargin: 23
                            property var series: coach.histogram
                            property int targetCode: coach.goal
                            property color grid: Theme.line
                            onSeriesChanged: requestPaint()
                            onTargetCodeChanged: requestPaint()
                            onGridChanged: requestPaint()
                            onVisibleChanged: if (visible) requestPaint()
                            onPaint: {
                                const ctx = getContext("2d")
                                ctx.reset()
                                if (!coach.hasHistogram) return
                                ctx.strokeStyle = grid
                                ctx.lineWidth = 1
                                ctx.beginPath()
                                const divisions = chart.stops ? 2*chart.span : 8
                                for (let i=0;i<=divisions;++i) {
                                    const x = Math.round(width*i/divisions)+.5
                                    ctx.moveTo(x,0); ctx.lineTo(x,height)
                                }
                                for (let i=1;i<=3;++i) {
                                    const y = Math.round(height*i/3)-.5
                                    ctx.moveTo(0,y); ctx.lineTo(width,y)
                                }
                                ctx.stroke()
                                // Different Bayer sample counts per color. Scale
                                // heights independently, share one horizontal scale.
                                for (let c=2;c>=0;--c) {
                                    const bins = series[c].slice()
                                    let high = 0
                                    for (let b=0;b<bins.length;++b) high = Math.max(high,bins[b])
                                    if (!high) continue
                                    ctx.strokeStyle = host.roleColor("RGB"[c])
                                    ctx.lineWidth = 1.75
                                    ctx.beginPath()
                                    for (let b=0;b<bins.length;++b) {
                                        const x = chart.position(b)*width
                                        const y = height-1-(height-3)*bins[b]/high
                                        if (!b) ctx.moveTo(x,y)
                                        else ctx.lineTo(x,y)
                                    }
                                    ctx.stroke()
                                }
                                const x = width * chart.position(targetCode)
                                ctx.strokeStyle = "#edeeee"
                                ctx.lineWidth = 1.4
                                ctx.beginPath(); ctx.moveTo(x,0); ctx.lineTo(x,height); ctx.stroke()
                            }
                        }
                        Repeater {
                            model: 5
                            Label {
                                required property int index
                                anchors.bottom: parent.bottom; anchors.bottomMargin: 4
                                x: Math.max(4, Math.min(chart.width-width-4,curves.x+curves.width*index/4-width/2))
                                color: Theme.muted; font.pixelSize: 10
                                text: !chart.stops ? Math.round(chart.upper*index/4) :
                                    index === 2 ? coach.anchor+" 0 EV" : (index>2?"+":"") + (index-2)*chart.span/2
                            }
                        }
                    }
                    Repeater {
                        model: ["R","G","B"]
                        RowLayout {
                            id: line
                            required property string modelData
                            required property int index
                            readonly property int code: coach.hasHistogram ? Math.round(coach.reading.balancePeaks[index]*255) : coach.values[index] ?? -1
                            readonly property int diff: code - coach.goal
                            Layout.fillWidth: true
                            spacing: 10
                            Label { Layout.preferredWidth: 15; color: host.roleColor(line.modelData); font.bold: true; text: line.modelData }
                            Rectangle {
                                Layout.fillWidth: true; implicitHeight: 9; radius: 2; color: Theme.field
                                Rectangle {
                                    width: parent.width * Math.max(line.code, 0) / chart.upper
                                    height: parent.height; radius: 2; color: host.roleColor(line.modelData)
                                }
                                Rectangle {
                                    visible: coach.goal >= 0 && !coach.diagnostic
                                    x: Math.round(parent.width * coach.goal / chart.upper) - 1; width: 3; height: 17; y: -4
                                    color: "#ffffff"
                                }
                            }
                            Label {
                                Layout.preferredWidth: 36; horizontalAlignment: Text.AlignRight; font.pixelSize: 16; font.bold: true
                                text: line.code < 0 ? "—" : line.code
                                color: line.code < 0 ? Theme.dim : Theme.text
                            }
                            Label {
                                Layout.preferredWidth: 58; horizontalAlignment: Text.AlignRight; font.pixelSize: 12
                                color: line.code < 0 || coach.goal < 0 ? Theme.dim : coach.ok && Math.abs(line.diff) <= 2 ? Theme.accent : Theme.warning
                                text: line.code < 0 ? coach.t("待拍", "Pending") : coach.goal < 0 ? "—" : line.diff === 0 ? (coach.ok ? coach.t("对齐", "On target") : "0") :
                                    (line.diff > 0 ? "+" : "−") + Math.abs(line.diff)
                            }
                        }
                    }
                    Copy {
                        visible: !host.mixSaved
                        font.pixelSize: 12
                        text: chart.stops ? coach.t("横轴以本张 " + coach.anchor + " 主峰为 0 EV。下方显示线性读数与参考点的差值。",
                                                   "0 EV is this frame’s " + coach.anchor + " peak. Offsets below are linear.") :
                              coach.hasHistogram ? (coach.reading.balanceAsShot ?
                              coach.t("已计入拍摄白平衡。白线为三路中心，保持曝光、只调灯值。", "Includes as-shot WB. White marks the midpoint. Hold exposure and adjust lights.") :
                              coach.t("未读到拍摄白平衡，使用传感器原始主峰。", "No as-shot WB. Showing sensor peaks.")) :
                              coach.diagnostic ? coach.t("此时不要根据读数调灯，请先按上方提示检查原片。", "Check the frames before changing the lights.") :
                              coach.t("保持曝光不变，按上方提示调整灯值。", "Keep exposure fixed and adjust the lights as shown.")
                    }
                }
            }
        }
        ColumnLayout {
            enabled: !host.blocked
            Layout.fillWidth: true
            spacing: 8
            visible: !coach.complete
            Action {
                visible: !coach.mix && host.linkedAir && coach.lampsSet && !coach.canAdvance && !coach.missingAnchor &&
                    !coach.dataMap.allReady && coach.importRole === coach.role
                enabled: host.canLight && !host.lightsMatch
                text: host.lightsMatch ? coach.t("AIR 当前灯光与本步一致", "AIR matches this step") :
                    coach.t("AIR 仅点亮 " + coach.role + " 灯  ·  " + host.lightLevel(coach.level), "AIR  ·  Turn on " + coach.role + " only at " + host.lightLevel(coach.level))
                highlighted: true
                onClicked: host.lightOne()
            }
            Copy {
                visible: host.linkedAir && coach.mix && !!host.offChannels
                color: Theme.warning
                text: coach.t("AIR 有通道关闭。请先在左侧应用三路灯值。", "Some AIR channels are off. Apply the RGB levels before shooting.")
            }
            TextField {
                objectName: "calibrationName"
                Layout.fillWidth: true
                implicitHeight: 32
                visible: coach.finish
                maximumLength: 40
                text: host.recordName
                onTextEdited: host.recordName = text
                placeholderText: coach.t("校准名称（可选，如：反转片、负片、Gold 200）", "Name (optional, e.g. Slide film, Gold 200)")
                placeholderTextColor: Theme.dim
                color: Theme.text
                font.pixelSize: 13
                background: ControlSurface { outline: parent.activeFocus ? Theme.accent : Theme.border }
                onAccepted: if (coach.finish) host.guideNext()
            }
            RowLayout {
                spacing: 8
                Action {
                    objectName: "coachImport"
                    text: coach.finish ? coach.t("完成校准并保存", "Finish & save") :
                        (meter.readings[coach.importRole] ? coach.t("重新导入 ", "Retake ") : coach.t("导入 ", "Import ")) +
                        coach.importRole + (host.cfg.mono ? " RAW / TIFF…" : " RAW…")
                    primary: !coach.finish && !coach.canAdvance && !meter.folder
                    baseColor: coach.finish ? (Theme.stone ? Theme.lightSurface : "#ffab52") : Theme.surface
                    foregroundColor: coach.finish ? (Theme.stone ? Theme.lightInk : "#271a0c") : Theme.text
                    hoverColor: coach.finish ? (Theme.stone ? Theme.lightHover : "#ffbd75") : Theme.hover
                    pressedColor: coach.finish ? (Theme.stone ? Theme.lightPressed : "#ee963c") : Theme.pressed
                    outlineColor: coach.finish ? baseColor : Theme.border
                    font.bold: coach.finish || primary
                    onClicked: coach.finish ? host.guideNext() : host.pick(coach.importRole)
                }
                Action {
                    visible: !coach.mix && !coach.finish && !coach.waiting && !meter.verifying && (host.cfg.lockedTarget > 0 || !!coach.dataMap.canLock) && host.guideIndex === 0
                    text: host.cfg.lockedTarget ? coach.t("重设基准", "Reset reference") :
                        coach.t("采用实测 ", "Lock ") + coach.anchor + " " + (coach.dataMap.anchorCode || "")
                    onClicked: host.cfg.lockedTarget ? meter.unlockReference() : meter.lockReference()
                }
                Action {
                    objectName: "coachNext"
                    visible: !coach.mix && coach.canAdvance
                    enabled: host.validDials
                    text: coach.limited ? coach.t("保留偏差并继续", "Keep offset & continue") :
                        coach.last ? (meter.verifying ? coach.t("确认并复测", "Verify set") : coach.t("确认并测量", "Confirm & measure")) :
                        coach.t("锁定并继续  ·  ", "Lock & continue  ·  ") + (host.guideOrder[host.guideIndex+1] || "")
                    primary: true
                    onClicked: host.guideNext()
                }
            }
        }
        Item { visible: coach.preparing; Layout.fillHeight: true; Layout.preferredHeight: 0 }
    }
    DropArea {
        id: drop
        anchors.fill: parent
        enabled: !host.blocked && !coach.complete
        onDropped: function(event) {
            if (event.urls.length === 1 && !host.completionVisible)
                host.assign(coach.importRole,event.urls[0].toString())
        }
    }
}
