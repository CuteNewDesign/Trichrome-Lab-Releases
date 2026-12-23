import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Window {
    id: win
    objectName: "aboutWindow"
    width: 640
    height: 560
    minimumWidth: 560
    minimumHeight: 500
    title: t("关于", "About")
    color: Theme.bg
    flags: Qt.Dialog
    Shortcut {
        sequences: [StandardKey.Close]
        enabled: Qt.platform.os === "osx" && win.active
        onActivated: win.close()
    }

    palette.window: Theme.bg
    palette.windowText: Theme.text
    palette.base: Theme.field
    palette.text: Theme.text
    palette.button: Theme.surface
    palette.buttonText: Theme.text
    palette.highlight: Theme.active
    palette.highlightedText: Theme.text

    property bool chineseUi: true
    function t(chinese, english) {
        return chineseUi ? chinese : english
    }

    function openWindow() {
        visible = true
        raise()
        requestActivate()
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 18
            spacing: 12

            Image {
                Layout.preferredWidth: 54
                Layout.preferredHeight: 54
                source: "qrc:/qt/qml/SoftLoafTrichrome/resources/TrichromeLabIconRounded.png"
                fillMode: Image.PreserveAspectFit
                mipmap: true
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                Text {
                    text: "Trichrome Lab"
                    color: Theme.text
                    font.pixelSize: 21
                    font.bold: true
                }
                Text {
                    text: win.t("关于", "About")
                    color: Theme.muted
                    font.pixelSize: 12
                }
            }
        }

        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.line }

        StackLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Item {
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 22
                    spacing: 14

                    Text {
                        text: win.t("关于 Trichrome Lab", "About Trichrome Lab")
                              + " · " + Qt.application.version
                        color: Theme.text
                        font.pixelSize: 18
                        font.bold: true
                    }

                    Text {
                        Layout.fillWidth: true
                        text: win.t(
                            "Trichrome Lab 引用了开源项目 SoftLoaf-Trichrome 的源码。",
                            "Trichrome Lab uses source code from the open-source SoftLoaf-Trichrome project.")
                        color: Theme.text
                        font.pixelSize: 13
                        lineHeight: 1.35
                        wrapMode: Text.WordWrap
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 44
                        radius: 6
                        color: sourceMouse.containsMouse ? Theme.hover : Theme.raised
                        border.color: sourceMouse.containsMouse ? Theme.activeBorder : Theme.border
                        Text {
                            anchors.fill: parent
                            anchors.margins: 12
                            text: "github.com/Flemyng1999/SoftLoaf-Trichrome"
                            color: Theme.accent
                            font.pixelSize: 12
                            elide: Text.ElideMiddle
                            verticalAlignment: Text.AlignVCenter
                        }
                        MouseArea {
                            id: sourceMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: Qt.openUrlExternally(
                                "https://github.com/Flemyng1999/SoftLoaf-Trichrome")
                        }
                    }

                    Text {
                        Layout.fillWidth: true
                        text: win.t(
                            "许可：GNU General Public License v3.0（GPLv3）。便携包包含完整许可证、第三方声明和对应修改源码。",
                            "License: GNU General Public License v3.0 (GPLv3). The portable package includes the license, third-party notices, and corresponding modified source.")
                        color: Theme.muted
                        font.pixelSize: 12
                        wrapMode: Text.WordWrap
                    }

                    Item { Layout.fillHeight: true }
                }
            }
        }
    }
}
