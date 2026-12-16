/****************************************************************************
 * Rouke payload settings: vertical navigation with independently scrollable settings pages.
 ****************************************************************************/
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls as QtControls
import QGroundControl
import QGroundControl.ScreenTools

QtControls.Popup {
    id: root
    required property var manager
    property var gimbalControlSettings: QGroundControl.corePlugin ? QGroundControl.corePlugin.gimbalControlSettings : null
    property Item anchorItem
    property Item boundsItem
    property int selectedPage: 0
    property int resetSerial: 0
    readonly property bool iconOnlyNavigation: (parent && parent.width < ScreenTools.defaultFontPixelWidth * 42)
                                               || (anchorPosition.x > 0 && anchorPosition.x < ScreenTools.defaultFontPixelWidth * 37)
    readonly property real edgeMargin: iconOnlyNavigation ? 4 : ScreenTools.defaultFontPixelHeight * 0.4
    readonly property real inset: iconOnlyNavigation ? 4 : ScreenTools.defaultFontPixelHeight * 0.4
    readonly property real rowInset: ScreenTools.defaultFontPixelWidth * 0.35
    readonly property real pageGutter: iconOnlyNavigation ? 4 : ScreenTools.defaultFontPixelWidth
    readonly property real groupSpacing: ScreenTools.defaultFontPixelHeight * 0.55
    readonly property real railSpace: Math.max(0, anchorPosition.x - edgeMargin * 2)
    readonly property real iconColumnWidth: Math.max(ScreenTools.defaultFontPixelHeight * 1.8,
                                                    ScreenTools.isMobile ? ScreenTools.minTouchPixels : 0)
    readonly property real minimumFormWidth: (iconOnlyNavigation ? iconColumnWidth : navigationWidth)
                                              + settingsEditorWidth + ScreenTools.defaultFontPixelWidth
                                              + 2 * (inset + rowInset) + pageGutter + 2
    property point anchorPosition: Qt.point(0, 0)
    property rect availableBounds: Qt.rect(0, 0, parent ? parent.width : 480, parent ? parent.height : 600)
    readonly property real minimumUsableHeight: Math.min(ScreenTools.defaultFontPixelHeight * 12,
                                                        Math.max(0, availableBounds.height - edgeMargin * 2))
    readonly property real popupTop: Math.max(availableBounds.y + edgeMargin,
        Math.min(anchorPosition.y, availableBounds.y + availableBounds.height - minimumUsableHeight - edgeMargin))
    readonly property real preferredHeight: ScreenTools.defaultFontPixelHeight * 23
    readonly property bool connected: Boolean(manager && manager.sdkResponding)
    readonly property var parameterRows: [isoParameter, whiteBalanceParameter, shutterSpeedParameter,
        apertureParameter, focusModeParameter, focusValueParameter, imageQualityParameter,
        imageSizeParameter, photoModeParameter, triggerPhotoParameter, distanceThresholdParameter]
    readonly property real settingsEditorWidth: {
        let widest = settingsNumberMetrics.advanceWidth + settingsUnitMetrics.advanceWidth
            + ScreenTools.defaultFontPixelWidth * 3.2 + 3
        for (let i = 0; i < parameterRows.length; ++i)
            widest = Math.max(widest, parameterRows[i].naturalEditorWidth)
        return Math.ceil(widest)
    }
    readonly property real indexColumnWidth: {
        let widest = 0
        for (const parameter of parameterRows)
            widest = Math.max(widest, parameter.naturalIndexWidth)
        return Math.ceil(widest)
    }
    readonly property real parameterActionsWidth: {
        let widest = 0
        for (let i = 0; i < parameterRows.length; ++i)
            widest = Math.max(widest, parameterRows[i].naturalActionsWidth)
        return Math.ceil(widest)
    }
    readonly property real settingsControlHeight: Math.max(ScreenTools.defaultFontPixelHeight * 1.65,
        ScreenTools.isMobile ? ScreenTools.minTouchPixels * 0.75 : 0)
    readonly property real settingsActionWidth: ScreenTools.defaultFontPixelWidth * 8
    readonly property real settingsColumnGap: ScreenTools.defaultFontPixelWidth * 0.5
    readonly property real navigationWidth: {
        const labels = [qsTr("Camera"), qsTr("Range"), qsTr("Time"), qsTr("Control")]
        let widest = 0
        for (let i = 0; i < labels.length; ++i)
            widest = Math.max(widest, navigationTextMetrics.advanceWidth(labels[i]))
        return Math.max(ScreenTools.defaultFontPixelWidth * 6.8,
                        Math.ceil(widest + ScreenTools.defaultFontPixelHeight * 0.4 + 6))
    }
    property date localClock: new Date()
    CameraControlFont { id: settingsFont }
    FontMetrics {
        id: navigationTextMetrics
        font.family: ScreenTools.normalFontFamily
        font.pointSize: ScreenTools.smallFontPointSize
        font.weight: Font.Bold
    }
    TextMetrics {
        id: settingsNumberMetrics
        text: "2147483647"
        font.family: settingsFont.status === FontLoader.Ready ? settingsFont.name : ScreenTools.normalFontFamily
        font.pointSize: ScreenTools.defaultFontPointSize
        font.weight: Font.DemiBold
    }
    TextMetrics {
        id: settingsUnitMetrics
        text: "m"
        font.family: ScreenTools.normalFontFamily
        font.pointSize: ScreenTools.smallFontPointSize
        font.weight: Font.Medium
    }
    FontLoader {
        id: speedNumericFont
        source: "qrc:/Custom/fonts/QGCCameraNumeric-SemiBold.ttf"
    }
    objectName: "settingsPopup"
    parent: QtControls.Overlay.overlay
    // Keep the camera rail accessible whenever a complete form fits on its left.
    width: Math.min(ScreenTools.defaultFontPixelWidth * 48,
                    parent ? Math.max(0, parent.width - edgeMargin * 2) : 384,
                    railSpace >= minimumFormWidth ? railSpace : Infinity)
    y: popupTop
    height: Math.min(preferredHeight,
                     Math.max(0, availableBounds.y + availableBounds.height - popupTop - edgeMargin))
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
        const top = boundsItem ? boundsItem.mapToItem(parent, 0, 0).y : 0
        const bottom = boundsItem ? boundsItem.mapToItem(parent, 0, boundsItem.height).y : parent.height
        availableBounds = Qt.rect(0, Math.max(0, top), parent.width,
                                 Math.max(0, Math.min(parent.height, bottom) - Math.max(0, top)))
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
    onBoundsItemChanged: if (visible) reposition()
    Connections {
        target: root.boundsItem
        function onXChanged() { if (root.visible) root.reposition() }
        function onYChanged() { if (root.visible) root.reposition() }
        function onWidthChanged() { if (root.visible) root.reposition() }
        function onHeightChanged() { if (root.visible) root.reposition() }
    }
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
    background: Rectangle {
        radius: ScreenTools.defaultFontPixelHeight * 0.6
        color: "#b3f8fafb"
        border.color: "#cbd6de"
    }
    enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 120 } }
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: 90 } }

    component Parameter: RoukeCameraParameter {
        hint: showIndex ? qsTr("Index %1–%2").arg(minimum).arg(maximum) : ""
        showReadSupportHint: false
        width: parent.width
        manager: root.manager
        resetSerial: root.resetSerial
        minimumEditorWidth: ScreenTools.defaultFontPixelWidth * 6
        sharedEditorWidth: root.settingsEditorWidth
        sharedActionsWidth: root.parameterActionsWidth
        sharedIndexWidth: root.indexColumnWidth
        controlHeight: root.settingsControlHeight
        actionWidth: root.settingsActionWidth
        horizontalInset: root.rowInset
        columnGap: root.settingsColumnGap
        popupBoundsItem: pageBounds
    }
    component ParameterGroup: Column {
        id: group
        property string title: ""
        default property alias parameters: parameterColumn.data
        width: parent.width
        spacing: ScreenTools.defaultFontPixelHeight * 0.12
        data: [
            Text {
                visible: text.length > 0
                x: root.rowInset
                width: group.width - x * 2
                text: group.title
                color: "#384853"
                font.family: ScreenTools.normalFontFamily
                font.pointSize: ScreenTools.smallFontPointSize
                font.weight: Font.DemiBold
                wrapMode: Text.Wrap
            },
            Column { id: parameterColumn; width: group.width }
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
            color: scrollBar.pressed ? "#384853" : scrollBar.hovered ? "#536878" : "#bdcad2"
        }
        background: Rectangle {
            implicitWidth: 7
            radius: width / 2
            color: "transparent"
        }
    }
    component NavigationButton: QtControls.Button {
        id: navButton
        required property int pageIndex
        required property string iconName
        width: parent.width
        implicitHeight: Math.max(ScreenTools.defaultFontPixelHeight * (root.iconOnlyNavigation ? 1.8 : 2.5),
                                 contentItem.implicitHeight + topPadding + bottomPadding,
                                 ScreenTools.isMobile ? ScreenTools.minTouchPixels * 0.75 : 0)
        padding: ScreenTools.defaultFontPixelHeight * 0.2
        horizontalPadding: ScreenTools.defaultFontPixelHeight * 0.08
        checked: root.selectedPage === pageIndex
        hoverEnabled: true
        onClicked: root.selectedPage = pageIndex
        QtControls.ToolTip.visible: visible && hovered && root.iconOnlyNavigation
        QtControls.ToolTip.text: Accessible.name
        QtControls.ToolTip.delay: 550
        QtControls.ToolTip.timeout: 2000
        background: CameraControlHighlight { id: navHighlight; control: navButton }
        contentItem: ColumnLayout {
            spacing: ScreenTools.defaultFontPixelHeight * 0.1
            CameraControlIcon {
                Layout.alignment: Qt.AlignHCenter
                Layout.preferredWidth: ScreenTools.defaultFontPixelHeight * 1.05
                Layout.preferredHeight: Layout.preferredWidth
                kind: navButton.iconName
                color: navButton.checked ? navHighlight.selectedInk : "#536878"
            }
            Text {
                Layout.fillWidth: true
                visible: !root.iconOnlyNavigation
                text: navButton.text
                color: navButton.checked ? navHighlight.selectedInk : "#536878"
                font.family: ScreenTools.normalFontFamily
                font.pointSize: ScreenTools.smallFontPointSize
                font.weight: navButton.checked ? Font.DemiBold : Font.Medium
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
        readonly property bool routeReady: deviceTarget !== "osdk" || result.routeReady !== false
        readonly property bool checkingRoute: Boolean(root.manager && root.manager.controlAvailable) && !routeReady
        readonly property string syncStatus: result.status || "idle"
        readonly property bool busy: syncStatus === "pending"
        readonly property color statusColor: checkingRoute ? "#536878"
                                             : syncStatus === "success" ? "#187653"
                                             : syncStatus === "failed" ? "#a34049"
                                             : syncStatus === "timeout" || syncStatus === "uncertain" ? "#96621d"
                                             : busy ? "#384853" : "#536878"
        width: parent.width
        implicitHeight: syncContent.implicitHeight + ScreenTools.defaultFontPixelHeight * 0.65
        ColumnLayout {
            id: syncContent
            x: root.rowInset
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
                    color: "#1e303e"
                    font.family: syncFont.status === FontLoader.Ready ? syncFont.name : ScreenTools.normalFontFamily
                    font.pointSize: ScreenTools.defaultFontPointSize
                    font.weight: Font.DemiBold
                    wrapMode: Text.Wrap
                }
                RoukeCameraButton {
                    objectName: "syncTime_" + syncRow.deviceTarget
                    text: qsTr("Sync time")
                    waitingForResult: syncRow.busy
                    showApplyIndicator: true
                    applySucceeded: syncRow.syncStatus === "success"
                    compact: true
                    Layout.alignment: Qt.AlignRight
                    Layout.preferredWidth: Math.min(Math.max(root.parameterActionsWidth, implicitWidth), syncContent.width)
                    Layout.minimumWidth: Layout.preferredWidth
                    Layout.maximumWidth: Layout.preferredWidth
                    Layout.preferredHeight: root.settingsControlHeight
                    Layout.minimumHeight: Layout.preferredHeight
                    Layout.maximumHeight: Layout.preferredHeight
                    enabled: Boolean(root.manager && root.manager.controlAvailable) && syncRow.routeReady && !syncRow.busy
                    onClicked: root.manager.synchronizeTime(syncRow.deviceTarget)
                }
            }
            Text {
                objectName: "timeSyncStatus_" + syncRow.deviceTarget
                Layout.fillWidth: true
                text: syncRow.checkingRoute ? qsTr("Checking payload connection…")
                                         : syncRow.result.message || (syncRow.busy ? qsTr("Waiting for device response") : qsTr("Not synchronized"))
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
                color: "#536878"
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
            anchors.leftMargin: root.rowInset
            anchors.rightMargin: root.rowInset
            height: 1
            color: "#dce4e9"
        }
    }
    component SpeedLimitRow: Item {
        id: speedRow
        required property var fact
        required property string axis
        required property string title
        property bool showSeparator: true
        readonly property bool valid: Boolean(fact && speedEditor.acceptableInput
                                               && speedEditor.text.trim().length
                                               && Number(speedEditor.text) >= Number(fact.min)
                                               && Number(speedEditor.text) <= Number(fact.max))
        readonly property bool modified: Boolean(fact && Number(speedEditor.text) !== Number(fact.rawValue))
        readonly property real buttonWidth: Math.max(root.parameterActionsWidth, speedApply.implicitWidth)
        readonly property bool inlineEditor: speedContent.width >= root.settingsEditorWidth + buttonWidth
                                             + ScreenTools.defaultFontPixelWidth * 7.25 + root.settingsColumnGap * 2
        property var appliedValue: undefined
        objectName: "speedLimit_" + axis
        width: parent.width
        implicitHeight: speedContent.implicitHeight + ScreenTools.defaultFontPixelHeight * 0.4
        function syncValue() { speedEditor.text = fact ? String(fact.rawValue) : "" }
        function applyValue() {
            if (!valid || !modified) return
            const requestedValue = Number(speedEditor.text)
            appliedValue = undefined
            fact.rawValue = requestedValue
            syncValue()
            if (Number(fact.rawValue) === requestedValue) appliedValue = requestedValue
        }
        onFactChanged: { appliedValue = undefined; syncValue() }
        Component.onCompleted: syncValue()
        Connections {
            target: speedRow.fact
            function onRawValueChanged() { speedRow.appliedValue = undefined; speedRow.syncValue() }
        }
        CameraControlFont { id: speedFont }
        ColumnLayout {
            id: speedContent
            x: root.rowInset
            y: ScreenTools.defaultFontPixelHeight * 0.2
            width: parent.width - x * 2
            spacing: ScreenTools.defaultFontPixelHeight * 0.1
            GridLayout {
                id: speedControls
                Layout.fillWidth: true
                columns: speedRow.inlineEditor ? 3 : 2
                columnSpacing: root.settingsColumnGap
                rowSpacing: ScreenTools.defaultFontPixelHeight * 0.2
                Text {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.columnSpan: speedControls.columns === 3 ? 1 : 2
                    text: speedRow.title
                    color: "#1e303e"
                    font.family: speedFont.status === FontLoader.Ready ? speedFont.name : ScreenTools.normalFontFamily
                    font.styleName: ""
                    font.pointSize: ScreenTools.defaultFontPointSize * 0.95
                    font.weight: Font.Medium
                    wrapMode: Text.Wrap
                }
                QtControls.TextField {
                    id: speedEditor
                    objectName: "editor_speed_" + speedRow.axis
                    Accessible.name: speedRow.title
                    Layout.alignment: Qt.AlignRight
                    Layout.fillWidth: !speedRow.inlineEditor
                    Layout.preferredWidth: root.settingsEditorWidth
                    Layout.minimumWidth: speedRow.inlineEditor ? Layout.preferredWidth : ScreenTools.defaultFontPixelWidth * 6
                    Layout.maximumWidth: speedRow.inlineEditor ? Layout.preferredWidth : speedContent.width
                    Layout.preferredHeight: root.settingsControlHeight
                    enabled: Boolean(speedRow.fact)
                    color: "#1e303e"
                    selectionColor: "#d6dde2"
                    selectedTextColor: "#1e303e"
                    font.family: speedNumericFont.status === FontLoader.Ready ? speedNumericFont.name : ScreenTools.normalFontFamily
                    font.styleName: ""
                    font.pointSize: ScreenTools.defaultFontPointSize
                    font.weight: Font.DemiBold
                    font.kerning: false
                    font.letterSpacing: 0
                    horizontalAlignment: TextInput.AlignLeft
                    leftPadding: ScreenTools.defaultFontPixelWidth * 0.6
                    rightPadding: leftPadding
                    hoverEnabled: true
                    inputMethodHints: Qt.ImhDigitsOnly
                    validator: IntValidator {
                        bottom: speedRow.fact ? Number(speedRow.fact.min) : 35
                        top: speedRow.fact ? Number(speedRow.fact.max) : 525
                    }
                    onAccepted: speedRow.applyValue()
                    onTextEdited: speedRow.appliedValue = undefined
                    background: Rectangle {
                        radius: ScreenTools.defaultFontPixelHeight * 0.25
                        color: "#ffffff"
                        border.color: speedEditor.activeFocus ? "#384853" : speedEditor.hovered ? "#93a2ac" : "#cbd6de"
                    }
                }
                RoukeCameraButton {
                    id: speedApply
                    objectName: "apply_speed_" + speedRow.axis
                    Layout.alignment: Qt.AlignRight
                    Layout.preferredWidth: speedRow.buttonWidth
                    Layout.minimumWidth: Layout.preferredWidth
                    Layout.maximumWidth: Layout.preferredWidth
                    Layout.preferredHeight: root.settingsControlHeight
                    text: qsTr("Apply")
                    showApplyIndicator: true
                    applySucceeded: speedRow.valid && !speedRow.modified && speedRow.appliedValue !== undefined
                                    && Number(speedRow.fact.rawValue) === speedRow.appliedValue
                    compact: true
                    enabled: speedRow.valid && speedRow.modified
                    onClicked: speedRow.applyValue()
                }
            }
            Text {
                objectName: "level_speed_" + speedRow.axis
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: speedRow.fact ? qsTr("Current: level %1").arg(Math.floor(Number(speedRow.fact.rawValue) / 35)) : "—"
                color: "#536878"
                font.family: ScreenTools.normalFontFamily
                font.pointSize: ScreenTools.smallFontPointSize
            }
            Text {
                Layout.fillWidth: true
                visible: Boolean(speedRow.fact) && !speedRow.valid
                text: speedRow.fact ? qsTr("Enter a value from %1 to %2").arg(speedRow.fact.min).arg(speedRow.fact.max) : ""
                color: "#a34049"
                font.family: ScreenTools.normalFontFamily
                font.pointSize: ScreenTools.smallFontPointSize
                wrapMode: Text.Wrap
            }
        }
        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.leftMargin: speedContent.x
            anchors.rightMargin: speedContent.x
            height: 1
            color: "#dce4e9"
            visible: speedRow.showSeparator
        }
    }
    component ProgramControlRow: Item {
        id: programRow
        readonly property string status: root.manager ? root.manager.programExitStatus : "idle"
        width: parent.width
        implicitHeight: programContent.implicitHeight + ScreenTools.defaultFontPixelHeight * 0.65
        ColumnLayout {
            id: programContent
            x: root.rowInset
            y: ScreenTools.defaultFontPixelHeight * 0.25
            width: parent.width - x * 2
            spacing: ScreenTools.defaultFontPixelHeight * 0.45
            RoukeCameraButton {
                objectName: "exitPayloadProgramButton"
                Layout.alignment: Qt.AlignLeft
                Layout.preferredWidth: Math.min(Math.max(root.parameterActionsWidth, implicitWidth), programContent.width)
                Layout.minimumWidth: Layout.preferredWidth
                Layout.maximumWidth: Layout.preferredWidth
                Layout.preferredHeight: root.settingsControlHeight
                Layout.minimumHeight: Layout.preferredHeight
                Layout.maximumHeight: Layout.preferredHeight
                text: programRow.status === "pending" ? qsTr("Exiting…") : qsTr("Exit program")
                iconName: "power"
                compact: true
                enabled: Boolean(root.manager && root.manager.controlAvailable) && !root.manager.pending
                onClicked: root.manager.exitPayloadProgram()
            }
            Text {
                objectName: "programExitStatus"
                Layout.fillWidth: true
                visible: programRow.status !== "idle"
                text: programRow.status === "pending" ? qsTr("Waiting for payload response")
                      : programRow.status === "success" ? qsTr("Exit command acknowledged")
                      : programRow.status === "failed" ? qsTr("Exit command failed")
                      : programRow.status === "timeout" ? qsTr("No response received. Check the device backend.")
                      : programRow.status === "uncertain" ? qsTr("Exit result unconfirmed. Check the device backend.") : ""
                color: programRow.status === "success" ? "#187653"
                       : programRow.status === "failed" ? "#a34049"
                       : programRow.status === "pending" ? "#384853" : "#96621d"
                font.family: ScreenTools.normalFontFamily
                font.pointSize: ScreenTools.smallFontPointSize
                wrapMode: Text.Wrap
            }
        }
    }
    contentItem: ColumnLayout {
        clip: true
        spacing: ScreenTools.defaultFontPixelHeight * 0.3
        RowLayout {
            id: settingsHeader
            Layout.fillWidth: true
            Layout.leftMargin: ScreenTools.defaultFontPixelWidth * 0.6
            spacing: ScreenTools.defaultFontPixelWidth
            Text {
                Layout.fillWidth: true
                text: qsTr("Payload settings")
                color: "#1e303e"
                font.family: ScreenTools.normalFontFamily
                font.pointSize: ScreenTools.defaultFontPointSize
                font.weight: Font.DemiBold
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
        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: "#dce4e9" }
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: ScreenTools.defaultFontPixelWidth
            Item {
                Layout.preferredWidth: root.iconOnlyNavigation ? root.iconColumnWidth : root.navigationWidth
                Layout.minimumWidth: Layout.preferredWidth
                Layout.maximumWidth: Layout.preferredWidth
                Layout.fillHeight: true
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
                    clip: true
                    contentWidth: width
                    contentHeight: navigationColumn.implicitHeight
                    boundsBehavior: Flickable.StopAtBounds
                    flickableDirection: Flickable.VerticalFlick
                    QtControls.ScrollBar.vertical: ParameterScrollBar {}
                    Column {
                        id: navigationColumn
                        width: parent.width
                        spacing: ScreenTools.defaultFontPixelHeight * 0.15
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
                            pageIndex: 3; iconName: "control"
                            text: qsTr("Control")
                            Accessible.name: qsTr("Control")
                        }
                    }
                }
            }
            Item {
                id: pageBounds
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumWidth: 0
                StackLayout {
                    anchors.fill: parent
                    currentIndex: root.selectedPage
                    Flickable {
                        id: cameraScroll
                        objectName: "cameraSettingsScroll"
                        onContentYChanged: if (root.visible) ++root.resetSerial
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
                            width: Math.max(0, parent.width - root.pageGutter)
                            spacing: root.groupSpacing
                            ParameterGroup {
                                title: qsTr("EXPOSURE & COLOR")
                                Parameter {
                                    id: isoParameter
                                    parameterKey: "iso"
                                    title: qsTr("ISO")
                                    minimum: 0; maximum: 34; readable: true
                                    syncReportedValueToDraft: false
                                    showIndex: true
                                }
                                Parameter {
                                    id: whiteBalanceParameter
                                    parameterKey: "whiteBalance"
                                    title: qsTr("White balance")
                                    minimum: 0; maximum: 14; readable: true
                                    showIndex: true
                                }
                                Parameter {
                                    id: shutterSpeedParameter
                                    parameterKey: "shutterSpeed"
                                    title: qsTr("Shutter speed")
                                    minimum: 0x34; maximum: 0x36
                                    defaultValue: 0x34
                                    options: [ { text: "1/4000", value: 0x34 },
                                               { text: "1/6000", value: 0x35 },
                                               { text: "1/8000", value: 0x36 } ]
                                    showIndex: true
                                }
                                Parameter {
                                    id: apertureParameter
                                    parameterKey: "aperture"
                                    showSeparator: false
                                    title: qsTr("Aperture")
                                    minimum: 0; maximum: 22
                                    defaultValue: 6
                                    rowsBelow: 3
                                    scrollContainer: cameraScroll
                                    options: [ { text: "F/1.8", value: 0 },  { text: "F/2", value: 1 },
                                               { text: "F/2.2", value: 2 },  { text: "F/2.5", value: 3 },
                                               { text: "F/2.8", value: 4 },  { text: "F/3.2", value: 5 },
                                               { text: "F/3.5", value: 6 },  { text: "F/4", value: 7 },
                                               { text: "F/4.5", value: 8 },  { text: "F/5", value: 9 },
                                               { text: "F/5.6", value: 10 }, { text: "F/6.3", value: 11 },
                                               { text: "F/7.1", value: 12 }, { text: "F/8", value: 13 },
                                               { text: "F/9", value: 14 },   { text: "F/10", value: 15 },
                                               { text: "F/11", value: 16 },  { text: "F/13", value: 17 },
                                               { text: "F/14", value: 18 },  { text: "F/16", value: 19 },
                                               { text: "F/18", value: 20 },  { text: "F/20", value: 21 },
                                               { text: "F/22", value: 22 } ]
                                    showIndex: true
                                }
                            }
                            ParameterGroup {
                                title: qsTr("FOCUS & LENS")
                                Parameter {
                                    id: focusModeParameter
                                    parameterKey: "focusMode"
                                    title: qsTr("Focus mode")
                                    minimum: 0; maximum: 4
                                    defaultValue: 4
                                    options: [ { text: "AF-S", value: 0 }, { text: "AF-A", value: 1 },
                                               { text: "AF-C", value: 2 }, { text: "DMF", value: 3 }, { text: "MF", value: 4 } ]
                                    showIndex: true
                                }
                                Parameter {
                                    id: focusValueParameter
                                    parameterKey: "focusValue"
                                    showSeparator: false
                                    title: qsTr("Focus value")
                                    readable: true
                                }
                            }
                            ParameterGroup {
                                title: qsTr("IMAGE OUTPUT")
                                Parameter {
                                    id: imageQualityParameter
                                    parameterKey: "imageQuality"
                                    title: qsTr("Image quality")
                                    minimum: 1; maximum: 4
                                    options: [ { text: qsTr("Light"), value: 1 }, { text: qsTr("Standard"), value: 2 },
                                               { text: qsTr("Fine"), value: 3 }, { text: qsTr("Extra fine"), value: 4 } ]
                                    showIndex: true
                                }
                                Parameter {
                                    id: imageSizeParameter
                                    parameterKey: "imageSize"
                                    showSeparator: false
                                    title: qsTr("Image size")
                                    minimum: 0; maximum: 3; readable: true
                                    options: [ { text: qsTr("Large"), value: 0 }, { text: qsTr("Medium"), value: 1 },
                                               { text: qsTr("Small"), value: 2 }, { text: "VGA", value: 3 } ]
                                    showIndex: true
                                }
                            }

                        }
                    }
                    Flickable {
                        id: rangeScroll
                        objectName: "rangeSettingsScroll"
                        onContentYChanged: if (root.visible) ++root.resetSerial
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
                            width: Math.max(0, parent.width - root.pageGutter)
                            spacing: root.groupSpacing
                            ParameterGroup {
                                objectName: "tofDistanceCard"
                                Item {
                                    id: tofRow
                                    readonly property real inset: ScreenTools.defaultFontPixelHeight * 0.22
                                    width: parent.width
                                    implicitHeight: inset * 2 + (photoModeParameter.inlineEditorLayout
                                        ? Math.max(root.settingsControlHeight, tofTitle.implicitHeight)
                                        : tofTitle.implicitHeight + ScreenTools.defaultFontPixelHeight * 0.15 + root.settingsControlHeight)
                                    Text {
                                        id: tofTitle
                                        objectName: "tofDistanceLabel"
                                        x: photoModeParameter.horizontalInset
                                        y: tofRow.inset + (photoModeParameter.inlineEditorLayout
                                            ? Math.max(0, (root.settingsControlHeight - implicitHeight) / 2) : 0)
                                        width: photoModeParameter.inlineEditorLayout
                                            ? photoModeParameter.editorOffset - x - root.settingsColumnGap
                                            : parent.width - x * 2
                                        text: qsTr("TOF live distance")
                                        color: "#1e303e"
                                        font.family: settingsFont.status === FontLoader.Ready ? settingsFont.name : ScreenTools.normalFontFamily
                                        font.pointSize: ScreenTools.defaultFontPointSize * 0.95
                                        font.weight: Font.Medium
                                        wrapMode: Text.Wrap
                                    }
                                    Rectangle {
                                        objectName: "tofDistanceSurface"
                                        x: photoModeParameter.editorOffset
                                        y: tofRow.inset + (photoModeParameter.inlineEditorLayout ? 0
                                            : tofTitle.implicitHeight + ScreenTools.defaultFontPixelHeight * 0.15)
                                        width: photoModeParameter.actualEditorWidth
                                        height: root.settingsControlHeight
                                        radius: ScreenTools.defaultFontPixelHeight * 0.25
                                        color: "#ffffff"
                                        border.color: "#cbd6de"
                                        Text {
                                            id: tofValue
                                            objectName: "tofDistanceValue"
                                            anchors.left: parent.left
                                            anchors.leftMargin: ScreenTools.defaultFontPixelWidth * 0.6
                                            anchors.right: tofUnit.left
                                            anchors.rightMargin: ScreenTools.defaultFontPixelWidth * 0.8
                                            anchors.top: parent.top
                                            anchors.bottom: parent.bottom
                                            text: root.manager && root.manager.tofDistanceKnown
                                                  ? String(root.manager.tofDistanceMeters) : ""
                                            color: "#1e303e"
                                            font.family: settingsFont.status === FontLoader.Ready ? settingsFont.name : ScreenTools.normalFontFamily
                                            font.pointSize: ScreenTools.defaultFontPointSize
                                            font.weight: Font.DemiBold
                                            fontSizeMode: Text.HorizontalFit
                                            minimumPointSize: ScreenTools.smallFontPointSize
                                            horizontalAlignment: Text.AlignLeft
                                            verticalAlignment: Text.AlignVCenter
                                        }
                                        Text {
                                            id: tofUnit
                                            objectName: "tofDistanceUnit"
                                            anchors.right: parent.right
                                            anchors.rightMargin: ScreenTools.defaultFontPixelWidth * 0.6
                                            anchors.verticalCenter: parent.verticalCenter
                                            visible: Boolean(root.manager && root.manager.tofDistanceKnown)
                                            text: "m"
                                            color: "#536878"
                                            font.family: ScreenTools.normalFontFamily
                                            font.pointSize: ScreenTools.smallFontPointSize
                                            font.weight: Font.Medium
                                        }
                                    }
                                }
                            }
                            ParameterGroup {
                                title: qsTr("TRIGGER CONTROL")
                                Parameter {
                                    id: photoModeParameter
                                    parameterKey: "photoMode"
                                    title: qsTr("Photo mode")
                                    minimum: 0; maximum: 1
                                    defaultValue: 0
                                    showReadSupportHint: false
                                    options: [ { text: qsTr("Manual capture"), value: 0 },
                                               { text: qsTr("TOF capture"), value: 1 } ]
                                }
                                Parameter {
                                    id: triggerPhotoParameter
                                    parameterKey: "triggerPhoto"
                                    showSeparator: false
                                    title: qsTr("Trigger capture")
                                    minimum: 0; maximum: 1
                                    defaultValue: 0
                                    showReadSupportHint: false
                                    options: [ { text: qsTr("Off"), value: 0 }, { text: qsTr("On"), value: 1 } ]
                                    Connections {
                                        target: root.manager
                                        function onPhotoCaptureCompleted() { triggerPhotoParameter.resetToConfirmedValue() }
                                    }
                                }
                            }
                            ParameterGroup {
                                title: qsTr("DISTANCE PARAMETERS")
                                Parameter {
                                    id: distanceThresholdParameter
                                    parameterKey: "distanceThreshold"
                                    showSeparator: false
                                    title: qsTr("Trigger distance threshold")
                                    // M400 3.1.8 carries distance_cm. The editor displays metres.
                                    minimum: 2001; maximum: 15000
                                    defaultValue: 8000
                                    decimalPlaces: 2
                                    unit: "m"
                                    showIndex: true
                                    hint: qsTr("Index > 20 m")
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
                            width: Math.max(0, parent.width - root.pageGutter)
                            spacing: root.groupSpacing
                            ParameterGroup {
                                objectName: "timeSyncGroup"
                                title: qsTr("Ground station time")
                                Item {
                                    width: parent.width
                                    implicitHeight: timeSource.implicitHeight + ScreenTools.defaultFontPixelHeight * 0.5
                                    ColumnLayout {
                                        id: timeSource
                                        x: root.rowInset
                                        y: ScreenTools.defaultFontPixelHeight * 0.2
                                        width: parent.width - x * 2
                                        spacing: ScreenTools.defaultFontPixelHeight * 0.2
                                        Text {
                                            objectName: "timeSyncLocalClock"
                                            Layout.fillWidth: true
                                            text: Qt.formatDateTime(root.localClock, "yyyy-MM-dd HH:mm:ss t")
                                            color: "#1e303e"
                                            font.family: ScreenTools.normalFontFamily
                                            font.pointSize: ScreenTools.smallFontPointSize
                                            font.weight: Font.DemiBold
                                            wrapMode: Text.Wrap
                                        }
                                        Text {
                                            Layout.fillWidth: true
                                            text: qsTr("Each device is synchronized once per online cycle. You can synchronize again here.")
                                            color: "#536878"
                                            font.family: ScreenTools.normalFontFamily
                                            font.pointSize: ScreenTools.smallFontPointSize
                                            wrapMode: Text.Wrap
                                        }
                                    }
                                }
                                TimeSyncRow { deviceTarget: "osdk"; title: qsTr("Onboard computer") }
                                TimeSyncRow { deviceTarget: "psdk"; title: qsTr("Payload device"); showSeparator: false }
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
                            width: Math.max(0, parent.width - root.pageGutter)
                            spacing: root.groupSpacing
                            ParameterGroup {
                                title: qsTr("Gimbal speed")
                                SpeedLimitRow {
                                    fact: root.gimbalControlSettings ? root.gimbalControlSettings.roukeYawSpeedLimit : null
                                    axis: "yaw"
                                    title: qsTr("Maximum yaw speed")
                                }
                                SpeedLimitRow {
                                    fact: root.gimbalControlSettings ? root.gimbalControlSettings.roukePitchSpeedLimit : null
                                    axis: "pitch"
                                    title: qsTr("Maximum pitch speed")
                                }
                                SpeedLimitRow {
                                    fact: root.gimbalControlSettings ? root.gimbalControlSettings.roukeRollSpeedLimit : null
                                    axis: "roll"
                                    title: qsTr("Maximum roll speed")
                                    showSeparator: false
                                }
                                Text {
                                    x: root.rowInset
                                    width: parent.width - x * 2
                                    bottomPadding: ScreenTools.defaultFontPixelHeight * 0.4
                                    text: qsTr("35–525 · 35 per level")
                                    color: "#536878"
                                    font.family: ScreenTools.normalFontFamily
                                    font.pointSize: ScreenTools.smallFontPointSize
                                    wrapMode: Text.Wrap
                                }
                            }
                            ParameterGroup {
                                title: qsTr("Payload device")
                                ProgramControlRow { }
                            }
                        }
                    }
                }
            }
        }
        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: "#dce4e9" }
        RowLayout {
            id: settingsFooter
            Layout.fillWidth: true
            Layout.leftMargin: ScreenTools.defaultFontPixelWidth * 0.6
            spacing: ScreenTools.defaultFontPixelWidth
            readonly property string centerStatus: root.manager ? root.manager.gimbalCenterStatus : "idle"
            readonly property bool waiting: Boolean(root.manager && root.manager.pending) || centerStatus === "pending"
            readonly property bool unconfirmed: Boolean(root.manager && root.manager.lastError)
                || (root.connected && (centerStatus === "timeout" || centerStatus === "failed"))
            Rectangle {
                implicitWidth: 7; implicitHeight: 7; radius: 4
                color: settingsFooter.waiting || settingsFooter.unconfirmed ? "#96621d"
                      : root.connected ? "#187653" : "#8795a3"
            }
            Text {
                objectName: "settingsStatusText"
                Layout.fillWidth: true
                text: settingsFooter.waiting ? qsTr("Waiting for acknowledgement…")
                      : root.manager && root.manager.lastError ? qsTr("Command not confirmed")
                      : root.connected && settingsFooter.centerStatus === "success" ? qsTr("Center command acknowledged")
                      : root.connected && settingsFooter.centerStatus === "timeout" ? qsTr("No center acknowledgement")
                      : root.connected && settingsFooter.centerStatus === "failed" ? qsTr("Center command not confirmed")
                      : root.connected ? qsTr("Payload connected") : qsTr("Awaiting payload response")
                color: settingsFooter.unconfirmed && !settingsFooter.waiting ? "#855313"
                       : root.connected && settingsFooter.centerStatus === "success" && !settingsFooter.waiting
                         ? "#23835f" : "#536878"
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
