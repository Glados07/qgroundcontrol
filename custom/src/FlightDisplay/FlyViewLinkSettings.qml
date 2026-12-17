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
    property string editingProfile: ""
    readonly property Item viewportItem: QtControls.Overlay.overlay
    property point anchorPosition: Qt.point(0, 0)
    property point parentOrigin: Qt.point(0, 0)
    property rect availableBounds: Qt.rect(0, 0, viewportItem ? viewportItem.width : 400,
                                         viewportItem ? viewportItem.height : 600)
    readonly property real unit: ScreenTools.defaultFontPixelHeight
    readonly property real inset: iconOnlyNavigation ? 4 : unit * 0.4
    readonly property real controlHeight: Math.max(unit * 1.65,
        ScreenTools.isMobile ? ScreenTools.minTouchPixels * 0.75 : 0)
    readonly property bool iconOnlyNavigation: (viewportItem && viewportItem.width < ScreenTools.defaultFontPixelWidth * 42)
                                               || availableBounds.height < unit * 9
    readonly property bool compactHeight: availableBounds.height < unit * 16.5
    readonly property real railSpace: Math.max(0, anchorPosition.x - inset * 2)
    readonly property real navigationWidth: iconOnlyNavigation
        ? Math.max(unit * 1.8, ScreenTools.isMobile ? ScreenTools.minTouchPixels : 0)
        : Math.ceil(Math.max(ScreenTools.defaultFontPixelWidth * 6.8,
                            Math.max(commsButton.labelWidth, videoButton.labelWidth) + unit * 0.7))
    readonly property color ink: "#1e303e"
    readonly property color secondaryInk: "#536878"
    readonly property color accent: "#25343e"
    readonly property color divider: "#dce4e9"
    readonly property color outline: "#cbd6de"
    readonly property bool switching: Boolean(manager && manager.switching)
    readonly property string pendingProfile: manager ? manager.pendingProfile : ""
    readonly property color linkStatusColor: manager && manager.switchFailed ? "#984516"
                                             : switching ? accent
                                             : manager && manager.connected ? "#187653" : secondaryInk
    readonly property real popupTop: Math.max(availableBounds.y + inset,
        Math.min(anchorPosition.y, availableBounds.y + availableBounds.height
                 - Math.min(unit * 10, availableBounds.height) - inset))
    readonly property real popupLeft: Math.max(inset,
        Math.min(viewportItem ? viewportItem.width - width - inset : inset,
                 anchorPosition.x - width - inset))
    objectName: "linkSettingsPopup"
    parent: toggleItem || viewportItem
    // Keep the link toggle accessible whenever the form fits to its left.
    width: Math.min(ScreenTools.defaultFontPixelWidth * 46,
                    viewportItem ? Math.max(0, viewportItem.width - inset * 2) : 368,
                    railSpace >= ScreenTools.defaultFontPixelWidth * 24 ? railSpace : Infinity)
    height: Math.min(Math.ceil(contentColumn.implicitHeight + padding * 2),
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
        editingProfile = ""
        finishVideoEdits()
        settingsScroll.contentY = 0
    }
    onAboutToHide: {
        editingProfile = ""
        finishVideoEdits()
    }
    onSwitchingChanged: if (switching) editingProfile = ""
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

    background: Rectangle {
        color: "#b3f8fafb"
        radius: root.unit * 0.6
        border.color: root.outline
    }
    enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 100 } }
    // The link button uses visible to toggle this popup. An exit animation leaves it
    // visible during the fade and consumes a quick second press as another close.
    exit: null

    component NavigationButton: QtControls.Button {
        id: navigationButton
        required property int pageIndex
        required property string iconName
        readonly property real labelWidth: navigationLabel.implicitWidth
        width: parent.width
        implicitHeight: Math.max(root.unit * (root.iconOnlyNavigation ? 1.8 : 2.5),
                                 contentItem.implicitHeight + padding * 2, root.controlHeight)
        padding: root.unit * 0.2
        horizontalPadding: root.unit * 0.08
        checked: root.selectedPage === pageIndex
        hoverEnabled: true
        Accessible.name: text
        onClicked: root.selectedPage = pageIndex
        QtControls.ToolTip.visible: visible && hovered && root.iconOnlyNavigation
        QtControls.ToolTip.text: text
        QtControls.ToolTip.delay: 550
        QtControls.ToolTip.timeout: 2000
        background: CameraControlHighlight { id: navHighlight; control: navigationButton }
        contentItem: ColumnLayout {
            spacing: root.unit * 0.1
            CameraControlIcon {
                Layout.alignment: Qt.AlignHCenter
                Layout.preferredWidth: root.unit * 1.05
                Layout.preferredHeight: Layout.preferredWidth
                kind: navigationButton.iconName
                color: navigationButton.checked ? navHighlight.selectedInk : root.secondaryInk
            }
            Text {
                id: navigationLabel
                Layout.fillWidth: true
                visible: !root.iconOnlyNavigation
                text: navigationButton.text
                color: navigationButton.checked ? navHighlight.selectedInk : root.secondaryInk
                font.family: ScreenTools.normalFontFamily
                font.pointSize: ScreenTools.smallFontPointSize
                font.weight: Font.DemiBold
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.NoWrap
            }
        }
    }
    component ProfileButton: QtControls.Button {
        id: option
        required property string profile
        required property string label
        required property string address
        readonly property bool selected: Boolean(root.manager && root.manager.openProfile === profile)
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        implicitHeight: Math.max(root.controlHeight, optionContent.implicitHeight + topPadding + bottomPadding)
        horizontalPadding: root.unit * 0.4
        verticalPadding: root.unit * (root.compactHeight ? 0.15 : 0.3)
        enabled: Boolean(root.manager && !root.switching && !root.editingProfile)
        opacity: enabled ? 1 : 0.6
        hoverEnabled: true
        Accessible.name: label + " " + address
        Accessible.checked: selected
        onClicked: root.manager.selectProfile(profile)
        background: CameraControlHighlight {
            id: profileHighlight
            control: option
            selected: option.selected
            muted: false
            restColor: "#a6ffffff"
            hoverColor: "#ffffff"
        }
        contentItem: ColumnLayout {
            id: optionContent
            spacing: root.unit * 0.1
            RowLayout {
                Layout.fillWidth: true
                spacing: root.unit * 0.2
                Text {
                    id: profileLabel
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    text: option.label
                    color: option.selected ? profileHighlight.selectedInk : root.ink
                    font.family: ScreenTools.normalFontFamily
                    font.pointSize: ScreenTools.defaultFontPointSize
                    font.weight: Font.DemiBold
                    fontSizeMode: Text.HorizontalFit
                    minimumPointSize: ScreenTools.smallFontPointSize
                    elide: Text.ElideRight
                }
                CameraControlIcon {
                    visible: option.selected
                    Layout.preferredWidth: root.unit * 0.8
                    Layout.preferredHeight: Layout.preferredWidth
                    kind: "apply"
                    color: profileHighlight.selectedInk
                }
                Text {
                    text: option.selected ? qsTr("Selected") : qsTr("Connect")
                    visible: option.width - option.horizontalPadding * 2 >= profileLabel.implicitWidth
                             + implicitWidth + root.unit * (option.selected ? 1.3 : 0.3)
                    color: option.selected ? profileHighlight.selectedInk : root.secondaryInk
                    font.family: ScreenTools.normalFontFamily
                    font.pointSize: ScreenTools.smallFontPointSize
                    font.weight: Font.Medium
                }
            }
            Text {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: option.address
                color: root.secondaryInk
                font.family: ScreenTools.normalFontFamily
                font.pointSize: ScreenTools.smallFontPointSize
                wrapMode: Text.WrapAnywhere
                fontSizeMode: Text.HorizontalFit
                minimumPointSize: ScreenTools.smallFontPointSize * 0.87
            }
        }
    }
    component EndpointField: QtControls.TextField {
        id: endpointField
        Layout.minimumWidth: 0
        Layout.preferredHeight: root.controlHeight
        font.family: ScreenTools.normalFontFamily
        font.pointSize: ScreenTools.smallFontPointSize
        color: root.ink
        selectionColor: "#d6dde2"
        selectedTextColor: root.ink
        selectByMouse: true
        horizontalAlignment: TextInput.AlignHCenter
        verticalAlignment: TextInput.AlignVCenter
        leftPadding: root.unit * 0.2
        rightPadding: leftPadding
        Accessible.name: placeholderText
        background: Rectangle {
            color: "#ffffff"
            radius: root.unit * 0.32
            border.color: endpointField.activeFocus ? root.accent : root.outline
        }
    }
    component EndpointAction: CameraControlButton {
        Layout.preferredWidth: Math.max(root.controlHeight, root.unit * 1.9)
        Layout.preferredHeight: Layout.preferredWidth
    }
    component ProfileRow: Column {
        id: row
        required property string profile
        required property string label
        required property string host
        required property int port
        readonly property bool editing: root.editingProfile === profile
        readonly property bool active: Boolean(root.manager && root.manager.openProfile === profile)
        readonly property bool pending: root.pendingProfile === profile
        property bool invalid: false
        width: parent.width
        spacing: root.unit * 0.15
        onActiveChanged: if (active && editing) root.editingProfile = ""
        onPendingChanged: if (pending && editing) root.editingProfile = ""
        onHeightChanged: if (editing) Qt.callLater(revealEditor)
        function revealEditor() {
            if (!editing) return
            const top = Math.min(y, settingsScroll.contentY)
            const bottom = y + height - settingsScroll.height
            settingsScroll.contentY = Math.max(0, top, bottom)
        }
        Connections {
            target: settingsScroll
            function onHeightChanged() { if (row.editing) Qt.callLater(row.revealEditor) }
        }
        onEditingChanged: {
            if (!editing) {
                ipField.focus = false
                portField.focus = false
                invalid = false
            }
        }
        function edit() {
            ipField.text = host
            portField.text = String(port)
            root.editingProfile = profile
            ipField.forceActiveFocus()
            ipField.selectAll()
        }
        function save() {
            if (!editing || active || root.switching || !root.manager) return
            const address = ipField.text.trim()
            const portText = portField.text.trim()
            const number = Number(portText)
            if (!/^\d{1,3}(\.\d{1,3}){3}$/.test(address)
                    || !/^\d{1,5}$/.test(portText) || number < 1 || number > 65535
                    || !root.manager.setEndpoint(profile, address, number)) {
                invalid = true
                return
            }
            root.editingProfile = ""
        }
        RowLayout {
            width: parent.width
            spacing: root.unit * 0.12
            ProfileButton {
                objectName: row.profile + "LinkProfile"
                visible: !row.editing
                profile: row.profile
                label: row.label
                address: row.host + ":" + row.port
            }
            ChoiceLabel { visible: row.editing; text: row.label }
            EndpointAction {
                id: editButton
                objectName: row.profile + "EditEndpoint"
                visible: !row.editing
                enabled: !!root.manager && !row.active && !root.switching && !root.editingProfile
                text: qsTr("Edit endpoint")
                onClicked: row.edit()
                contentItem: Item {
                    Image {
                        anchors.centerIn: parent
                        source: "qrc:/res/pencil.svg"
                        sourceSize: Qt.size(Math.round(root.unit * 1.06), Math.round(root.unit * 1.06))
                        opacity: editButton.enabled ? 0.78 : 0.24
                    }
                }
            }
            EndpointAction {
                objectName: row.profile + "Disconnect"
                visible: !row.editing
                enabled: root.pendingProfile ? row.pending : row.active
                iconName: "power"
                iconColor: "#9d403c"
                text: row.pending ? qsTr("Cancel connection") : qsTr("Disconnect")
                onClicked: root.manager.disconnectProfile(row.profile)
            }
            EndpointAction {
                objectName: row.profile + "CancelEndpoint"
                visible: row.editing
                iconName: "close"
                text: qsTr("Cancel")
                onClicked: root.editingProfile = ""
            }
            EndpointAction {
                objectName: row.profile + "SaveEndpoint"
                visible: row.editing
                iconName: "apply"
                iconColor: "#187653"
                text: qsTr("Save")
                onClicked: row.save()
            }
        }
        RowLayout {
            visible: row.editing
            width: parent.width
            spacing: root.unit * 0.2
            EndpointField {
                id: ipField
                objectName: row.profile + "HostEditor"
                Layout.fillWidth: true
                placeholderText: qsTr("IP address")
                inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                onTextEdited: row.invalid = false
                onAccepted: { portField.forceActiveFocus(); portField.selectAll() }
            }
            Text { text: ":"; color: root.ink; font.bold: true }
            EndpointField {
                id: portField
                objectName: row.profile + "PortEditor"
                Layout.preferredWidth: Math.min(row.width * 0.31, root.unit * 3.8)
                placeholderText: qsTr("Port")
                inputMethodHints: Qt.ImhDigitsOnly
                onTextEdited: row.invalid = false
                onAccepted: row.save()
            }
        }
        Text {
            visible: row.invalid
            width: parent.width
            text: qsTr("Invalid IP address or port")
            font.family: ScreenTools.normalFontFamily
            font.pointSize: ScreenTools.smallFontPointSize
            color: "#984516"
            wrapMode: Text.Wrap
        }
    }
    component LinkChoice: QtControls.ComboBox {
        id: choice
        required property int setting
        property string suffix: ""
        Layout.preferredWidth: Math.min(root.unit * 4.65, communicationColumn.width * 0.48)
        Layout.minimumWidth: Layout.preferredWidth
        Layout.preferredHeight: root.controlHeight
        enabled: Boolean(root.manager)
        currentIndex: model.indexOf(setting)
        displayText: currentText + suffix
        font.family: ScreenTools.normalFontFamily
        font.pointSize: ScreenTools.smallFontPointSize
        font.weight: Font.DemiBold
        padding: 0
        rightPadding: root.unit * 1.1
        contentItem: Text {
            text: choice.displayText
            color: root.ink
            font: choice.font
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            fontSizeMode: Text.HorizontalFit
        }
        indicator: CameraControlIcon {
            anchors.right: parent.right
            anchors.rightMargin: root.unit * 0.28
            anchors.verticalCenter: parent.verticalCenter
            width: root.unit * 0.8
            height: width
            kind: "chevronDown"
            color: root.secondaryInk
        }
        background: Rectangle {
            color: choice.down ? "#e7ecef" : "#ffffff"
            border.color: choice.activeFocus ? root.secondaryInk : root.outline
            radius: root.unit * 0.35
        }
        delegate: QtControls.ItemDelegate {
            required property int index
            required property var modelData
            width: menu.availableWidth
            height: menu.rowHeight
            highlighted: choice.highlightedIndex === index
            padding: 0
            contentItem: Text {
                text: modelData + choice.suffix
                color: root.ink
                font: choice.font
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
            }
            background: Rectangle {
                color: parent.highlighted ? "#e7ecef" : "transparent"
                radius: root.unit * 0.25
            }
        }
        popup: QtControls.Popup {
            id: menu
            objectName: choice.objectName + "Popup"
            property int rowHeight: Math.round(root.controlHeight)
            width: choice.width
            height: rowHeight * 3 + padding * 2
            padding: 2
            closePolicy: QtControls.Popup.CloseOnEscape | QtControls.Popup.CloseOnPressOutside
            function positionMenu() {
                const top = root.availableBounds.y + root.inset - choice.mapToItem(root.viewportItem, 0, 0).y
                const bottom = top + root.availableBounds.height - 2 * root.inset
                const below = choice.height + 2
                const space = Math.max(-top - 2, bottom - below)
                rowHeight = Math.min(Math.round(root.controlHeight),
                                     Math.max(Math.ceil(root.unit * 1.25), Math.floor((space - padding * 2) / 3)))
                const preferred = below + height <= bottom ? below : -height - 2
                y = Math.max(top, Math.min(preferred, bottom - height))
            }
            onAboutToShow: positionMenu()
            onOpened: {
                positionMenu()
                options.positionViewAtIndex(choice.currentIndex, ListView.Center)
            }
            Connections {
                target: root
                function onAvailableBoundsChanged() { if (menu.visible) menu.positionMenu() }
                function onAboutToHide() { menu.close() }
                function onSelectedPageChanged() { menu.close() }
            }
            contentItem: ListView {
                id: options
                objectName: choice.objectName + "List"
                clip: true
                model: menu.visible ? choice.delegateModel : null
                currentIndex: choice.highlightedIndex
                boundsBehavior: Flickable.StopAtBounds
                onCurrentIndexChanged: {
                    if (menu.opened && currentIndex >= 0 && !moving)
                        positionViewAtIndex(currentIndex, ListView.Contain)
                }
                QtControls.ScrollIndicator.vertical: QtControls.ScrollIndicator {
                    active: menu.visible
                    contentItem: Rectangle {
                        implicitWidth: 3
                        implicitHeight: 18
                        radius: 1.5
                        color: "#8b98a3"
                    }
                }
            }
            background: Rectangle {
                color: "#ffffff"
                border.color: root.outline
                radius: root.unit * 0.35
            }
        }
    }

    component ChoiceLabel: Text {
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        Layout.leftMargin: root.unit * 0.2
        font.family: ScreenTools.normalFontFamily
        font.pointSize: ScreenTools.smallFontPointSize
        font.weight: Font.DemiBold
        color: root.ink
        wrapMode: Text.Wrap
    }

    component VideoUrlField: QtControls.TextField {
        id: field
        required property var fact
        property bool dirty: false
        property string draft: ""
        width: parent.width
        implicitHeight: root.controlHeight
        enabled: Boolean(fact)
        color: preview.visible ? "transparent" : root.ink
        selectionColor: "#d6dde2"
        selectedTextColor: root.ink
        font.family: ScreenTools.normalFontFamily
        font.pointSize: ScreenTools.smallFontPointSize
        selectByMouse: true
        inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
        leftPadding: root.unit * 0.4
        rightPadding: leftPadding
        verticalAlignment: TextInput.AlignVCenter
        // Keep long addresses on one line, showing both ends outside edit mode.
        Text {
            id: preview
            visible: !field.activeFocus && field.contentWidth > width
            x: field.leftPadding
            width: Math.max(0, field.width - field.leftPadding - field.rightPadding)
            anchors.verticalCenter: parent.verticalCenter
            text: field.displayText
            textFormat: Text.PlainText
            font: field.font
            color: root.ink
            elide: Text.ElideMiddle
        }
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
            radius: root.unit * 0.35
            color: "#ffffff"
            border.color: field.activeFocus ? root.accent : root.outline
        }
    }

    component UrlLabel: Text {
        width: parent.width
        color: root.ink
        font.family: ScreenTools.normalFontFamily
        font.pointSize: ScreenTools.smallFontPointSize
        font.weight: Font.DemiBold
        wrapMode: Text.Wrap
    }

    contentItem: ColumnLayout {
        id: contentColumn
        clip: true
        spacing: root.unit * 0.35
        RowLayout {
            Layout.fillWidth: true
            Layout.minimumHeight: implicitHeight
            Text {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.leftMargin: ScreenTools.defaultFontPixelWidth * 0.6
                text: root.selectedPage === 0 ? qsTr("Communication link") : qsTr("Video link")
                color: root.ink
                font.family: ScreenTools.normalFontFamily
                font.pointSize: ScreenTools.defaultFontPointSize
                font.weight: Font.DemiBold
                wrapMode: Text.Wrap
            }
            CameraControlButton {
                objectName: "closeLinkSettings"
                implicitWidth: root.controlHeight
                implicitHeight: root.controlHeight
                iconName: "close"
                iconColor: root.secondaryInk
                text: qsTr("Close settings")
                onClicked: root.close()
            }
        }
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 1
            color: root.divider
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 0
            Layout.preferredHeight: Math.max(navigationColumn.implicitHeight, settingsScroll.contentHeight)
            spacing: root.inset
            Flickable {
                Layout.preferredWidth: root.navigationWidth
                Layout.minimumWidth: Layout.preferredWidth
                Layout.maximumWidth: Layout.preferredWidth
                Layout.fillHeight: true
                contentWidth: width
                contentHeight: navigationColumn.implicitHeight
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                flickableDirection: Flickable.VerticalFlick
                Column {
                    id: navigationColumn
                    width: parent.width
                    spacing: root.unit * 0.15
                    NavigationButton {
                        id: commsButton
                        objectName: "communicationLinkButton"
                        pageIndex: 0
                        iconName: "communication"
                        text: qsTr("Comms")
                    }
                    NavigationButton {
                        id: videoButton
                        objectName: "videoLinkButton"
                        pageIndex: 1
                        iconName: "videoLink"
                        text: qsTr("Video")
                    }
                }
            }
            Rectangle {
                Layout.fillHeight: true
                implicitWidth: 1
                color: root.divider
            }
            Flickable {
                id: settingsScroll
                objectName: "linkSettingsScroll"
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumWidth: 0
                contentWidth: width
                readonly property real pageWidth: Math.max(0, width - Math.max(root.inset, scrollBar.width + 1))
                contentHeight: root.selectedPage === 0 ? communicationColumn.implicitHeight : videoColumn.implicitHeight
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                flickableDirection: Flickable.VerticalFlick
                QtControls.ScrollBar.vertical: QtControls.ScrollBar {
                    id: scrollBar
                    policy: QtControls.ScrollBar.AsNeeded
                    visible: settingsScroll.contentHeight > settingsScroll.height + 1
                    padding: 1
                    contentItem: Rectangle {
                        implicitWidth: 5
                        implicitHeight: 30
                        radius: width / 2
                        color: scrollBar.pressed ? root.accent : scrollBar.hovered ? root.secondaryInk : "#bdcad2"
                    }
                    background: null
                }
                Column {
                    id: communicationColumn
                    width: settingsScroll.pageWidth
                    visible: root.selectedPage === 0
                    spacing: root.compactHeight ? root.unit * 0.15 : root.inset
                    ProfileRow {
                        profile: "local"
                        label: "Local · UDP"
                        host: root.manager ? root.manager.localHost : ""
                        port: root.manager ? root.manager.localPort : 0
                    }
                    ProfileRow {
                        profile: "cellular"
                        label: "4G · TCP"
                        host: root.manager ? root.manager.cellularHost : ""
                        port: root.manager ? root.manager.cellularPort : 0
                    }
                    RowLayout {
                        width: parent.width
                        spacing: root.unit * 0.35
                        Rectangle {
                            Layout.leftMargin: root.unit * 0.2
                            implicitWidth: root.unit * 0.35
                            implicitHeight: implicitWidth
                            radius: width / 2
                            color: root.linkStatusColor
                        }
                        Text {
                            objectName: "linkConnectionStatus"
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            text: root.manager ? root.manager.statusText : qsTr("Link unavailable")
                            color: root.linkStatusColor
                            font.family: ScreenTools.normalFontFamily
                            font.pointSize: ScreenTools.smallFontPointSize
                            wrapMode: Text.Wrap
                        }
                    }
                    Rectangle {
                        width: parent.width
                        height: 1
                        color: root.divider
                    }
                    RowLayout {
                        width: parent.width
                        spacing: root.unit * 0.3
                        ChoiceLabel { id: rateLabel; text: qsTr("4G RC rate") }
                        LinkChoice {
                            objectName: "overrideRateHzCombo"
                            Accessible.name: rateLabel.text
                            model: [5, 10, 20, 50]
                            setting: root.manager ? root.manager.overrideRateHz : 20
                            suffix: " Hz"
                            onActivated: function(index) { root.manager.overrideRateHz = model[index] }
                        }
                    }
                    RowLayout {
                        width: parent.width
                        spacing: root.unit * 0.3
                        ChoiceLabel { id: qualityLabel; text: qsTr("Video quality threshold") }
                        LinkChoice {
                            objectName: "qualityThresholdCombo"
                            Accessible.name: qualityLabel.text
                            model: Array.from({ length: 46 }, (_, i) => i - 15)
                            setting: root.manager ? root.manager.qualityThreshold : 4
                            onActivated: function(index) { root.manager.qualityThreshold = model[index] }
                        }
                    }
                }
                Column {
                    id: videoColumn
                    width: settingsScroll.pageWidth
                    visible: root.selectedPage === 1
                    spacing: root.unit * (root.compactHeight ? 0.15 : 0.3)
                    bottomPadding: root.unit * 0.2
                    UrlLabel { text: qsTr("RTSP URL 1") }
                    VideoUrlField {
                        id: primaryUrl
                        objectName: "primaryVideoUrlEditor"
                        fact: root.primaryVideoFact
                        Accessible.name: qsTr("RTSP URL 1")
                    }
                    UrlLabel {
                        topPadding: root.compactHeight ? 0 : root.unit * 0.25
                        text: qsTr("RTSP URL 2")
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
