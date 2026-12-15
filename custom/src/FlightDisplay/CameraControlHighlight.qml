import QtQuick
import QtQuick.Templates as T
import QGroundControl.ScreenTools

// Keep the selection and its foreground in sync, including during a press.
Rectangle {
    required property T.AbstractButton control
    property bool selected: control.checked
    property bool muted: !control.enabled
    property color restColor: "transparent"
    property color hoverColor: "#66ffffff"
    readonly property color selectedInk: muted ? "#657480" : "#14232e"
    readonly property int outlineWidth: Math.max(2, Math.round(ScreenTools.defaultFontPixelHeight * 0.09))

    radius: ScreenTools.defaultFontPixelHeight * 0.44
    color: control.down ? (muted ? "#e6eaed" : "#cbd2d7")
         : selected ? (muted ? "#edf0f2" : "#dfe3e6")
         : control.hovered && !muted ? hoverColor : restColor
    border.color: control.visualFocus ? "#14232e" : muted ? "#cbd3d9" : "#aeb7be"
    border.width: selected ? outlineWidth + (control.visualFocus ? 1 : 0) : control.visualFocus ? 1 : 0
    Behavior on color { ColorAnimation { duration: 90 } }
}
