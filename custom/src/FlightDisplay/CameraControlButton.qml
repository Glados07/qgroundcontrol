/****************************************************************************
 * Icon-first flight control; text remains available to assistive technology
 * and in a tooltip. Camera settings use their own labelled field controls.
 ****************************************************************************/
import QtQuick
import QtQuick.Window
import QtQuick.Controls as QtControls
import QGroundControl.ScreenTools

QtControls.Button {
    id: root
    property string iconName: "camera"
    property bool recording: false
    property bool muted: false
    property string caption: ""
    property color iconColor: recording ? "#c73d4d" : "#152733"
    readonly property bool mutedAppearance: !enabled || (muted && !recording)
    readonly property color foreground: checked ? highlight.selectedInk
                                       : mutedAppearance ? "#8795a3" : down ? "#152733"
                                       : recording ? iconColor : hovered ? "#44545f" : iconColor
    implicitWidth: Math.max(ScreenTools.defaultFontPixelHeight * 2.25,
                             ScreenTools.isMobile ? ScreenTools.minTouchPixels : 0)
    implicitHeight: implicitWidth
    padding: 0
    hoverEnabled: true
    Accessible.name: text
    CameraControlToolTip {
        visible: root.visible && root.hovered && !root.down
        delay: 450
        text: root.text
        width: Math.min(implicitWidth, ScreenTools.defaultFontPixelWidth * 36,
                        root.Window.window ? root.Window.window.width - 24 : 400)
    }
    background: CameraControlHighlight {
        id: highlight
        control: root
        muted: root.mutedAppearance
    }
    contentItem: Item {
        scale: root.down ? 0.94 : 1
        Behavior on scale { NumberAnimation { duration: 90 } }
        CameraControlIcon {
            id: pictogram
            anchors.horizontalCenter: parent.horizontalCenter
            y: Math.round((parent.height - height - (captionLabel.visible ? captionLabel.height + captionLabel.gap : 0)) / 2)
            width: Math.round(ScreenTools.defaultFontPixelHeight * (root.caption.length ? 1.12 : 1.2))
            height: width
            kind: root.iconName
            color: root.foreground
        }
        Text {
            id: captionLabel
            readonly property real gap: Math.round(ScreenTools.defaultFontPixelHeight * 0.1)
            visible: root.caption.length > 0
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.top: pictogram.bottom
            anchors.topMargin: gap
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            text: root.caption
            font.family: ScreenTools.normalFontFamily
            font.pixelSize: Math.round(ScreenTools.defaultFontPixelHeight * 0.62)
            fontSizeMode: Text.HorizontalFit
            minimumPixelSize: Math.max(8, Math.floor(font.pixelSize * 0.72))
            font.weight: Font.DemiBold
            color: root.checked ? highlight.selectedInk : root.mutedAppearance ? "#8795a3"
                   : root.down ? "#152733" : "#3d5262"
        }
    }
}
