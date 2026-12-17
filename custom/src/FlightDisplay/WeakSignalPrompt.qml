import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts

import QGroundControl.ScreenTools

Controls.Popup {
    id: root
    objectName: "weakSignalPrompt"
    required property var manager
    required property bool flightViewVisible
    readonly property Item viewport: Controls.Overlay.overlay
    // Keep the prompt clear of the centre of short landscape video views.
    readonly property real unit: Math.min(ScreenTools.defaultFontPixelHeight,
                                          viewport ? Math.max(18, viewport.height / 20) : ScreenTools.defaultFontPixelHeight)
    readonly property real promptFontSize: ScreenTools.defaultFontPointSize * unit / ScreenTools.defaultFontPixelHeight
    width: Math.min(unit * 14, viewport ? viewport.width * (viewport.width > viewport.height ? 0.33 : 0.6) : unit * 14)
    x: -width - Math.round(unit * 0.4)
    y: 0
    margins: 4
    padding: unit * 0.65
    modal: false
    focus: false
    dim: false
    z: 130
    closePolicy: Controls.Popup.NoAutoClose
    visible: !!parent && flightViewVisible && !!manager && manager.weakSignalPromptVisible
    enter: null
    exit: null
    background: Rectangle {
        radius: root.unit * 0.7
        color: "#f8fafc"
        border.color: "#dce4e9"
    }

    component Choice: Controls.Button {
        id: choice
        required property bool confirm
        Layout.fillWidth: true
        Layout.preferredWidth: 1
        implicitHeight: Math.max(root.unit * 1.85, ScreenTools.isMobile ? ScreenTools.minTouchPixels * 0.8 : 0)
        onClicked: root.manager.respondToWeakSignal(confirm)
        background: Rectangle {
            radius: root.unit * 0.38
            color: choice.confirm ? (choice.down ? "#0d4873" : "#175e8c")
                                  : (choice.down ? "#cbd7df" : "#e5ebf0")
            border.width: choice.visualFocus ? 2 : 0
            border.color: "#619fc6"
        }
        contentItem: Text {
            text: choice.text
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            font.family: ScreenTools.normalFontFamily
            font.pointSize: root.promptFontSize
            font.weight: Font.DemiBold
            color: choice.confirm ? "#ffffff" : "#23384a"
        }
    }

    contentItem: ColumnLayout {
        spacing: root.unit * 0.6
        Keys.onEscapePressed: root.manager.respondToWeakSignal(false)
        Text {
            objectName: "weakSignalMessage"
            Layout.fillWidth: true
            text: qsTr("The current link signal is weak. Switch to 4G?")
            wrapMode: Text.Wrap
            horizontalAlignment: Text.AlignHCenter
            font.family: ScreenTools.normalFontFamily
            font.pointSize: root.promptFontSize
            font.weight: Font.DemiBold
            lineHeight: 1.15
            color: "#1e303e"
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: root.unit * 0.55
            Choice { objectName: "cancelWeakSignal"; confirm: false; text: qsTr("Cancel") }
            Choice { objectName: "confirmWeakSignal"; confirm: true; text: qsTr("Confirm") }
        }
    }
}
