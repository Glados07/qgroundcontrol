/****************************************************************************
 * Rouke payload settings: vertical navigation with independently scrollable settings pages.
 ****************************************************************************/
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls as QtControls
import QGroundControl.ScreenTools

QtControls.Popup {
    id: root
    required property var manager
    property Item anchorItem
    property int selectedPage: 0
    property int resetSerial: 0
    readonly property bool iconOnlyNavigation: parent ? parent.width < ScreenTools.defaultFontPixelWidth * 32 : false
    readonly property real edgeMargin: iconOnlyNavigation ? 4 : ScreenTools.defaultFontPixelHeight * 0.6
    readonly property bool compactLayout: height < ScreenTools.defaultFontPixelHeight * 27
    readonly property real inset: iconOnlyNavigation ? 4 : ScreenTools.defaultFontPixelHeight * (compactLayout ? 0.5 : 0.65)
    property point anchorPosition: Qt.point(0, 0)
    readonly property real minimumUsableHeight: Math.min(ScreenTools.defaultFontPixelHeight * 18,
                                                        parent ? Math.max(0, parent.height - edgeMargin * 2) : 360)
    readonly property real popupTop: Math.max(edgeMargin, Math.min(anchorPosition.y,
                                            parent ? parent.height - minimumUsableHeight - edgeMargin : edgeMargin))
    readonly property bool connected: Boolean(manager && manager.sdkResponding)
    property date localClock: new Date()
    objectName: "settingsPopup"
    parent: QtControls.Overlay.overlay
    width: Math.min(ScreenTools.defaultFontPixelWidth * 60, parent ? Math.max(0, parent.width - edgeMargin * 2) : 480)
    // Prefer the rail's top edge. Use the remaining height below it and scroll
    // the pages; shift upward only when that would leave an unusable viewport.
    y: popupTop
    height: Math.min(ScreenTools.defaultFontPixelHeight * 30,
                     parent ? Math.max(0, parent.height - popupTop - edgeMargin) : 600)
    x: Math.max(edgeMargin, Math.min(parent ? parent.width - width - edgeMargin : edgeMargin,
                                    anchorPosition.x - width - edgeMargin))
    padding: inset
    z: 100
    modal: false
    dim: false
    focus: true
    closePolicy: QtControls.Popup.CloseOnEscape | QtControls.Popup.CloseOnPressOutside

    function reposition() {
        if (!parent) return
        anchorPosition = anchorItem ? anchorItem.mapToItem(parent, 0, 0) : Qt.point(parent.width, edgeMargin)
    }
    function showSettings() {
        selectedPage = 0
        resetSerial++
        cameraScroll.contentY = 0
        rangeScroll.contentY = 0
        timeScroll.contentY = 0
        controlScroll.contentY = 0
        navigationScroll.contentY = 0
        reposition()
        open()
    }
    Connections {
        target: root.parent
        function onWidthChanged() { if (root.visible) root.reposition() }
        function onHeightChanged() { if (root.visible) root.reposition() }
    }
    Connections {
        target: root.anchorItem
        function onXChanged() { if (root.visible) root.reposition() }
        function onYChanged() { if (root.visible) root.reposition() }
        function onHeightChanged() { if (root.visible) root.reposition() }
    }
    onAnchorItemChanged: if (visible) reposition()
    onOpened: {
        localClock = new Date()
        reposition()
    }
    Timer {
        interval: 1000
        repeat: true
        running: root.visible
        onTriggered: root.localClock = new Date()
    }
    onClosed: {
        // Prevent a child combo popup outliving its parent page.
        root.resetSerial++
    }
    background: Item {
        Rectangle {
            anchors.fill: parent
            anchors.topMargin: 3
            anchors.bottomMargin: -3
            radius: ScreenTools.defaultFontPixelHeight * 0.75
            color: "#180e2635"
        }
        Rectangle {
            anchors.fill: parent
            radius: ScreenTools.defaultFontPixelHeight * 0.75
            color: "#edf2f6"
            border.color: "#bbc9d3"
        }
    }
    enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 120 } }
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: 90 } }

    component SectionTitle: Item {
        id: sectionRoot
        property string text: ""
        property string iconName: "exposure"
        width: parent.width
        implicitHeight: Math.max(ScreenTools.defaultFontPixelHeight * 1.65,
                                 sectionText.implicitHeight + ScreenTools.defaultFontPixelHeight * 0.3)
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: ScreenTools.defaultFontPixelWidth * 0.65
            anchors.rightMargin: anchors.leftMargin
            spacing: ScreenTools.defaultFontPixelWidth * 0.8
            Rectangle {
                Layout.preferredWidth: ScreenTools.defaultFontPixelHeight * 1.2
                Layout.preferredHeight: ScreenTools.defaultFontPixelHeight * 1.2
                radius: ScreenTools.defaultFontPixelHeight * 0.35
                color: "#e5f0f2"
                CameraControlIcon {
                    anchors.centerIn: parent
                    width: ScreenTools.defaultFontPixelHeight * 0.8
                    height: width
                    kind: sectionRoot.iconName
                    color: "#155b70"
                }
            }
            Text {
                id: sectionText
                Layout.fillWidth: true
                text: sectionRoot.text
                color: "#213b4b"
                font.family: ScreenTools.normalFontFamily
                font.pointSize: ScreenTools.smallFontPointSize
                font.weight: Font.Bold
                wrapMode: Text.Wrap
            }
        }
    }
    component Parameter: RoukeCameraParameter {
        width: parent.width
        manager: root.manager
        resetSerial: root.resetSerial
    }
    component ParameterGroup: Rectangle {
        id: group
        property string title: ""
        property string iconName: "exposure"
        default property alias parameters: parameterColumn.data
        readonly property real innerInset: ScreenTools.defaultFontPixelHeight * 0.25
        width: parent.width
        implicitHeight: groupContent.implicitHeight + innerInset * 2
        radius: ScreenTools.defaultFontPixelHeight * 0.6
        color: "#ffffff"
        border.color: "#d4dfe7"
        data: [
            Column {
                id: groupContent
                x: group.innerInset
                y: group.innerInset
                width: group.width - group.innerInset * 2
                SectionTitle { text: group.title; iconName: group.iconName }
                Column {
                    id: parameterColumn
                    width: parent.width
                }
            }
        ]
    }
    component ParameterScrollBar: QtControls.ScrollBar {
        id: scrollBar
        policy: QtControls.ScrollBar.AsNeeded
        visible: size < 1
        padding: 1
        contentItem: Rectangle {
            implicitWidth: 5
            implicitHeight: 30
            radius: width / 2
            color: scrollBar.pressed ? "#176b83" : scrollBar.hovered ? "#536777" : "#a5b4c1"
        }
        background: Rectangle {
            implicitWidth: 7
            radius: width / 2
            color: "#e9eff4"
        }
    }
    component NavigationButton: QtControls.Button {
        id: navButton
        required property int pageIndex
        required property string iconName
        width: parent.width
        implicitHeight: Math.max(ScreenTools.defaultFontPixelHeight * (root.iconOnlyNavigation ? 2.25 : 3.35),
                                 contentItem.implicitHeight + topPadding + bottomPadding,
                                 ScreenTools.isMobile ? ScreenTools.minTouchPixels : 0)
        padding: ScreenTools.defaultFontPixelHeight * 0.35
        checked: root.selectedPage === pageIndex
        hoverEnabled: true
        onClicked: root.selectedPage = pageIndex
        QtControls.ToolTip.visible: hovered && root.iconOnlyNavigation
        QtControls.ToolTip.text: Accessible.name
        QtControls.ToolTip.delay: 550
        background: Rectangle {
            radius: ScreenTools.defaultFontPixelHeight * 0.45
            color: navButton.down ? "#c9dfe8" : navButton.checked ? "#ffffff"
                   : navButton.hovered ? "#d6e3ec" : "transparent"
            border.width: navButton.visualFocus ? 1 : 0
            border.color: "#176b83"
            Rectangle {
                visible: navButton.checked
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                width: 3
                height: parent.height * 0.32
                radius: 1.5
                color: "#176b83"
            }
        }
        contentItem: ColumnLayout {
            spacing: ScreenTools.defaultFontPixelHeight * 0.2
            CameraControlIcon {
                Layout.alignment: Qt.AlignHCenter
                Layout.preferredWidth: ScreenTools.defaultFontPixelHeight * 1.15
                Layout.preferredHeight: ScreenTools.defaultFontPixelHeight * 1.15
                kind: navButton.iconName
                color: navButton.checked ? "#155b70" : "#536777"
            }
            Text {
                Layout.fillWidth: true
                visible: !root.iconOnlyNavigation
                text: navButton.text
                color: navButton.checked ? "#153f50" : "#536777"
                font.family: ScreenTools.normalFontFamily
                font.pointSize: ScreenTools.smallFontPointSize
                font.weight: navButton.checked ? Font.Bold : Font.Medium
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
            }
        }
    }
    component TimeSyncRow: Item {
        id: syncRow
        required property string deviceTarget
        required property string title
        property bool showSeparator: true
        readonly property var result: root.manager && root.manager.timeSyncStates
                                     ? root.manager.timeSyncStates[deviceTarget] || ({}) : ({})
        readonly property string syncStatus: result.status || "idle"
        readonly property bool busy: syncStatus === "pending"
        readonly property color statusColor: syncStatus === "success" ? "#23835f"
                                             : syncStatus === "failed" ? "#a34049"
                                             : syncStatus === "timeout" || syncStatus === "uncertain" ? "#96621d"
                                             : busy ? "#176b83" : "#536777"
        width: parent.width
        implicitHeight: syncContent.implicitHeight + ScreenTools.defaultFontPixelHeight * 0.65
        ColumnLayout {
            id: syncContent
            x: ScreenTools.defaultFontPixelWidth * 0.65
            y: ScreenTools.defaultFontPixelHeight * 0.25
            width: parent.width - x * 2
            spacing: ScreenTools.defaultFontPixelHeight * 0.2
            RowLayout {
                Layout.fillWidth: true
                spacing: ScreenTools.defaultFontPixelWidth
                Text {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    text: syncRow.title
                    color: "#152733"
                    font.family: syncFont.status === FontLoader.Ready ? syncFont.name : ScreenTools.normalFontFamily
                    font.pointSize: ScreenTools.defaultFontPointSize
                    font.weight: Font.DemiBold
                    wrapMode: Text.Wrap
                }
                RoukeCameraButton {
                    objectName: "syncTime_" + syncRow.deviceTarget
                    text: syncRow.busy ? qsTr("Synchronizing…") : qsTr("Sync time")
                    iconName: "read"
                    compact: true
                    implicitHeight: Math.max(ScreenTools.defaultFontPixelHeight * 2.25,
                                             contentItem.implicitHeight + topPadding + bottomPadding,
                                             ScreenTools.isMobile ? ScreenTools.minTouchPixels : 0)
                    Layout.preferredWidth: ScreenTools.defaultFontPixelWidth * 15
                    Layout.maximumWidth: syncContent.width * 0.5
                    enabled: Boolean(root.manager && root.manager.controlAvailable) && !syncRow.busy
                    onClicked: root.manager.synchronizeTime(syncRow.deviceTarget)
                }
            }
            Text {
                objectName: "timeSyncStatus_" + syncRow.deviceTarget
                Layout.fillWidth: true
                text: syncRow.result.message || (syncRow.busy ? qsTr("Waiting for device response") : qsTr("Not synchronized"))
                color: syncRow.statusColor
                font.family: ScreenTools.normalFontFamily
                font.pointSize: ScreenTools.smallFontPointSize
                wrapMode: Text.Wrap
            }
            Text {
                objectName: "timeSyncSent_" + syncRow.deviceTarget
                Layout.fillWidth: true
                visible: Boolean(syncRow.result.time)
                text: syncRow.result.time ? qsTr("Last submitted: %1").arg(syncRow.result.time) : ""
                color: "#536777"
                font.family: ScreenTools.normalFontFamily
                font.pointSize: ScreenTools.smallFontPointSize
                wrapMode: Text.Wrap
            }
        }
        CameraControlFont { id: syncFont }
        Rectangle {
            visible: syncRow.showSeparator
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: ScreenTools.defaultFontPixelWidth * 0.65
            height: 1
            color: "#d4dfe7"
        }
    }
    contentItem: ColumnLayout {
        spacing: ScreenTools.defaultFontPixelHeight * 0.35
        RowLayout {
            Layout.fillWidth: true
            spacing: ScreenTools.defaultFontPixelHeight * 0.5
            Rectangle {
                Layout.preferredWidth: ScreenTools.defaultFontPixelHeight * 1.5
                Layout.preferredHeight: ScreenTools.defaultFontPixelHeight * 1.5
                radius: ScreenTools.defaultFontPixelHeight * 0.45
                color: "#d9e8ee"
                CameraControlIcon {
                    anchors.centerIn: parent
                    width: ScreenTools.defaultFontPixelHeight * 0.95
                    height: width
                    kind: "settings"
                    color: "#153f50"
                }
            }
            Text {
                Layout.fillWidth: true
                text: qsTr("Payload settings")
                color: "#152733"
                font.family: ScreenTools.normalFontFamily
                font.pointSize: ScreenTools.defaultFontPointSize
                font.weight: Font.Bold
                wrapMode: Text.WordWrap
            }
            RoukeCameraButton {
                objectName: "closeSettingsButton"
                text: qsTr("Close settings")
                iconName: "close"
                iconOnly: true
                subtle: true
                compact: true
                onClicked: root.close()
            }
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: ScreenTools.defaultFontPixelWidth * 0.65
            Rectangle {
                Layout.preferredWidth: root.iconOnlyNavigation
                                       ? Math.max(ScreenTools.defaultFontPixelHeight * 1.8, ScreenTools.isMobile ? ScreenTools.minTouchPixels : 0)
                                       : ScreenTools.defaultFontPixelWidth * 7.5
                Layout.fillHeight: true
                radius: ScreenTools.defaultFontPixelHeight * 0.6
                color: "#e3ebf1"
                Flickable {
                    id: navigationScroll
                    objectName: "settingsNavigationScroll"
                    WheelHandler {
                        target: null
                        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                        onWheel: function(event) {
                            const delta = event.pixelDelta.y || event.angleDelta.y / 120 * ScreenTools.defaultFontPixelHeight * 3
                            navigationScroll.contentY = Math.max(0, Math.min(navigationScroll.contentHeight - navigationScroll.height, navigationScroll.contentY - delta))
                            event.accepted = true
                        }
                    }
                    anchors.fill: parent
                    anchors.margins: 3
                    clip: true
                    contentWidth: width
                    contentHeight: navigationColumn.implicitHeight
                    boundsBehavior: Flickable.StopAtBounds
                    flickableDirection: Flickable.VerticalFlick
                    QtControls.ScrollBar.vertical: ParameterScrollBar {}
                    Column {
                        id: navigationColumn
                        width: parent.width
                        spacing: ScreenTools.defaultFontPixelHeight * 0.3
                        NavigationButton {
                            objectName: "cameraTab"
                            pageIndex: 0; iconName: "camera"
                            text: qsTr("Camera")
                            Accessible.name: qsTr("Camera parameters")
                        }
                        NavigationButton {
                            objectName: "rangeTab"
                            pageIndex: 1; iconName: "range"
                            text: qsTr("Range")
                            Accessible.name: qsTr("Range capture")
                        }
                        NavigationButton {
                            objectName: "timeTab"
                            pageIndex: 2; iconName: "clock"
                            text: qsTr("Time")
                            Accessible.name: qsTr("Device time")
                        }
                        NavigationButton {
                            objectName: "controlTab"
                            pageIndex: 3; iconName: "power"
                            text: qsTr("Control")
                            Accessible.name: qsTr("Control")
                        }
                    }
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: ScreenTools.defaultFontPixelHeight * 0.4
                Text {
                    objectName: "settingsPageTitle"
                    Layout.fillWidth: true
                    text: root.selectedPage === 0 ? qsTr("Camera parameters")
                          : root.selectedPage === 1 ? qsTr("Range capture")
                          : root.selectedPage === 2 ? qsTr("Device time") : qsTr("Control")
                    font.family: ScreenTools.normalFontFamily
                    font.pointSize: ScreenTools.defaultFontPointSize
                    font.weight: Font.Bold
                    color: "#152733"
                    wrapMode: Text.Wrap
                }
                StackLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    currentIndex: root.selectedPage
                    Flickable {
                        id: cameraScroll
                        objectName: "cameraSettingsScroll"
                        WheelHandler {
                            target: null
                            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                            onWheel: function(event) {
                                const delta = event.pixelDelta.y || event.angleDelta.y / 120 * ScreenTools.defaultFontPixelHeight * 3
                                cameraScroll.contentY = Math.max(0, Math.min(cameraScroll.contentHeight - cameraScroll.height, cameraScroll.contentY - delta))
                                event.accepted = true
                            }
                        }
                        clip: true
                        contentWidth: width
                        contentHeight: cameraColumn.implicitHeight
                        boundsBehavior: Flickable.StopAtBounds
                        flickableDirection: Flickable.VerticalFlick
                        QtControls.ScrollBar.vertical: ParameterScrollBar {}
                        Column {
                            id: cameraColumn
                            width: parent.width - (root.iconOnlyNavigation ? 4 : ScreenTools.defaultFontPixelWidth * 1.3)
                            spacing: ScreenTools.defaultFontPixelHeight * 0.45
                            ParameterGroup {
                                title: qsTr("EXPOSURE & COLOR")
                                iconName: "exposure"
                                Parameter {
                                    parameterKey: "iso"
                                    title: qsTr("ISO")
                                    minimum: 0; maximum: 34; readable: true
                                    syncReportedValueToDraft: false
                                    hint: qsTr("Set code 0–34; reported ISO is shown separately.")
                                }
                                Parameter {
                                    parameterKey: "whiteBalance"
                                    title: qsTr("White balance")
                                    minimum: 0; maximum: 14; readable: true
                                    hint: qsTr("Index 0–14")
                                }
                                Parameter {
                                    parameterKey: "shutterSpeed"
                                    title: qsTr("Shutter speed")
                                    inputPlaceholder: qsTr("Vendor index")
                                    hint: qsTr("Vendor index; valid range awaits vendor confirmation.")
                                }
                                Parameter {
                                    parameterKey: "aperture"
                                    showSeparator: false
                                    title: qsTr("Aperture")
                                    inputPlaceholder: qsTr("Vendor index")
                                    hint: qsTr("Vendor index; valid range awaits vendor confirmation.")
                                }
                            }
                            ParameterGroup {
                                title: qsTr("FOCUS & LENS")
                                iconName: "lens"
                                Parameter {
                                    parameterKey: "focusMode"
                                    title: qsTr("Focus mode")
                                    minimum: 0; maximum: 4
                                    options: [ { text: "0 · AF-S", value: 0 }, { text: "1 · AF-A", value: 1 },
                                               { text: "2 · AF-C", value: 2 }, { text: "3 · DMF", value: 3 }, { text: "4 · MF", value: 4 } ]
                                    hint: qsTr("Codes 0–4; select a focus mode.")
                                }
                                Parameter {
                                    parameterKey: "focusValue"
                                    showSeparator: false
                                    title: qsTr("Focus value")
                                    readable: true
                                    hint: qsTr("Decimal raw value, e.g. 1200; device range not specified.")
                                }
                            }
                            ParameterGroup {
                                title: qsTr("IMAGE OUTPUT")
                                iconName: "image"
                                Parameter {
                                    parameterKey: "imageQuality"
                                    title: qsTr("Image quality")
                                    minimum: 1; maximum: 4
                                    options: [ { text: "1 · " + qsTr("Light"), value: 1 }, { text: "2 · " + qsTr("Standard"), value: 2 },
                                               { text: "3 · " + qsTr("Fine"), value: 3 }, { text: "4 · " + qsTr("Extra fine"), value: 4 } ]
                                    hint: qsTr("Codes 1–4; select an image quality.")
                                }
                                Parameter {
                                    parameterKey: "imageSize"
                                    showSeparator: false
                                    title: qsTr("Image size")
                                    minimum: 0; maximum: 3; readable: true
                                    options: [ { text: "0 · " + qsTr("L · Large"), value: 0 }, { text: "1 · " + qsTr("M · Medium"), value: 1 },
                                               { text: "2 · " + qsTr("S · Small"), value: 2 }, { text: "3 · VGA", value: 3 } ]
                                    hint: qsTr("Codes 0–3; select an image size.")
                                }
                            }

                        }
                    }
                    Flickable {
                        id: rangeScroll
                        objectName: "rangeSettingsScroll"
                        WheelHandler {
                            target: null
                            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                            onWheel: function(event) {
                                const delta = event.pixelDelta.y || event.angleDelta.y / 120 * ScreenTools.defaultFontPixelHeight * 3
                                rangeScroll.contentY = Math.max(0, Math.min(rangeScroll.contentHeight - rangeScroll.height, rangeScroll.contentY - delta))
                                event.accepted = true
                            }
                        }
                        clip: true
                        contentWidth: width
                        contentHeight: rangeColumn.implicitHeight
                        boundsBehavior: Flickable.StopAtBounds
                        flickableDirection: Flickable.VerticalFlick
                        QtControls.ScrollBar.vertical: ParameterScrollBar {}
                        Column {
                            id: rangeColumn
                            width: parent.width - (root.iconOnlyNavigation ? 4 : ScreenTools.defaultFontPixelWidth * 1.3)
                            spacing: ScreenTools.defaultFontPixelHeight * 0.45
                            ParameterGroup {
                                title: qsTr("TRIGGER CONTROL")
                                iconName: "camera"
                                Parameter {
                                    parameterKey: "triggerPhoto"
                                    showSeparator: false
                                    title: qsTr("Trigger capture")
                                    minimum: 0; maximum: 1; defaultDraft: 0
                                    options: [ { text: "0 · " + qsTr("Off"), value: 0 }, { text: "1 · " + qsTr("On"), value: 1 } ]
                                    hint: qsTr("0 = Off, 1 = On. Off by default; apply to confirm.")
                                }
                            }
                            ParameterGroup {
                                title: qsTr("DISTANCE PARAMETERS")
                                iconName: "range"
                                Parameter {
                                    parameterKey: "shootingDistance"
                                    title: qsTr("Shooting distance")
                                    minimum: 20; maximum: 40; unit: "m"
                                    hint: qsTr("Integer: 20–40 m")
                                }
                                Parameter {
                                    parameterKey: "distanceThreshold"
                                    showSeparator: false
                                    title: qsTr("Trigger distance threshold")
                                    minimum: 30; maximum: 15000; unit: "cm"
                                    hint: qsTr("Integer: 30–15000 cm")
                                }
                            }
                        }
                    }
                    Flickable {
                        id: timeScroll
                        objectName: "timeSettingsScroll"
                        WheelHandler {
                            target: null
                            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                            onWheel: function(event) {
                                const delta = event.pixelDelta.y || event.angleDelta.y / 120 * ScreenTools.defaultFontPixelHeight * 3
                                timeScroll.contentY = Math.max(0, Math.min(timeScroll.contentHeight - timeScroll.height, timeScroll.contentY - delta))
                                event.accepted = true
                            }
                        }
                        clip: true
                        contentWidth: width
                        contentHeight: timeColumn.implicitHeight
                        boundsBehavior: Flickable.StopAtBounds
                        flickableDirection: Flickable.VerticalFlick
                        QtControls.ScrollBar.vertical: ParameterScrollBar {}
                        Column {
                            id: timeColumn
                            width: parent.width - (root.iconOnlyNavigation ? 4 : ScreenTools.defaultFontPixelWidth * 1.3)
                            spacing: ScreenTools.defaultFontPixelHeight * 0.45
                            ParameterGroup {
                                objectName: "timeSyncGroup"
                                title: qsTr("Ground station time")
                                iconName: "clock"
                                Item {
                                    width: parent.width
                                    implicitHeight: timeSource.implicitHeight + ScreenTools.defaultFontPixelHeight * 0.5
                                    ColumnLayout {
                                        id: timeSource
                                        x: ScreenTools.defaultFontPixelWidth * 0.65
                                        y: ScreenTools.defaultFontPixelHeight * 0.2
                                        width: parent.width - x * 2
                                        spacing: ScreenTools.defaultFontPixelHeight * 0.2
                                        Text {
                                            objectName: "timeSyncLocalClock"
                                            Layout.fillWidth: true
                                            text: Qt.formatDateTime(root.localClock, "yyyy-MM-dd HH:mm:ss t")
                                            color: "#213b4b"
                                            font.family: ScreenTools.normalFontFamily
                                            font.pointSize: ScreenTools.smallFontPointSize
                                            font.weight: Font.DemiBold
                                            wrapMode: Text.Wrap
                                        }
                                        Text {
                                            Layout.fillWidth: true
                                            text: qsTr("Automatically synchronized once after connection at startup. You can synchronize again here.")
                                            color: "#536777"
                                            font.family: ScreenTools.normalFontFamily
                                            font.pointSize: ScreenTools.smallFontPointSize
                                            wrapMode: Text.Wrap
                                        }
                                    }
                                }
                                TimeSyncRow { deviceTarget: "osdk"; title: qsTr("AI box") }
                                TimeSyncRow { deviceTarget: "psdk"; title: qsTr("Rouke payload"); showSeparator: false }
                            }
                        }
                    }
                    Flickable {
                        id: controlScroll
                        objectName: "controlSettingsScroll"
                        WheelHandler {
                            target: null
                            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                            onWheel: function(event) {
                                const delta = event.pixelDelta.y || event.angleDelta.y / 120 * ScreenTools.defaultFontPixelHeight * 3
                                controlScroll.contentY = Math.max(0, Math.min(controlScroll.contentHeight - controlScroll.height, controlScroll.contentY - delta))
                                event.accepted = true
                            }
                        }
                        clip: true
                        contentWidth: width
                        contentHeight: controlColumn.implicitHeight
                        boundsBehavior: Flickable.StopAtBounds
                        flickableDirection: Flickable.VerticalFlick
                        QtControls.ScrollBar.vertical: ParameterScrollBar {}
                        Column {
                            id: controlColumn
                            width: parent.width - (root.iconOnlyNavigation ? 4 : ScreenTools.defaultFontPixelWidth * 1.3)
                            ParameterGroup {
                                title: qsTr("Rouke payload")
                                iconName: "power"
                                Item {
                                    id: programExitRow
                                    readonly property string status: root.manager ? root.manager.programExitStatus : "idle"
                                    width: parent.width
                                    implicitHeight: exitContent.implicitHeight + ScreenTools.defaultFontPixelHeight * 0.65
                                    ColumnLayout {
                                        id: exitContent
                                        x: ScreenTools.defaultFontPixelWidth * 0.65
                                        y: ScreenTools.defaultFontPixelHeight * 0.25
                                        width: parent.width - x * 2
                                        spacing: ScreenTools.defaultFontPixelHeight * 0.45
                                        Text {
                                            objectName: "programExitHint"
                                            Layout.fillWidth: true
                                            text: qsTr("Exit the payload program before updating its executable through the device backend.")
                                            color: "#536777"
                                            font.family: ScreenTools.normalFontFamily
                                            font.pointSize: ScreenTools.smallFontPointSize
                                            wrapMode: Text.Wrap
                                        }
                                        RoukeCameraButton {
                                            objectName: "exitPayloadProgramButton"
                                            Layout.preferredWidth: Math.min(exitContent.width, ScreenTools.defaultFontPixelWidth * 18)
                                            text: programExitRow.status === "pending" ? qsTr("Exiting…") : qsTr("Exit program")
                                            iconName: "power"
                                            compact: true
                                            enabled: Boolean(root.manager && root.manager.controlAvailable) && !root.manager.pending
                                            onClicked: root.manager.exitPayloadProgram()
                                        }
                                        Text {
                                            objectName: "programExitStatus"
                                            Layout.fillWidth: true
                                            visible: programExitRow.status !== "idle"
                                            text: programExitRow.status === "pending" ? qsTr("Waiting for payload response")
                                                  : programExitRow.status === "success" ? qsTr("Exit command acknowledged")
                                                  : programExitRow.status === "failed" ? qsTr("Exit command failed")
                                                  : programExitRow.status === "timeout" ? qsTr("No response received. Check the device backend.")
                                                  : programExitRow.status === "uncertain" ? qsTr("Exit result unconfirmed. Check the device backend.") : ""
                                            color: programExitRow.status === "success" ? "#23835f"
                                                   : programExitRow.status === "failed" ? "#a34049"
                                                   : programExitRow.status === "pending" ? "#176b83" : "#96621d"
                                            font.family: ScreenTools.normalFontFamily
                                            font.pointSize: ScreenTools.smallFontPointSize
                                            wrapMode: Text.Wrap
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: "#dce3ea" }
        RowLayout {
            Layout.fillWidth: true
            spacing: ScreenTools.defaultFontPixelWidth
            Rectangle {
                implicitWidth: 7; implicitHeight: 7; radius: 4
                color: root.manager && root.manager.pending ? "#96621d" : root.connected ? "#23835f" : "#8795a3"
            }
            Text {
                Layout.fillWidth: true
                text: root.manager && root.manager.lastError ? root.manager.lastError
                      : root.manager && root.manager.pending ? qsTr("Waiting for payload…")
                      : root.connected ? qsTr("Payload connected") : qsTr("Awaiting payload response")
                color: root.manager && root.manager.lastError ? "#855313" : "#3d5262"
                font.family: ScreenTools.normalFontFamily
                font.pointSize: ScreenTools.smallFontPointSize
                font.weight: Font.Medium
                wrapMode: Text.WordWrap
                maximumLineCount: 2
                elide: Text.ElideRight
            }
        }
    }
}
