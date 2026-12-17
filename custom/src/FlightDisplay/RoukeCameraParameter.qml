/****************************************************************************
 * One editable parameter. Draft values never stand in for device state.
 ****************************************************************************/
import QtQuick
import QtQuick.Layouts
import QtQuick.Window
import QtQuick.Controls as QtControls
import QGroundControl.ScreenTools

Rectangle {
    id: root
    required property var manager
    required property string parameterKey
    required property string title
    property string hint: ""
    property bool showIndex: false
    property string unit: ""
    property int minimum: 0
    property int maximum: 2147483647
    property var options: []
    // Bounds, presets, drafts and ACK values use the protocol's integer units.
    property var defaultValue: undefined
    property int decimalPlaces: 0
    readonly property int valueScale: Math.pow(10, decimalPlaces)
    property bool readable: false
    property bool showReadSupportHint: true
    // Some commands report a physical value but accept a separate setting code.
    property bool syncReportedValueToDraft: true
    property Item popupBoundsItem
    property Flickable scrollContainer
    property int rowsBelow: 0
    property real minimumEditorWidth: ScreenTools.defaultFontPixelWidth * 6
    property real sharedEditorWidth: 0
    property real sharedActionsWidth: 0
    property real sharedIndexWidth: 0
    readonly property real naturalIndexWidth: showIndex ? hintLabel.implicitWidth : 0
    property real controlHeight: Math.max(ScreenTools.defaultFontPixelHeight * 1.65,
                                          ScreenTools.isMobile ? ScreenTools.minTouchPixels * 0.75 : 0)
    property real actionWidth: ScreenTools.defaultFontPixelWidth * 7
    property int resetSerial: 0
    property bool dirty: false
    property var optionDraftValue: undefined
    property var submittedValue: undefined
    property var appliedValue: undefined
    property bool awaitingApply: false
    property bool showSeparator: true
    readonly property bool known: Boolean(manager && manager.cameraParameters
                                          && manager.cameraParameters[parameterKey] !== undefined)
    readonly property var confirmedValue: known ? manager.cameraParameters[parameterKey] : undefined
    readonly property bool online: Boolean(manager && manager.enabled && manager.sdkResponding)
    readonly property string verification: manager && manager.cameraParameterVerification
                                           ? (manager.cameraParameterVerification[parameterKey] || "") : ""
    readonly property bool verifying: verification === "applying" || verification === "verifying"
    readonly property bool verificationFailed: verification === "mismatch" || verification === "unverified"
    readonly property string statusText: verification === "applying" ? qsTr("Applying…")
                                        : verification === "verifying" ? qsTr("Verifying…")
                                        : verification === "mismatch" ? qsTr("Value differs")
                                        : verification === "unverified" ? qsTr("Not verified")
                                        : verification === "reported" && !pending ? qsTr("Read back")
                                        : pending ? qsTr("Waiting for payload…") : ""
    readonly property string valueStatusText: !known ? qsTr("Not confirmed")
        : !online || verifying || verification === "unverified"
          ? qsTr("Last confirmed: %1").arg(valueText(confirmedValue))
          : qsTr("Confirmed: %1").arg(valueText(confirmedValue))
    readonly property bool busy: Boolean(manager && manager.pending)
    readonly property bool pending: Boolean(busy && manager.pendingParameter === parameterKey)
    readonly property bool showRead: readable && (!known || !online || pending || verifying || verificationFailed)
    // A read can establish the first payload response. Writes still require
    // a responding endpoint, while offline drafts remain editable.
    readonly property bool canRead: Boolean(manager && manager.enabled
                                            && manager.controlAvailable && !busy)
    readonly property bool canControl: Boolean(manager && manager.enabled && manager.sdkResponding
                                               && manager.controlAvailable && !busy)
    readonly property bool hasOptions: options.length > 0
    readonly property var draftValue: {
        if (hasOptions) return optionDraftValue
        if (!numeric.text.length || !numeric.acceptableInput) return undefined
        const value = Number(numeric.text)
        return decimalPlaces ? Math.round(value * valueScale) : value
    }
    readonly property bool valid: draftValue !== undefined && isFinite(draftValue)
                                 && Math.floor(draftValue) === draftValue
                                 && draftValue >= minimum && draftValue <= maximum
    readonly property real numericEditorWidth: Math.max(numericMetrics.advanceWidth, minimumMetrics.advanceWidth)
                                               + numeric.leftPadding + numeric.rightPadding + 3
    readonly property real optionEditorWidth: {
        if (optionMetrics.font.pointSize <= 0) return minimumEditorWidth
        let widest = 0
        for (let i = 0; i < options.length; ++i)
            widest = Math.max(widest, optionMetrics.advanceWidth(options[i].text))
        return widest + ScreenTools.defaultFontPixelHeight * 0.8 + ScreenTools.defaultFontPixelWidth * 2.2 + 3
    }
    readonly property real naturalEditorWidth: Math.max(minimumEditorWidth,
        hasOptions ? optionEditorWidth : numericEditorWidth)
    readonly property real preferredEditorWidth: Math.max(naturalEditorWidth, sharedEditorWidth)
    readonly property real editorFontPointSize: ScreenTools.defaultFontPointSize * 0.95
    property real columnGap: ScreenTools.defaultFontPixelWidth * 0.5
    readonly property real naturalActionsWidth: Math.max(actionWidth, applyButton.implicitWidth)
    readonly property real actionsWidth: Math.max(naturalActionsWidth, sharedActionsWidth)
    readonly property bool inlineEditorLayout: layout.width >= preferredEditorWidth + actionsWidth
        + ScreenTools.defaultFontPixelWidth * 7.25 + columnGap * 2
    readonly property bool inlineActions: layout.width >= preferredEditorWidth + actionsWidth + columnGap
    readonly property real editorOffset: layout.x + inputGrid.x + editorItem.x
    readonly property real actualEditorWidth: editorItem.width
    readonly property real inset: ScreenTools.defaultFontPixelHeight * 0.22
    property real horizontalInset: ScreenTools.defaultFontPixelWidth * 0.35
    objectName: "parameter_" + parameterKey
    implicitHeight: layout.implicitHeight + inset * 2
    radius: ScreenTools.defaultFontPixelHeight * 0.25
    color: "transparent"

    CameraControlFont { id: controlFont }
    TextMetrics { id: numericMetrics; font: numeric.font; text: (root.maximum / root.valueScale).toFixed(root.decimalPlaces) }
    TextMetrics { id: minimumMetrics; font: numeric.font; text: (root.minimum / root.valueScale).toFixed(root.decimalPlaces) }
    FontMetrics { id: optionMetrics; font: choices.font }
    component EditorSurface: Rectangle {
        property bool controlEnabled: true
        property bool focused: false
        property bool pointerOver: false
        radius: ScreenTools.defaultFontPixelHeight * 0.25
        color: controlEnabled ? "#ffffff" : "#eff3f5"
        border.width: 1
        border.color: !controlEnabled ? "#dce4e9" : focused ? "#384853"
                      : pointerOver ? "#93a2ac" : "#cbd6de"
        Behavior on border.color { ColorAnimation { duration: 100 } }
    }
    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.leftMargin: root.horizontalInset
        anchors.rightMargin: root.horizontalInset
        height: 1
        visible: root.showSeparator
        color: "#dce4e9"
    }

    function valueText(value) {
        for (let i = 0; i < options.length; ++i) {
            if (options[i].value === Number(value)) return String(value) + " · " + options[i].text
        }
        return String(value / valueScale) + (unit.length ? " " + unit : "")
    }
    function syncDraft() {
        if (!syncReportedValueToDraft) return
        // A read updates the report beside the editor, never an unsent edit.
        // A successful confirmation only settles a draft that still matches it.
        if (dirty) {
            if (!known || draftValue !== confirmedValue || verifying || verificationFailed) return
            dirty = false
        }
        const value = known ? confirmedValue : defaultValue
        numeric.text = value === undefined ? "" : String(value / valueScale)
        optionDraftValue = value
        syncOptionSelection()
    }
    function syncOptionSelection() {
        choices.currentIndex = -1
        for (let i = 0; i < options.length; ++i) {
            if (options[i].value === Number(optionDraftValue)) choices.currentIndex = i
        }
    }
    function editDraft() {
        dirty = true
        appliedValue = undefined
    }
    function resetToConfirmedValue() {
        dirty = false
        awaitingApply = false
        appliedValue = undefined
        syncDraft()
    }
    function applyDraft() {
        submittedValue = draftValue
        appliedValue = undefined
        awaitingApply = false
        awaitingApply = manager.setCameraParameter(parameterKey, submittedValue)
        updateApplyResult()
    }
    function updateApplyResult() {
        if (!awaitingApply || !manager) return
        const state = manager.cameraParameterVerification ? (manager.cameraParameterVerification[parameterKey] || "") : ""
        if ((manager.pending && manager.pendingParameter === parameterKey)
                || state === "applying" || state === "verifying") return
        awaitingApply = false
        const value = manager.cameraParameters ? manager.cameraParameters[parameterKey] : undefined
        if (manager.enabled && manager.sdkResponding && value !== undefined && !manager.lastError
                && state !== "mismatch" && state !== "unverified"
                && (syncReportedValueToDraft ? value === submittedValue : state === "reported")) {
            appliedValue = submittedValue
        }
    }
    Connections {
        target: root.manager
        // Capture the result before another command can replace lastError.
        function onStateChanged() { root.updateApplyResult() }
    }
    // Translated labels rebuild the model; retain the selected protocol value.
    onOptionsChanged: Qt.callLater(syncOptionSelection)
    onConfirmedValueChanged: syncDraft()
    onVerificationChanged: syncDraft()
    onKnownChanged: if (!known) appliedValue = undefined
    onOnlineChanged: if (!online) appliedValue = undefined
    onManagerChanged: { appliedValue = undefined; awaitingApply = false }
    onPendingChanged: {
        // A successful reply may report the same device value as before,
        // including when the requested value was adjusted by the camera.
        // Failed writes retain the draft so the operator can retry it.
        if (!pending && manager && !manager.lastError) syncDraft()
    }
    onVisibleChanged: if (!visible) choices.popup.close()
    onResetSerialChanged: if (!optionPopup.adjustingScroll) choices.popup.close()
    Component.onCompleted: syncDraft()

    ColumnLayout {
        id: layout
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.leftMargin: root.horizontalInset
        anchors.rightMargin: root.horizontalInset
        anchors.topMargin: root.inset
        spacing: ScreenTools.defaultFontPixelHeight * 0.12
        GridLayout {
            id: inputGrid
            Layout.fillWidth: true
            columns: root.inlineActions ? 3 : 1
            columnSpacing: root.columnGap
            rowSpacing: ScreenTools.defaultFontPixelHeight * 0.15
            Text {
                id: titleLabel
                Layout.fillWidth: true
                Layout.columnSpan: root.inlineEditorLayout ? 1 : parent.columns
                text: root.title
                color: "#1e303e"
                font.family: controlFont.status === FontLoader.Ready ? controlFont.name : ScreenTools.normalFontFamily
                font.styleName: ""
                font.pointSize: root.editorFontPointSize
                font.weight: Font.Medium
                wrapMode: Text.Wrap
            }
            Item {
                visible: !root.inlineEditorLayout && root.inlineActions
                Layout.fillWidth: true
            }
            Item {
                id: editorItem
                Layout.alignment: Qt.AlignRight
                Layout.preferredWidth: Math.min(root.preferredEditorWidth, layout.width)
                Layout.minimumWidth: Layout.preferredWidth
                Layout.maximumWidth: Layout.preferredWidth
                Layout.preferredHeight: root.controlHeight
                QtControls.TextField {
                    id: numeric
                    objectName: "editor_" + root.parameterKey
                    Accessible.name: root.title
                    anchors.fill: parent
                    visible: !root.hasOptions
                    enabled: !root.busy
                    placeholderText: ""
                    color: enabled ? "#1e303e" : "#8b98a3"
                    placeholderTextColor: "#536878"
                    selectionColor: "#d6dde2"
                    selectedTextColor: "#1e303e"
                    font.family: controlFont.status === FontLoader.Ready ? controlFont.name : ScreenTools.normalFontFamily
                    font.styleName: ""
                    font.pointSize: root.editorFontPointSize
                    font.weight: Font.Medium
                    hoverEnabled: true
                    leftPadding: ScreenTools.defaultFontPixelWidth * 0.6
                    rightPadding: root.unit.length ? unitLabel.implicitWidth + ScreenTools.defaultFontPixelWidth * 1.2
                                                  : ScreenTools.defaultFontPixelWidth * 0.6
                    Text {
                        id: unitLabel
                        anchors.right: parent.right
                        anchors.rightMargin: ScreenTools.defaultFontPixelWidth * 0.6
                        anchors.verticalCenter: parent.verticalCenter
                        visible: root.unit.length > 0
                        text: root.unit
                        color: "#536878"
                        font.family: ScreenTools.normalFontFamily
                        font.pointSize: ScreenTools.smallFontPointSize
                        font.weight: Font.Medium
                    }
                    inputMethodHints: root.decimalPlaces ? Qt.ImhFormattedNumbersOnly : Qt.ImhDigitsOnly
                    validator: root.decimalPlaces ? decimalValidator : integerValidator
                    IntValidator { id: integerValidator; bottom: root.minimum; top: root.maximum }
                    DoubleValidator {
                        id: decimalValidator
                        locale: "C"
                        notation: DoubleValidator.StandardNotation
                        bottom: root.minimum / root.valueScale
                        top: root.maximum / root.valueScale
                        decimals: root.decimalPlaces
                    }
                    onTextEdited: root.editDraft()
                    background: EditorSurface {
                        controlEnabled: numeric.enabled
                        focused: numeric.activeFocus
                        pointerOver: numeric.hovered
                    }
                }
                QtControls.ComboBox {
                    id: choices
                    objectName: "choice_" + root.parameterKey
                    Accessible.name: root.title
                    anchors.fill: parent
                    visible: root.hasOptions
                    enabled: !root.busy
                    model: root.options
                    textRole: "text"
                    currentIndex: -1
                    onWidthChanged: if (optionPopup.visible) optionPopup.reposition()
                    onHeightChanged: if (optionPopup.visible) optionPopup.reposition()
                    onActivated: function(index) {
                        root.optionDraftValue = root.options[index].value
                        root.editDraft()
                    }
                    font.family: controlFont.status === FontLoader.Ready ? controlFont.name : ScreenTools.normalFontFamily
                    font.styleName: ""
                    font.pointSize: root.editorFontPointSize
                    font.weight: Font.Medium
                    hoverEnabled: true
                    leftPadding: 0
                    rightPadding: 0
                    contentItem: Text {
                        leftPadding: ScreenTools.defaultFontPixelWidth * 0.6
                        rightPadding: ScreenTools.defaultFontPixelHeight * 0.8 + ScreenTools.defaultFontPixelWidth * 1.2
                        text: choices.currentIndex < 0 ? "" : choices.displayText
                        color: !choices.enabled ? "#8b98a3" : choices.currentIndex < 0 ? "#536878" : "#1e303e"
                        font: choices.font
                        verticalAlignment: Text.AlignVCenter
                        elide: Text.ElideRight
                    }
                    indicator: CameraControlIcon {
                        width: ScreenTools.defaultFontPixelHeight * 0.8
                        height: width
                        x: choices.width - width - ScreenTools.defaultFontPixelWidth * 0.6
                        anchors.verticalCenter: parent.verticalCenter
                        kind: "chevronDown"
                        color: choices.enabled ? "#536878" : "#8b98a3"
                    }
                    background: EditorSurface {
                        controlEnabled: choices.enabled
                        focused: choices.activeFocus
                        pointerOver: choices.hovered
                    }
                    delegate: QtControls.ItemDelegate {
                        required property var modelData
                        required property int index
                        width: choices.popup.availableWidth
                        height: optionPopup.rowHeight
                        leftPadding: ScreenTools.defaultFontPixelWidth * 0.6
                        rightPadding: leftPadding
                        highlighted: choices.highlightedIndex === index
                        contentItem: Text {
                            text: modelData.text
                            color: "#1e303e"
                            font: choices.font
                            verticalAlignment: Text.AlignVCenter
                            elide: Text.ElideRight
                        }
                        background: Rectangle {
                            radius: ScreenTools.defaultFontPixelHeight * 0.25
                            color: parent.highlighted ? "#e7ecef" : "transparent"
                        }
                    }
                    popup: QtControls.Popup {
                        id: optionPopup
                        readonly property int rowHeight: Math.max(1, Math.round(root.controlHeight))
                        readonly property real desiredHeight: Math.min(choices.count, root.rowsBelow || 6) * rowHeight + padding * 2
                        property bool adjustingScroll: false
                        objectName: "options_" + root.parameterKey
                        y: choices.height + 2
                        width: choices.width
                        padding: 2
                        closePolicy: QtControls.Popup.CloseOnEscape | QtControls.Popup.CloseOnPressOutside
                        function makeRoomBelow() {
                            const page = root.scrollContainer
                            if (!root.rowsBelow || !page) return
                            const editorY = choices.mapToItem(page, 0, 0).y
                            const extra = Math.ceil(editorY + choices.height + 2 + desiredHeight + 2 - page.height)
                            if (extra <= 0) return
                            // Moving the page for this popup must not dismiss the menu being opened.
                            adjustingScroll = true
                            page.contentY = Math.min(page.originY + Math.max(0, page.contentHeight - page.height),
                                                     page.contentY + Math.min(extra, Math.max(0, editorY)))
                            adjustingScroll = false
                        }
                        function reposition() {
                            const bounds = root.popupBoundsItem || (root.Window.window ? root.Window.window.contentItem : null)
                            const p = bounds ? bounds.mapToItem(choices, 0, 0) : Qt.point(0, -choices.height)
                            const top = p.y + 2
                            const bottom = bounds ? p.y + bounds.height - 2 : ScreenTools.defaultFontPixelHeight * 15
                            const above = Math.max(0, -top - 2)
                            const below = Math.max(0, bottom - choices.height - 2)
                            const openBelow = root.rowsBelow > 0 || below >= desiredHeight || below >= above
                            const available = Math.min(desiredHeight, Math.max(0, bottom - top), openBelow ? below : above)
                            const rows = Math.max(1, Math.floor((available - padding * 2) / rowHeight))
                            height = Math.min(available, rows * rowHeight + padding * 2)
                            y = Math.max(top, Math.min(bottom - height,
                                openBelow ? choices.height + 2 : -height - 2))
                            width = Math.min(choices.width, bounds ? Math.max(0, bounds.width - 4) : choices.width)
                            x = bounds ? Math.max(p.x + 2, Math.min(0, p.x + bounds.width - width - 2)) : 0
                        }
                        onAboutToShow: {
                            makeRoomBelow()
                            reposition()
                        }
                        onOpened: {
                            reposition()
                            if (choices.currentIndex >= 0)
                                optionList.positionViewAtIndex(choices.currentIndex, ListView.Contain)
                            else
                                optionList.positionViewAtBeginning()
                        }
                        Connections {
                            target: root.popupBoundsItem
                            function onWidthChanged() { if (optionPopup.visible) optionPopup.reposition() }
                            function onHeightChanged() { if (optionPopup.visible) optionPopup.reposition() }
                        }
                        contentItem: ListView {
                            id: optionList
                            clip: true
                            boundsBehavior: Flickable.StopAtBounds
                            implicitHeight: contentHeight
                            model: choices.popup.visible ? choices.delegateModel : null
                            currentIndex: choices.highlightedIndex
                            onCurrentIndexChanged: {
                                if (optionPopup.opened && currentIndex >= 0 && !moving)
                                    positionViewAtIndex(currentIndex, ListView.Contain)
                            }
                            QtControls.ScrollIndicator.vertical: QtControls.ScrollIndicator {
                                visible: optionList.contentHeight > optionList.height
                                active: optionPopup.visible
                                contentItem: Rectangle {
                                    implicitWidth: 4
                                    implicitHeight: 20
                                    radius: 2
                                    color: "#8b98a3"
                                }
                            }
                        }
                        background: Rectangle {
                            color: "#ffffff"
                            radius: ScreenTools.defaultFontPixelHeight * 0.35
                            border.color: "#cbd6de"
                        }
                    }
                }
            }
            RoukeCameraButton {
                id: applyButton
                objectName: "apply_" + root.parameterKey
                Layout.alignment: Qt.AlignRight
                Layout.preferredWidth: Math.min(root.actionsWidth, layout.width)
                Layout.minimumWidth: Layout.preferredWidth
                Layout.maximumWidth: Layout.preferredWidth
                Layout.preferredHeight: root.controlHeight
                Layout.minimumHeight: root.controlHeight
                Layout.maximumHeight: root.controlHeight
                compact: true
                text: qsTr("Apply")
                showApplyIndicator: true
                applySucceeded: root.online && root.known && root.valid && !root.pending
                                && !root.verifying && !root.verificationFailed
                                && root.appliedValue !== undefined && root.draftValue === root.appliedValue
                waitingForResult: root.awaitingApply
                enabled: root.canControl && root.valid
                onClicked: root.applyDraft()
            }
        }
        GridLayout {
            id: statusDetails
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            readonly property real readSpace: root.showRead ? root.controlHeight + root.columnGap : 0
            readonly property real hintWidth: root.showIndex ? Math.max(root.sharedIndexWidth, root.naturalIndexWidth)
                                                            : hintLabel.implicitWidth
            columns: width >= badgeText.implicitWidth + readSpace + hintWidth + root.columnGap ? 2 : 1
            columnSpacing: root.columnGap
            rowSpacing: ScreenTools.defaultFontPixelHeight * 0.08
            Item {
                objectName: "confirmation_" + root.parameterKey
                Layout.fillWidth: true
                implicitWidth: badgeText.implicitWidth + statusDetails.readSpace
                implicitHeight: Math.max(badgeText.implicitHeight, root.showRead ? root.controlHeight : 0)
                Text {
                    id: badgeText
                    objectName: "confirmed_" + root.parameterKey
                    anchors.verticalCenter: parent.verticalCenter
                    horizontalAlignment: Text.AlignLeft
                    width: Math.max(0, parent.width - statusDetails.readSpace)
                    text: (root.statusText.length ? root.statusText + " · " : "") + root.valueStatusText
                    color: root.verificationFailed ? "#96621d" : root.pending || root.verifying ? "#384853"
                           : root.known && root.online ? "#187653" : "#536878"
                    font.family: ScreenTools.normalFontFamily
                    font.pointSize: ScreenTools.smallFontPointSize
                    wrapMode: Text.Wrap
                }
                RoukeCameraButton {
                    objectName: "read_" + root.parameterKey
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    width: root.controlHeight
                    height: root.controlHeight
                    visible: root.showRead
                    compact: true
                    text: qsTr("Read")
                    iconName: "read"
                    iconOnly: true
                    subtle: true
                    enabled: root.canRead
                    onClicked: root.manager.requestCameraParameter(root.parameterKey)
                }
            }
            Text {
                id: hintLabel
                objectName: "hint_" + root.parameterKey
                Layout.preferredWidth: statusDetails.hintWidth
                Layout.maximumWidth: statusDetails.width
                Layout.alignment: root.showIndex || statusDetails.columns === 2 ? Qt.AlignRight : Qt.AlignLeft
                horizontalAlignment: Text.AlignLeft
                visible: text.length > 0
                text: root.hint + (!root.readable && root.showReadSupportHint
                                  ? (root.hint.length ? " · " : "") + qsTr("Set only; no read command.")
                                  : "")
                color: "#536878"
                font.family: ScreenTools.normalFontFamily
                font.pointSize: ScreenTools.smallFontPointSize
                wrapMode: Text.WordWrap
            }
        }
    }
}
