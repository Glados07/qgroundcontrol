/****************************************************************************
 * Compact Rouke flight-view rail using confirmed payload state.
 ****************************************************************************/
import QtQuick
import QtQuick.Layouts
import QtQuick.Window
import QGroundControl
import QGroundControl.Controls
import QGroundControl.ScreenTools

Rectangle {
    id: root
    property var manager: QGroundControl.corePlugin ? QGroundControl.corePlugin.roukeControlManager : null
    // The flight-view host supplies the visible primary rail, including its selector.
    property Item settingsAnchorItem: root
    property Item settingsBoundsItem
    property bool showConnectionStatus: true
    readonly property bool available: Boolean(manager && manager.enabled)
    readonly property bool canControl: Boolean(online && manager.controlAvailable
                                               && !manager.pending && !photoCaptureModePending)
    readonly property bool canSaveLocally: Boolean(online && manager.localMediaStorageEnabled)
    readonly property bool online: Boolean(available && manager.sdkResponding)
    readonly property int focusMode: manager ? manager.focusMode : 4
    readonly property bool photoCaptureModePending: Boolean(manager && manager.photoCaptureModePending)
    readonly property int confirmedPhotoCaptureMode: {
        if (!online || photoCaptureModePending || !manager.cameraParameters) return -1
        if (manager.pending && (manager.pendingParameter === "photoMode"
                                || manager.pendingParameter === "triggerPhoto")) return -1
        const verification = manager.cameraParameterVerification || {}
        for (const key of ["photoMode", "triggerPhoto"]) {
            const state = verification[key]
            if (state === "applying" || state === "verifying"
                    || state === "unverified" || state === "mismatch") return -1
        }
        const parameters = manager.cameraParameters
        if (parameters.photoMode === 1 && parameters.triggerPhoto === 1) return 1
        if (parameters.photoMode === 0 && parameters.triggerPhoto === 0) return 0
        return -1
    }
    readonly property real recordingActionSize: Math.max(ScreenTools.defaultFontPixelHeight * 2.35,
                                                        ScreenTools.isMobile ? ScreenTools.minTouchPixels : 0)
    readonly property bool recordingSessionActive: Boolean(manager && manager.recordingSessionActive)
    readonly property bool recordingSessionCapturing: Boolean(manager && manager.recordingSessionCapturing)
    readonly property bool recordingSessionPending: Boolean(manager
                                                              && (manager.cameraRecordingPending
                                                                  || manager.localRecordingPending))
    readonly property bool recordingSessionFailed: recordingSessionActive
                                                   && !recordingSessionCapturing
                                                   && !recordingSessionPending
    // The manager retains the obligation to stop across pending/uncertain ACKs.
    // The next click and the displayed action must use that same decision.
    readonly property bool recordingSessionVisualActive: Boolean(manager && manager.recordingStopRequired)
    property int recordingSeconds: 0
    function recordingTimeText() {
        const hours = Math.floor(recordingSeconds / 3600)
        const minutes = Math.floor((recordingSeconds % 3600) / 60)
        const seconds = recordingSeconds % 60
        const mm = (minutes < 10 ? "0" : "") + minutes
        const ss = (seconds < 10 ? "0" : "") + seconds
        return hours > 0 ? hours + ":" + mm + ":" + ss : mm + ":" + ss
    }
    function resetRecordingTimeIfStopped() {
        if (!recordingSessionVisualActive && !recordingSessionCapturing) recordingSeconds = 0
    }
    onRecordingSessionVisualActiveChanged: resetRecordingTimeIfStopped()
    onRecordingSessionCapturingChanged: resetRecordingTimeIfStopped()
    Timer {
        interval: 1000
        repeat: true
        running: root.recordingSessionCapturing
        onTriggered: ++root.recordingSeconds
    }
    readonly property real panelPadding: ScreenTools.defaultFontPixelHeight * 0.22
    readonly property real actionHeight: recordingActionSize
    readonly property real captionedHeight: ScreenTools.isMobile ? actionHeight : actionHeight * 1.1
    readonly property real cellWidth: Math.max(ScreenTools.defaultFontPixelHeight * 2.25,
                                                ScreenTools.isMobile ? ScreenTools.minTouchPixels : 0)
    readonly property real itemSpacing: panelPadding
    readonly property bool settingsOpen: settingsPopup.visible
    property double settingsClosedAt: 0
    implicitWidth: cellWidth * 2 + itemSpacing + panelPadding * 2
    implicitHeight: controls.implicitHeight + panelPadding * 2
    width: implicitWidth
    height: implicitHeight
    radius: ScreenTools.defaultFontPixelHeight * 0.6
    color: "#b3f8fafb"
    border.color: "#cbd6de"
    visible: available
    function closeTransientUi() {
        if (settingsPopup) settingsPopup.close()
    }
    onVisibleChanged: if (!visible) closeTransientUi()
    onEnabledChanged: if (!enabled) closeTransientUi()
    onManagerChanged: { closeTransientUi(); recordingSeconds = 0 }
    onAvailableChanged: if (!available) closeTransientUi()
    Component.onDestruction: closeTransientUi()
    Connections {
        target: root.Window.window
        ignoreUnknownSignals: true
        function onVisibleChanged() { if (!root.Window.window || !root.Window.window.visible) root.closeTransientUi() }
    }
    Connections {
        target: Qt.application
        function onStateChanged() { if (Qt.application.state !== Qt.ApplicationActive) root.closeTransientUi() }
    }
    component SectionRule: Rectangle {
        Layout.column: 0
        Layout.columnSpan: 2
        Layout.fillWidth: true
        Layout.leftMargin: root.panelPadding
        Layout.rightMargin: root.panelPadding
        implicitHeight: 1
        color: "#55445664"
    }
    component CaptureModeButton: CameraControlButton {
        required property int captureMode
        Layout.row: 8
        Layout.preferredWidth: root.cellWidth
        Layout.preferredHeight: root.captionedHeight
        Layout.alignment: Qt.AlignHCenter | Qt.AlignTop
        checked: root.confirmedPhotoCaptureMode === captureMode
        enabled: root.canControl
        onClicked: {
            if (!checked) root.manager.setPhotoCaptureMode(captureMode === 1)
        }
    }
    // Block map clicks, but allow the host Flickable to take scrolling gestures.
    MouseArea {
        anchors.fill: parent
        hoverEnabled: true
        preventStealing: false
        onWheel: function(wheel) { wheel.accepted = false }
    }
    RoukeCameraSettings {
        id: settingsPopup
        manager: root.manager
        anchorItem: root.settingsAnchorItem
        boundsItem: root.settingsBoundsItem
    }
    Connections {
        target: settingsPopup
        function onClosed() { root.settingsClosedAt = Date.now() }
    }
    // The flight-view host constrains and scrolls this complete two-column panel.
    GridLayout {
        id: controls
        objectName: "cameraActionsGrid"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: root.panelPadding
        columns: 2
        columnSpacing: root.itemSpacing
        rowSpacing: ScreenTools.isMobile ? 1 : root.itemSpacing
        Item {
            visible: root.showConnectionStatus
            Layout.row: 0
            Layout.column: 0
            Layout.columnSpan: 2
            Layout.fillWidth: true
            implicitHeight: ScreenTools.defaultFontPixelHeight * 0.6
            Rectangle {
                anchors.centerIn: parent
                width: 6; height: 6; radius: 3
                color: !root.online ? "#8795a3" : root.manager.pending ? "#96621d" : "#187653"
            }
            CameraControlToolTip {
                visible: stateMouse.visible && stateMouse.containsMouse
                text: root.online && root.manager.pending ? qsTr("Waiting for payload")
                                     : root.online ? qsTr("Rouke connected") : qsTr("Awaiting payload response")
            }
            MouseArea { id: stateMouse; anchors.fill: parent; hoverEnabled: true }
        }
        CameraControlButton {
            objectName: "viewButton"
            Layout.row: 1
            Layout.column: 0
            Layout.preferredWidth: root.cellWidth
            Layout.preferredHeight: root.captionedHeight
            Layout.alignment: Qt.AlignHCenter | Qt.AlignTop
            iconName: "switch"
            text: qsTr("Switch camera")
            caption: root.online && root.manager.viewType === 5 ? "OV" : "LR1"
            enabled: root.canControl
            onClicked: {
                settingsPopup.close()
                root.manager.switchView()
            }
        }
        CameraControlButton {
            objectName: "focusModeButton"
            Layout.row: 1
            Layout.column: 1
            Layout.preferredWidth: root.cellWidth
            Layout.preferredHeight: root.captionedHeight
            Layout.alignment: Qt.AlignHCenter | Qt.AlignTop
            iconName: "lens"
            text: qsTr("Switch focus mode (AF-S / MF)")
            caption: ["AF-S", "AF-A", "AF-C", "DMF", "MF"][root.focusMode] || "AF/MF"
            enabled: root.canControl
            onClicked: root.manager.toggleFocusMode()
        }
        CameraControlButton {
            objectName: "centerButton"
            Layout.row: 2
            Layout.column: 0
            Layout.preferredWidth: root.cellWidth
            Layout.preferredHeight: root.actionHeight
            Layout.alignment: Qt.AlignHCenter | Qt.AlignTop
            iconName: "center"
            text: qsTr("Center")
            enabled: Boolean(root.online && root.manager.controlAvailable && !root.manager.gimbalCenterPending)
            onClicked: root.manager.centerGimbal()
        }
        CameraControlButton {
            id: settingsButton
            objectName: "settingsButton"
            Layout.row: 2
            Layout.column: 1
            Layout.preferredWidth: root.cellWidth
            Layout.preferredHeight: root.actionHeight
            Layout.alignment: Qt.AlignHCenter | Qt.AlignTop
            iconName: "settings"
            text: qsTr("Camera settings")
            checked: settingsPopup.visible
            enabled: root.available
            muted: !root.online
            onClicked: {
                if (settingsPopup.visible || Date.now() - root.settingsClosedAt < 160) settingsPopup.close()
                else settingsPopup.showSettings()
            }
        }
        CameraControlButton {
            objectName: "photoButton"
            Layout.row: 3
            Layout.column: 0
            Layout.preferredWidth: root.cellWidth
            Layout.preferredHeight: root.actionHeight
            Layout.alignment: Qt.AlignHCenter | Qt.AlignTop
            iconName: "camera"
            text: qsTr("Take Photo")
            enabled: root.canControl || root.canSaveLocally
            onClicked: root.manager.takePhoto()
        }
        Rectangle {
            id: recordButton
            Layout.row: 3
            Layout.column: 1
            objectName: "recordButton"
            readonly property bool recording: root.recordingSessionCapturing
            readonly property string iconName: root.recordingSessionVisualActive ? "recordStop" : "record"
            readonly property color iconColor: !enabled ? "#8795a3" : videoMouseArea.pressed ? "#152733"
                                               : root.recordingSessionCapturing ? "#c73d4d"
                                               : root.recordingSessionFailed || root.recordingSessionPending ? "#96621d"
                                               : videoMouseArea.containsMouse ? "#44545f" : "#152733"
            readonly property string text: root.recordingSessionVisualActive ? qsTr("Stop recording") : qsTr("Start recording")
            readonly property string statusText: root.recordingSessionPending && !root.recordingSessionCapturing
                                                 ? "..."
                                                 : root.recordingSessionFailed ? qsTr("FAILED")
                                                 : root.recordingSessionVisualActive ? root.recordingTimeText() : ""

            Layout.preferredWidth: root.cellWidth
            Layout.preferredHeight: root.recordingActionSize + (statusText.length
                ? videoStatusLabel.implicitHeight + ScreenTools.defaultFontPixelHeight * 0.1 : 0)
            Layout.alignment: Qt.AlignHCenter | Qt.AlignTop
            radius: ScreenTools.defaultFontPixelHeight * 0.4
            color: "transparent"
            border.width: 0
            enabled: Boolean(root.manager && root.manager.videoRecordingAvailable
                             && (root.online || root.recordingSessionVisualActive))

            Column {
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.top: parent.top
                spacing: ScreenTools.defaultFontPixelHeight * 0.1
                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: recordButton.width
                    height: root.recordingActionSize
                    radius: ScreenTools.defaultFontPixelHeight * 0.4
                    color: videoMouseArea.pressed ? "#cdd5db" : "transparent"
                    border.width: 0
                    Behavior on color { ColorAnimation { duration: 100 } }
                    CameraControlIcon {
                        anchors.centerIn: parent
                        width: ScreenTools.defaultFontPixelHeight * 1.2
                        height: width
                        kind: recordButton.iconName
                        color: recordButton.iconColor
                        scale: videoMouseArea.pressed ? 0.94 : 1.0
                        Behavior on scale { NumberAnimation { duration: 90 } }
                    }
                }
                QGCLabel {
                    id: videoStatusLabel
                    objectName: "videoStatusLabel"
                    visible: text.length > 0
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: recordButton.width
                    text: recordButton.statusText
                    color: root.recordingSessionCapturing ? "#c73d4d"
                           : root.recordingSessionFailed || root.recordingSessionPending ? "#96621d" : "#3d5262"
                    font.bold: true
                    font.pointSize: ScreenTools.smallFontPointSize * 0.88
                    fontSizeMode: Text.HorizontalFit
                    minimumPixelSize: Math.max(8, ScreenTools.defaultFontPixelHeight * 0.55)
                    horizontalAlignment: Text.AlignHCenter
                }
            }
            Accessible.role: Accessible.Button
            Accessible.name: text
            CameraControlToolTip {
                visible: videoMouseArea.visible && videoMouseArea.containsMouse && !videoMouseArea.pressed
                text: recordButton.text
            }
            MouseArea {
                id: videoMouseArea
                objectName: "videoMouseArea"
                anchors.fill: parent
                enabled: parent.enabled
                hoverEnabled: true
                preventStealing: false
                cursorShape: Qt.PointingHandCursor
                onClicked: root.manager.toggleVideoRecording()
            }
        }
        CameraStorageStatus {
            objectName: "sdStatusRow"
            Layout.row: 4
            Layout.column: 0
            Layout.columnSpan: 2
            Layout.fillWidth: true
            known: Boolean(root.manager && root.manager.sdCardStatusKnown)
            inserted: Boolean(root.manager && root.manager.sdCardInserted)
        }
        SectionRule {
            objectName: "focusSeparator"
            Layout.row: 5
        }
        CameraControlButton {
            objectName: "focusButton"
            Layout.row: 6
            Layout.column: 0
            Layout.preferredWidth: root.cellWidth
            Layout.preferredHeight: root.captionedHeight
            Layout.alignment: Qt.AlignHCenter | Qt.AlignTop
            iconName: "focus"
            text: qsTr("Focus")
            caption: text
            enabled: root.canControl && root.focusMode >= 0 && root.focusMode <= 2
            onClicked: root.manager.autoFocus()
        }
        CameraControlButton {
            objectName: "saveFocusValueButton"
            Layout.row: 6
            Layout.column: 1
            Layout.preferredWidth: root.cellWidth
            Layout.preferredHeight: root.captionedHeight
            Layout.alignment: Qt.AlignHCenter | Qt.AlignTop
            iconName: "saveFocus"
            text: qsTr("Save focus value")
            caption: qsTr("Save")
            enabled: root.canControl
            onClicked: {
                saveFeedback.stop()
                root.manager.saveFocusValue()
            }
            Connections {
                target: root.manager
                function onFocusValueSaved() { saveFeedback.restart() }
            }
            Timer { id: saveFeedback; interval: 1500 }
            Rectangle {
                objectName: "focusSavedIndicator"
                visible: root.online && saveFeedback.running
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: root.panelPadding
                width: Math.max(5, Math.round(ScreenTools.defaultFontPixelHeight * 0.3))
                height: width
                radius: width / 2
                antialiasing: true
                color: "#187653"
            }
        }
        SectionRule {
            objectName: "photoCaptureModeSeparator"
            Layout.row: 7
        }
        CaptureModeButton {
            objectName: "tofPhotoModeButton"
            Layout.column: 0
            captureMode: 1
            iconName: "range"
            text: qsTr("Switch to TOF capture")
            caption: "TOF"
        }
        CaptureModeButton {
            objectName: "manualPhotoModeButton"
            Layout.column: 1
            captureMode: 0
            iconName: "manual"
            text: qsTr("Switch to manual capture")
            caption: qsTr("Manual")
        }
    }
}
