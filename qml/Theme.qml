pragma Singleton
import QtQuick

QtObject {
    readonly property real controlRadius: 5
    property string tone: "stone"
    readonly property bool dark: tone === "dark"
    readonly property bool gray: tone === "gray"
    readonly property bool stone: !dark && !gray

    // Charcoal, gray, and the default warm Stone palette.
    function pick(charcoal: color, medium: color, warm: color): color {
        return dark ? charcoal : gray ? medium : warm
    }

    // Separate controls from the neutral surround used to evaluate photographs.
    readonly property color bg:        pick("#191a1c", "#26292c", "#252523")
    readonly property color panel:     pick("#252629", "#33363a", swatchStone)
    readonly property color raised:    pick("#2a2b2e", "#393c41", "#3a3936")
    readonly property color field:     pick("#1b1c1e", "#25282c", "#252523")
    readonly property color surface:   pick("#343639", "#44484d", "#43423e")
    readonly property color hover:     pick("#414447", "#52575b", "#56554f")
    readonly property color line:      pick("#383b3e", "#494e52", "#504e4a")
    readonly property color border:    pick("#505458", "#61676d", "#504e4a")
    readonly property color switchOff: pick("#747c82", "#848c93", "#96938b")
    readonly property color canvas:    pick("#121212", "#212121", "#1c1c1d")

    readonly property color text:  pick("#f1f3f4", "#f6f7fa", "#f5f4ee")
    readonly property color muted: pick("#c0c4c8", "#cdd3da", "#d4d1c9")
    readonly property color dim:   pick("#a1a7ad", "#b1b8c1", "#b2afa6")

    // Swatches preview each palette even when another one is selected.
    readonly property color swatchDark: "#1a1b1d"
    readonly property color swatchGray: "#55595e"
    readonly property color swatchStone: "#333230"
    readonly property color stoneAccent: "#e0e982"
    readonly property color stoneLight: "#ff9f85"

    readonly property color accent: pick("#83ddc6", "#8ae3cc", stoneAccent)
    readonly property color accentHover: stone ? "#eef69d" : "#acf0df"
    readonly property color accentPressed: stone ? "#c4cf69" : "#68ceb4"
    readonly property color accentInk: stone ? "#212218" : "#0b1d1b"
    readonly property color active: pick("#24433f", "#264b45", "#494b32")
    readonly property color activeBorder: pick("#599f8d", "#64afa0", "#adb658")
    readonly property color pressed: stone ? "#53563a" : "#375b56"
    readonly property color focus: stone ? "#f2f9ad" : "#a1f2dc"

    // The two hardware actions keep their own identities in both layouts.
    readonly property color lightSurface: stone ? stoneLight : "#645037"
    readonly property color lightHover: stone ? "#ffb39e" : "#745c3c"
    readonly property color lightPressed: stone ? "#e88a72" : "#503e2b"
    readonly property color lightBorder: stone ? stoneLight : "#c19a60"
    readonly property color lightInk: stone ? "#2f1d17" : "#ffe2a7"
    readonly property color deviceSurface: stone ? field : "#365571"
    readonly property color deviceHover: stone ? active : "#416381"
    readonly property color devicePressed: stone ? pressed : "#29435a"
    readonly property color deviceBorder: stone ? activeBorder : "#79add7"
    readonly property color deviceInk: stone ? accent : "#d2ecff"
    readonly property color frameSurface: stone ? active : lightSurface
    readonly property color frameBorder: stone ? accent : "#ffb44d"
    readonly property color frameInk: stone ? accent : lightInk

    readonly property color warning: "#ffda98"
    readonly property color error: "#ffb8b2"
    readonly property color danger: "#ab3740"
    readonly property color dangerBorder: "#e5787f"
    readonly property color dangerHover: "#ba3c44"
    readonly property color dangerPressed: "#912531"

    readonly property color histogramRed: "#ff8086"
    readonly property color histogramGreen: "#65dca0"
    readonly property color histogramBlue: "#75adff"
    readonly property color histogramLuma: "#e6eaf0"
}
