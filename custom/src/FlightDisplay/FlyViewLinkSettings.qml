/****************************************************************************
 * Flight-view link profiles and video URLs with compact vertical navigation.
 ****************************************************************************/
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls as QtControls
import QGroundControl.ScreenTools

QtControls.Popup {
    id: root
    required property var manager
    property var primaryVideoFact: null
    property var secondaryVideoFact: null
    property Item anchorItem
    property Item boundsItem
    property Item toggleItem
    property int selectedPage: 0
    readonly property Item viewportItem: QtControls.Overlay.overlay
    property point anchorPosition: Qt.point(0, 0)
    property point parentOrigin: Qt.point(0, 0)
    property rect availableBounds: Qt.rect(0, 0, viewportItem ? viewportItem.width : 400,
                                         viewportItem ? viewportItem.height : 600)
    readonly property real inset: ScreenTools.defaultFontPixelHeight * 0.4
    readonly property real controlHeight: Math.max(ScreenTools.defaultFontPixelHeight * 1.8,
        ScreenTools.isMobile ? ScreenTools.minTouchPixels * 0.75 : 0)
    readonly property bool iconOnlyNavigation: viewportItem
        ? viewportItem.width < ScreenTools.defaultFontPixelWidth * 32 : false
    readonly property real navigationWidth: Math.max(ScreenTools.defaultFontPixelWidth * 5.5,
        navigationTextMetrics.advanceWidth(qsTr("Comms")) + inset,
        navigationTextMetrics.advanceWidth(qsTr("Video")) + inset)
    readonly property bool switching: Boolean(manager && manager.switching)
    readonly property real popupTop: Math.max(availableBounds.y + inset,
        Math.min(anchorPosition.y, availableBounds.y + availableBounds.height
                 - Math.min(ScreenTools.defaultFontPixelHeight * 10, availableBounds.height) - inset))
    readonly property real popupLeft: Math.max(inset,
        Math.min(viewportItem ? viewportItem.width - width - inset : inset,
                 anchorPosition.x - width - inset))
    objectName: "linkSettingsPopup"
    parent: toggleItem || viewportItem
    width: Math.min(ScreenTools.defaultFontPixelWidth * 40,
                    viewportItem ? Math.max(0, viewportItem.width - inset * 2) : 320)
    height: Math.min(contentColumn.implicitHeight + padding * 2,
                     Math.max(0, availableBounds.y + availableBounds.height - popupTop - inset))
    x: popupLeft - parentOrigin.x
    y: popupTop - parentOrigin.y
    padding: inset
    modal: false
    dim: false
    focus: true
    closePolicy: QtControls.Popup.CloseOnEscape
                 | (toggleItem ? QtControls.Popup.CloseOnPressOutsideParent : QtControls.Popup.CloseOnPressOutside)
    z: 110

    function reposition() {
        if (!viewportItem) return
        anchorPosition = anchorItem ? anchorItem.mapToItem(viewportItem, 0, 0)
                                    : Qt.point(viewportItem.width, inset)
        parentOrigin = parent ? parent.mapToItem(viewportItem, 0, 0) : Qt.point(0, 0)
        const top = boundsItem ? boundsItem.mapToItem(viewportItem, 0, 0).y : 0
        const bottom = boundsItem ? boundsItem.mapToItem(viewportItem, 0, boundsItem.height).y : viewportItem.height
        availableBounds = Qt.rect(0, Math.max(0, top), viewportItem.width,
                                 Math.max(0, Math.min(viewportItem.height, bottom) - Math.max(0, top)))
    }
    function finishVideoEdits() {
        if (primaryUrl) {
            primaryUrl.commitEdit()
            primaryUrl.focus = false
        }
        if (secondaryUrl) {
            secondaryUrl.commitEdit()
            secondaryUrl.focus = false
        }
    }
    function showPage(page) {
        selectedPage = page
        settingsScroll.contentY = 0
        reposition()
        open()
    }
    onSelectedPageChanged: {
        finishVideoEdits()
        settingsScroll.contentY = 0
    }
    onAboutToHide: finishVideoEdits()
    onOpened: reposition()
    onAnchorItemChanged: if (visible) reposition()
    onBoundsItemChanged: if (visible) reposition()
    onParentChanged: if (visible) reposition()
    Connections {
        target: root.viewportItem
        function onWidthChanged() { if (root.visible) root.reposition() }
        function onHeightChanged() { if (root.visible) root.reposition() }
    }
    Connections {
        target: root.anchorItem
        function onXChanged() { if (root.visible) root.reposition() }
        function onYChanged() { if (root.visible) root.reposition() }
    }
    Connections {
        target: root.toggleItem
        function onXChanged() { if (root.visible) root.reposition() }
        function onYChanged() { if (root.visible) root.reposition() }
    }
    Connections {
        target: root.boundsItem
        function onHeightChanged() { if (root.visible) root.reposition() }
        function onYChanged() { if (root.visible) root.reposition() }
    }
    FontMetrics {
        id: navigationTextMetrics
        font.family: ScreenTools.normalFontFamily
        font.pointSize: ScreenTools.smallFontPointSize
        font.weight: Font.Bold
    }
    background: Rectangle {
        color: "#ccf5f7fa"
        radius: ScreenTools.defaultFontPixelHeight * 0.4
        border.color: "#aab9c5"
    }
    enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 100 } }
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: 90 } }

    component NavigationButton: QtControls.Button {
        id: navigationButton
        required property int pageIndex
        required property string iconName
        width: parent.width
        implicitHeight: Math.max(ScreenTools.defaultFontPixelHeight * (root.iconOnlyNavigation ? 1.8 : 2.45),
                                 contentItem.implicitHeight + padding * 2, root.controlHeight)
        padding: ScreenTools.defaultFontPixelHeight * 0.2
        checked: root.selectedPage === pageIndex
        hoverEnabled: true
        Accessible.name: text
        onClicked: root.selectedPage = pageIndex
        QtControls.ToolTip.visible: visible && hovered && root.iconOnlyNavigation
        QtControls.ToolTip.text: text
        QtControls.ToolTip.delay: 550
        QtControls.ToolTip.timeout: 2000
        background: Rectangle {
            radius: ScreenTools.defaultFontPixelHeight * 0.45
            color: navigationButton.down ? "#80c9dfe8" : navigationButton.checked ? "#75ffffff"
                   : navigationButton.hovered ? "#55d6e3ec" : "transparent"
            border.width: navigationButton.visualFocus ? 1 : 0
            border.color: "#176b83"
            Rectangle {
                visible: navigationButton.checked
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                width: 3
                height: parent.height * 0.32
                radius: 1.5
                color: "#176b83"
            }
        }
        contentItem: ColumnLayout {
            spacing: ScreenTools.defaultFontPixelHeight * 0.1
            CameraControlIcon {
                Layout.alignment: Qt.AlignHCenter
                Layout.preferredWidth: ScreenTools.defaultFontPixelHeight * 1.15
                Layout.preferredHeight: ScreenTools.defaultFontPixelHeight * 1.15
                kind: navigationButton.iconName
                color: navigationButton.checked ? "#155b70" : "#536777"
            }
            Text {
                Layout.fillWidth: true
                visible: !root.iconOnlyNavigation
                text: navigationButton.text
                color: navigationButton.checked ? "#153f50" : "#536777"
                font.family: ScreenTools.normalFontFamily
                font.pointSize: ScreenTools.smallFontPointSize
                font.weight: navigationButton.checked ? Font.Bold : Font.Medium
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
            }
        }
    }
    component ProfileButton: QtControls.Button {
        id: option
        required property string profile
        required property string label
        required property string address
        readonly property bool selected: Boolean(root.manager && root.manager.selectedProfile === profile)
        width: parent.width
        implicitHeight: optionContent.implicitHeight + padding * 2
        padding: root.inset
        enabled: Boolean(root.manager && !root.switching)
        opacity: enabled ? 1 : 0.55
        hoverEnabled: true
        Accessible.name: label + " " + address
        onClicked: root.manager.selectProfile(profile)
        background: Rectangle {
            radius: ScreenTools.defaultFontPixelHeight * 0.3
            color: option.down ? "#90c5e1e9" : option.selected ? "#65dcecf2" : "#25ffffff"
            border.color: option.selected ? "#43849a" : "#90aab8c2"
        }
        contentItem: ColumnLayout {
            id: optionContent
            spacing: ScreenTools.defaultFontPixelHeight * 0.15
            RowLayout {
                Layout.fillWidth: true
                Text {
                    Layout.fillWidth: true
                    text: option.label
                    color: "#152733"
                    font.family: ScreenTools.normalFontFamily
                    font.pointSize: ScreenTools.defaultFontPointSize
                    font.weight: Font.DemiBold
                }
                Rectangle {
                    Layout.preferredWidth: 6
                    Layout.preferredHeight: 6
                    radius: 3
                    color: !option.selected ? "#9aa8b2" : root.manager.connected ? "#23835f" : "#176b83"
                }
                Text {
                    text: option.selected ? qsTr("Selected") : qsTr("Connect")
                    color: option.selected ? "#176b83" : "#536777"
                    font.family: ScreenTools.normalFontFamily
                    font.pointSize: ScreenTools.smallFontPointSize
                }
            }
            Text {
                Layout.fillWidth: true
                text: option.address
                color: "#3d5262"
                font.family: ScreenTools.normalFontFamily
                font.pointSize: ScreenTools.smallFontPointSize
                wrapMode: Text.WrapAnywhere
            }
        }
    }
    component VideoUrlField: QtControls.TextField {
        id: field
        required property var fact
        property bool dirty: false
        property string draft: ""
        width: parent.width
        implicitHeight: root.controlHeight
        enabled: Boolean(fact)
        color: "#152733"
        selectionColor: "#b5dce8"
        selectedTextColor: "#152733"
        font.family: ScreenTools.normalFontFamily
        font.pointSize: ScreenTools.smallFontPointSize
        selectByMouse: true
        inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
        leftPadding: root.inset
        rightPadding: root.inset
        verticalAlignment: TextInput.AlignVCenter
        Binding {
            target: field
            property: "text"
            value: field.fact ? String(field.fact.rawValue) : ""
            when: !field.activeFocus || !field.dirty
            restoreMode: Binding.RestoreNone
        }
        onTextEdited: {
            draft = text
            dirty = Boolean(fact && text !== String(fact.rawValue))
        }
        onTextChanged: if (!activeFocus) cursorPosition = 0
        onActiveFocusChanged: if (!activeFocus) cursorPosition = 0
        function commitEdit() {
            if (!dirty) return
            const value = draft.trim()
            if (fact && String(fact.rawValue) !== value) fact.rawValue = value
            dirty = false
        }
        onEditingFinished: commitEdit()
        background: Rectangle {
            radius: ScreenTools.defaultFontPixelHeight * 0.3
            color: "#ccf7fafc"
            border.color: field.activeFocus ? "#43849a" : "#b8c6cf"
        }
    }

    contentItem: ColumnLayout {
        id: contentColumn
        spacing: root.inset
        RowLayout {
            Layout.fillWidth: true
            Layout.minimumHeight: implicitHeight
            Text {
                Layout.fillWidth: true
                text: root.selectedPage === 0 ? qsTr("Communication link") : qsTr("Video link")
                color: "#152733"
                font.family: ScreenTools.normalFontFamily
                font.pointSize: ScreenTools.defaultFontPointSize
                font.weight: Font.Bold
                wrapMode: Text.Wrap
            }
            CameraControlButton {
                objectName: "closeLinkSettings"
                implicitWidth: root.controlHeight
                implicitHeight: root.controlHeight
                iconName: "close"
                text: qsTr("Close settings")
                onClicked: root.close()
            }
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 0
            Layout.preferredHeight: Math.max(navigationColumn.implicitHeight + root.inset * 0.5, settingsScroll.contentHeight)
            spacing: root.inset
            Rectangle {
                Layout.preferredWidth: root.navigationWidth
                Layout.minimumWidth: Layout.preferredWidth
                Layout.maximumWidth: Layout.preferredWidth
                Layout.fillHeight: true
                radius: ScreenTools.defaultFontPixelHeight * 0.45
                color: "#45dce7ed"
                Flickable {
                    anchors.fill: parent
                    anchors.margins: root.inset * 0.25
                    contentWidth: width
                    contentHeight: navigationColumn.implicitHeight
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    flickableDirection: Flickable.VerticalFlick
                    Column {
                        id: navigationColumn
                        width: parent.width
                        spacing: root.inset * 0.4
                        NavigationButton {
                            objectName: "communicationLinkButton"
                            pageIndex: 0
                            iconName: "communication"
                            text: qsTr("Comms")
                        }
                        NavigationButton {
                            objectName: "videoLinkButton"
                            pageIndex: 1
                            iconName: "videoLink"
                            text: qsTr("Video")
                        }
                    }
                }
            }
            Flickable {
                id: settingsScroll
                objectName: "linkSettingsScroll"
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumWidth: 0
                contentWidth: width
                contentHeight: root.selectedPage === 0 ? communicationColumn.implicitHeight : videoColumn.implicitHeight
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                flickableDirection: Flickable.VerticalFlick
                QtControls.ScrollBar.vertical: QtControls.ScrollBar { policy: QtControls.ScrollBar.AsNeeded }
                Column {
                    id: communicationColumn
                    width: settingsScroll.width
                    visible: root.selectedPage === 0
                    spacing: root.inset
                    ProfileButton {
                        objectName: "localLinkProfile"
                        profile: "local"
                        label: "local"
                        address: "192.168.144.125:14550"
                    }
                    ProfileButton {
                        objectName: "cellularLinkProfile"
                        profile: "cellular"
                        label: "4G"
                        address: "119.45.168.211:62154"
                    }
                    Text {
                        objectName: "linkConnectionStatus"
                        width: parent.width
                        text: root.manager ? root.manager.statusText : qsTr("Link unavailable")
                        color: root.manager && root.manager.connected ? "#23835f" : "#536777"
                        font.family: ScreenTools.normalFontFamily
                        font.pointSize: ScreenTools.smallFontPointSize
                        wrapMode: Text.Wrap
                    }
                }
                Column {
                    id: videoColumn
                    width: settingsScroll.width
                    visible: root.selectedPage === 1
                    spacing: root.inset
                    Text {
                        width: parent.width
                        text: qsTr("RTSP URL 1")
                        color: "#152733"
                        font.family: ScreenTools.normalFontFamily
                        font.pointSize: ScreenTools.smallFontPointSize
                        font.weight: Font.Bold
                    }
                    VideoUrlField {
                        id: primaryUrl
                        objectName: "primaryVideoUrlEditor"
                        fact: root.primaryVideoFact
                        Accessible.name: qsTr("RTSP URL 1")
                    }
                    Text {
                        width: parent.width
                        text: qsTr("RTSP URL 2")
                        color: "#152733"
                        font.family: ScreenTools.normalFontFamily
                        font.pointSize: ScreenTools.smallFontPointSize
                        font.weight: Font.Bold
                    }
                    VideoUrlField {
                        id: secondaryUrl
                        objectName: "secondaryVideoUrlEditor"
                        fact: root.secondaryVideoFact
                        Accessible.name: qsTr("RTSP URL 2")
                    }
                }
            }
        }
    }
}
