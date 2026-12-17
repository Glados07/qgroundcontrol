"""Exercise production PIP selection, A8/Rouke selectors, rails and settings.

Application services, telemetry and unrelated terrain/photo fallback use test
doubles. The overridden column loads at its native QRC base URL; custom module
exports come from the production CMake declaration. This models the effective
URL override without executing the C++ interceptor or compiled QML cache.
The PIP integration uses production DualPipView/PipState, FlyView's actual
main-view bridge, and in-memory settings with mock map/video contents.
Screenshots are real Qt Quick component previews, not full QGC runs.
"""
import argparse
import ipaddress
from pathlib import Path
import re
import subprocess
import sys
from xml.etree import ElementTree
from shiboken6 import isValid

sys.dont_write_bytecode = True

import RoukeCameraControlTest as rouke
from RoukeCameraControlTest import ROOT, STUBS, ui, PySide6
from PySide6.QtCore import (QObject, Property, Signal, Slot, QResource, QUrl, QMetaObject,
                           QPoint, QPointF, Qt, QTranslator, QDateTime)
from PySide6.QtGui import QGuiApplication, QFontDatabase
from PySide6.QtQml import QQmlExpression, qmlRegisterSingletonInstance, qmlRegisterType
from PySide6.QtQuick import QQuickItem, QQuickView
from PySide6.QtTest import QTest


class A8Manager(rouke.Manager):
    recordingSessionStateChanged = Signal()
    photoCountChanged = Signal()
    localPhotoCountChanged = Signal()
    continuousZoomActiveChanged = Signal()
    recordingSessionCapturing = Property(bool, lambda self: self.values.get("recordingSessionCapturing", False), notify=recordingSessionStateChanged)
    cameraRecordingPending = Property(bool, lambda self: self.values["cameraRecordingPending"], notify=recordingSessionStateChanged)
    videoRecordingAvailable = Property(bool, lambda self: True, constant=True)
    cameraStatusKnown = Property(bool, lambda self: True, constant=True)
    zoomControlsUnlocked = Property(bool, lambda self: True, constant=True)
    zoomStatusKnown = Property(bool, lambda self: True, constant=True)
    zoomInTapAvailable = Property(bool, lambda self: True, constant=True)
    zoomOutTapAvailable = Property(bool, lambda self: True, constant=True)
    zoomInHoldAvailable = Property(bool, lambda self: True, constant=True)
    zoomOutHoldAvailable = Property(bool, lambda self: True, constant=True)
    continuousZoomActive = Property(bool, lambda self: False, constant=True)
    currentZoom = Property(float, lambda self: 4.0, constant=True)
    actualZoomKnown = Property(bool, lambda self: True, constant=True)
    actualZoom = Property(float, lambda self: 4.0, constant=True)

    def update(self, **values):
        super().update(**values)
        self.recordingSessionStateChanged.emit()

    @Slot()
    def toggleVideoRecording(self):
        self.actions.append("stop" if self.values["recordingSessionActive"] else "video")

    @Slot()
    def cancelZoom(self): self.actions.append("cancelZoom")

    @Slot()
    def stopZoom(self): self.actions.append("stopZoom")

    @Slot()
    def zoomIn(self): self.actions.append("zoomIn")

    @Slot()
    def zoomOut(self): self.actions.append("zoomOut")

    @Slot(int, int, result=bool)
    def startZoomWithPressDuration(self, direction, duration):
        self.actions.append(("hold", direction, duration))
        return True


class LinkProfileManager(QObject):
    stateChanged = Signal()

    def __init__(self, primary_video_fact=None):
        super().__init__()
        self.primary_video_fact = primary_video_fact or ui.Fact("rtsp://192.168.144.25:8554/main.264")
        self.profile = "local"
        self.open_profile = ""
        self.pending_profile = ""
        self.endpoints = {"local": ("192.168.144.125", 14550), "cellular": ("119.45.168.211", 62154)}
        self.busy = False
        self.failure = ""
        self.prompt = False
        self.rate = 20
        self.threshold = 4
        self.online = False
        self.actions = []

    selectedProfile = Property(str, lambda self: self.profile, notify=stateChanged)
    openProfile = Property(str, lambda self: self.open_profile, notify=stateChanged)
    pendingProfile = Property(str, lambda self: self.pending_profile, notify=stateChanged)
    localHost = Property(str, lambda self: self.endpoints["local"][0], notify=stateChanged)
    localPort = Property(int, lambda self: self.endpoints["local"][1], notify=stateChanged)
    cellularHost = Property(str, lambda self: self.endpoints["cellular"][0], notify=stateChanged)
    cellularPort = Property(int, lambda self: self.endpoints["cellular"][1], notify=stateChanged)
    switching = Property(bool, lambda self: self.busy, notify=stateChanged)
    switchFailed = Property(bool, lambda self: bool(self.failure), notify=stateChanged)
    connected = Property(bool, lambda self: self.online, notify=stateChanged)
    statusText = Property(str, lambda self: self.failure or QGuiApplication.translate(
        "FlyViewLinkController", "Switching link" if self.busy else "Connected" if self.online else "Not connected"),
        notify=stateChanged)
    videoUrl = Property(str, lambda self: self.primary_video_fact.rawValue, notify=stateChanged)
    weakSignalPromptVisible = Property(bool, lambda self: self.prompt, notify=stateChanged)

    def set_rate(self, value):
        self.rate = value
        self.stateChanged.emit()

    def set_threshold(self, value):
        self.threshold = value
        self.stateChanged.emit()

    overrideRateHz = Property(int, lambda self: self.rate, set_rate, notify=stateChanged)
    qualityThreshold = Property(int, lambda self: self.threshold, set_threshold, notify=stateChanged)

    @Slot(bool)
    def respondToWeakSignal(self, confirmed):
        self.prompt = False
        if confirmed:
            self.selectProfile("cellular")
        else:
            self.stateChanged.emit()

    @Slot(str)
    def selectProfile(self, profile):
        self.actions.append(profile)
        self.pending_profile = profile if self.open_profile and self.open_profile != profile else ""
        self.busy = True
        self.failure = ""
        self.stateChanged.emit()

    @Slot(str, str, int, result=bool)
    def setEndpoint(self, profile, address, port):
        if profile == self.open_profile or self.busy or not 1 <= port <= 65535:
            return False
        try:
            ipaddress.IPv4Address(address)
        except ValueError:
            return False
        self.endpoints[profile] = (address, port)
        self.stateChanged.emit()
        return True

    @Slot(str)
    def disconnectProfile(self, profile):
        if profile == self.pending_profile:
            self.pending_profile = ""
        elif not self.pending_profile and profile == self.open_profile:
            self.open_profile, self.online = "", False
        else:
            return
        self.busy = False
        self.stateChanged.emit()

    def finish(self, profile, online=True):
        self.open_profile, self.pending_profile = profile, ""
        self.profile, self.busy, self.online = profile, False, online
        self.primary_video_fact.rawValue = ("rtsp://119.45.168.211:52154/main.264" if profile == "cellular"
                                           else "rtsp://192.168.144.25:8554/main.264")
        self.stateChanged.emit()


class Core(QObject):
    def __init__(self, a8, payload):
        super().__init__()
        self.managers = {"gimbalControlManager": a8, "roukeControlManager": payload}
        # Both entry points consume these same observable Facts, as in QGC.
        self.primaryVideoFact = ui.Fact("rtsp://192.168.144.25:8554/main.264")
        self.secondaryVideoFact = ui.Fact("rtsp://192.168.144.100:8554/live")
        self.links = LinkProfileManager(self.primaryVideoFact)
        self.managers["flyViewLinkController"] = self.links
        self.managers["videoCustomSettings"] = {"secondaryRtspUrl": self.secondaryVideoFact}
        self.settings = {}

    corePlugin = Property("QVariantMap", lambda self: self.managers, constant=True)
    settingsManager = Property("QVariantMap", lambda self: {
        "videoSettings": {"rtspUrl": self.primaryVideoFact}}, constant=True)

    @Slot(str, str, result=str)
    def loadGlobalSetting(self, key, default): return self.settings.get(key, default)

    @Slot(str, bool, result=bool)
    def loadBoolGlobalSetting(self, key, default): return self.settings.get(key, default)

    @Slot(str, str)
    def saveGlobalSetting(self, key, value): self.settings[key] = value

    @Slot(str, bool)
    def saveBoolGlobalSetting(self, key, value): self.settings[key] = value


class PreviewStyle(ui.Style):
    mobileChanged = Signal()
    mobile_value = False
    viewport_height = 660.0
    # 4 physical pixels/mm is the existing ScreenTools fixture density.
    mobile = Property(bool, lambda self: self.mobile_value, notify=mobileChanged)
    viewportHeight = Property(float, lambda self: self.viewport_height, notify=mobileChanged)


class TerrainProgressStub(QQuickItem):
    def __init__(self, parent=None):
        super().__init__(parent)
        # The production TerrainProgress starts hidden and appears only during
        # terrain downloads. A visible zero-size placeholder distorts layout.
        self.setVisible(False)


def production_module_resources(output, rcc):
    """Build real QML exports from CMake, not a hand-maintained type list.

    This fixture omits Qt's compiled QML cache/plugin but uses the actual
    Custom.FlightDisplay source files, aliases, URI and resource prefix.
    """
    cmake = (ROOT / "custom/CMakeLists.txt").read_text(encoding="utf-8")
    cmake = re.sub(r"#[^\n]*", "", cmake)
    block = re.search(r"qt_add_qml_module\(CustomFlightDisplayModule\b(.*?)\)", cmake, re.S)
    assert block, "The production CustomFlightDisplayModule declaration is required"
    declaration = block.group(1)
    uri = re.search(r"\bURI\s+(\S+)", declaration).group(1)
    version = re.search(r"\bVERSION\s+(\S+)", declaration).group(1)
    prefix = re.search(r"\bRESOURCE_PREFIX\s+(\S+)", declaration).group(1)
    files = re.search(r"\bQML_FILES\s+(.*?)(?:\bNO_PLUGIN\b|$)", declaration, re.S).group(1).split()
    assert files and all(filename.endswith(".qml") and "${" not in filename for filename in files), files
    aliases = {}
    for properties in re.findall(r"set_source_files_properties\((.*?)\)", cmake, re.S):
        if "PROPERTIES" not in properties:
            continue
        sources, values = properties.split("PROPERTIES", 1)
        alias = re.search(r"\bQT_RESOURCE_ALIAS\s+(\S+)", values)
        if alias:
            for source in sources.split():
                aliases[source] = alias.group(1).strip('"')
    tree = ElementTree.Element("RCC")
    module_prefix = prefix.rstrip("/") + "/" + uri.replace(".", "/")
    module = ElementTree.SubElement(tree, "qresource", prefix=module_prefix)
    qmldir_lines = ["module " + uri]
    for filename in files:
        alias = aliases.get(filename, filename)
        ElementTree.SubElement(module, "file", alias=alias).text = str(ROOT / "custom" / filename)
        qmldir_lines.append(f"{Path(filename).stem} {version} {alias}")
    qmldir = output / "production-custom-flightdisplay.qmldir"
    qmldir.write_text("\n".join(qmldir_lines) + "\n", encoding="utf-8")
    ElementTree.SubElement(module, "file", alias="qmldir").text = str(qmldir)
    # Match the interceptor's effective content + native base URL. A Python
    # QQmlAbstractUrlInterceptor deadlocks between the GIL and Qt's loader
    # thread, so this does not execute the production C++ interceptor itself.
    # Crucially, do not put the new camera siblings at this native location:
    # they must be exported through the real production module declaration.
    native = ElementTree.SubElement(tree, "qresource", prefix="/qml/QGroundControl/FlightDisplay")
    ElementTree.SubElement(native, "file", alias="FlyViewTopRightColumnLayout.qml").text = str(
        ROOT / "custom/src/FlightDisplay/FlyViewTopRightColumnLayout.qml")
    source = output / "production-modules.qrc"
    ElementTree.ElementTree(tree).write(source, encoding="utf-8")
    resource = output / "production-modules.rcc"
    subprocess.run([str(rcc), "--binary", str(source), "-o", str(resource)], check=True)
    return resource


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--output", default=str(ROOT / "debug/camera-icons-preview"))
    parser.add_argument("--translation")
    parser.add_argument("--resource", help="Reuse a compiled custom.rcc")
    parser.add_argument("--mobile-only", action="store_true", help="Run just constrained mobile/offline cases")
    parser.add_argument("--pip-only", action="store_true", help="Run only main-view camera selection integration")
    parser.add_argument("--recording-layout-only", action="store_true", help="Run recording status geometry and rail bounds")
    args = parser.parse_args()
    output = Path(args.output).resolve()
    output.mkdir(parents=True, exist_ok=True)
    qt_root = Path(PySide6.__file__).parent
    rcc = next(path for path in (qt_root / "rcc.exe", qt_root / "Qt/libexec/rcc") if path.is_file())
    resource = Path(args.resource).resolve() if args.resource else output / "custom.rcc"
    if not args.resource:
        subprocess.run([str(rcc), "--binary", str(ROOT / "custom/custom.qrc"), "-o", str(resource)], check=True)
    modules_resource = production_module_resources(output, rcc)
    # Production A8 retains the optional MT11 menu. Register its real image
    # assets as well, even though that menu is not shown in this product.
    tree = ElementTree.Element("RCC")
    assets = ElementTree.SubElement(tree, "qresource", prefix="/")
    for name in ("camera", "thermometer", "layers", "view-carousel"):
        ElementTree.SubElement(assets, "file", alias=f"InstrumentValueIcons/{name}.svg").text = str(ROOT / f"resources/InstrumentValueIcons/{name}.svg")
    for name in ("PiP", "pipHide", "pipResize"):
        ElementTree.SubElement(assets, "file", alias=f"qmlimages/{name}.svg").text = str(ROOT / f"src/FlightMap/Images/{name}.svg")
    ElementTree.SubElement(assets, "file", alias="res/buttonRight.svg").text = str(ROOT / "resources/buttonRight.svg")
    ElementTree.SubElement(assets, "file", alias="res/pencil.svg").text = str(ROOT / "resources/pencil.svg")
    icons = output / "native-icons.qrc"
    ElementTree.ElementTree(tree).write(icons, encoding="utf-8")
    subprocess.run([str(rcc), "--binary", str(icons), "-o", str(output / "native-icons.rcc")], check=True)
    app = QGuiApplication([])
    for filename in ("C:/Windows/Fonts/msyh.ttc", "C:/Windows/Fonts/consola.ttf"):
        if Path(filename).exists(): QFontDatabase.addApplicationFont(filename)
    assert QResource.registerResource(str(resource))
    assert QResource.registerResource(str(modules_resource))
    assert QResource.registerResource(str(output / "native-icons.rcc"))
    a8, payload = A8Manager(), rouke.Manager()
    for manager in (a8, payload):
        manager.values.update(controlAvailable=True, sdkResponding=True, recordingKnown=True,
                              viewKnown=True, viewType=4, localMediaStorageEnabled=True)
    core, style = Core(a8, payload), PreviewStyle()
    qmlRegisterSingletonInstance(Core, "QGroundControl", 1, 0, "QGroundControl", core)
    screen_tools = output / "ScreenTools.qml"
    screen_tools.write_text((STUBS / "ScreenTools.qml").read_text(encoding="utf-8").replace(
        "property bool isMobile: false", "property bool isMobile: layoutTestStyle.mobile\n"
        "    readonly property real minTouchPixels: Math.round(5 * realPixelDensity) / layoutTestStyle.viewportHeight > 0.15\n"
        "                                               ? defaultFontPixelHeight * 3 : Math.round(5 * realPixelDensity)"), encoding="utf-8")
    ui.register_qml("QGroundControl.ScreenTools", "ScreenTools", screen_tools, True)
    palette = output / "QGCPalette.qml"
    palette.write_text((STUBS / "QGCPalette.qml").read_text(encoding="utf-8").replace(
        "QtObject {", 'QtObject {\n    property color colorGreen: "#00e04b"\n    property color colorRed: "#f32836"'), encoding="utf-8")
    ui.register_qml("QGroundControl.Palette", "QGCPalette", palette)
    for name in ("QGCLabel", "QGCColoredImage", "DeadMouseArea", "PipState"):
        ui.register_qml("QGroundControl.Controls", name, ROOT / f"src/QmlControls/{name}.qml")
    qmlRegisterType(TerrainProgressStub, "QGroundControl.Controls", 1, 0, "TerrainProgress")
    qmlRegisterType(QQuickItem, "QGroundControl.FlightDisplay", 1, 0, "PhotoVideoControl")
    qmlRegisterType(QQuickItem, "QGroundControl.FlightMap", 1, 0, "PreviewPlaceholder")
    warnings = []
    ui.qInstallMessageHandler(lambda kind, context, message: warnings.append(message))
    translator = QTranslator()
    if args.translation:
        assert translator.load(args.translation)
        app.installTranslator(translator)
    view = QQuickView()
    view.engine().setImportPathList([str(qt_root / "qml"), "qrc:/qml", "qrc:/qt/qml"])
    view.rootContext().setContextProperty("layoutTestStyle", style)
    view.rootContext().setContextProperty("globals", {"activeVehicle": None})
    view.rootContext().setContextProperty("_rightPanelWidth", 0)
    harness = output / "preview.qml"
    fly_source = (ROOT / "custom/src/FlightDisplay/FlyView.qml").read_text(encoding="utf-8")
    main_view_binding = re.search(r"readonly property string _cameraMainViewKey:\s*([^\n]+)", fly_source)
    assert main_view_binding, "FlyView must bridge the committed PIP main view to the camera column"
    bounds_binding = re.search(r"readonly property Item _cameraSettingsBounds:\s*[^\n]+", fly_source)
    bounds_item = re.search(r"Item\s*\{\s*id:\s*cameraSettingsBounds\b[^}]+\}", fly_source)
    assert bounds_binding and bounds_item, "Use FlyView's actual safe-area bridge in the preview host"
    harness.write_text('''
import QtQuick
import QGroundControl
import QGroundControl.Controls
import Custom.FlightDisplay as CustomFlightDisplay
Rectangle {
    id: previewStage
    objectName: "previewStage"
    width: 380; height: 660
    color: "#14222c"
    property bool settingsStage: false
    property bool mobileStage: false
    property bool pipTestStage: false
    property bool columnActive: true
    property bool includeVideo1: true
    property bool includeVideo2: true
    property real extraBottomInset: 0
    readonly property string _cameraMainViewKey: __MAIN_VIEW_BINDING__
    __BOUNDS_BINDING__
    Item {
        id: widgetLayer
        anchors.fill: parent
        property var totalToolInsets: ({bottomEdgeRightInset: previewStage.mobileStage ? compassReserve.height + 20 : 0})
    }
    QtObject {
        id: customOverlay
        property var totalToolInsets: ({bottomEdgeCenterInset: previewStage.extraBottomInset})
    }
    __BOUNDS_ITEM__
    Item {
        anchors.fill: parent
        visible: parent.pipTestStage
        component PipContent: Rectangle {
            property alias pipState: state
            property alias pipView: state.pipView
            PipState { id: state }
        }
        PipContent { id: mapControl; objectName: "testMap"; color: "#14222c"; pipView: _pipView.item1PipView }
        PipContent { id: videoControl; objectName: "testVideo1"; color: "#19333c"; pipView: _pipView.item2PipView }
        PipContent { id: secondaryVideoControl; objectName: "testVideo2"; color: "#26323a"; pipView: _pipView.item3PipView }
        CustomFlightDisplay.DualPipView {
            id: _pipView
            objectName: "productionPip"
            anchors.left: parent.left; anchors.bottom: parent.bottom
            anchors.margins: 12
            item1: mapControl
            item2: parent.parent.includeVideo1 ? videoControl : null
            item3: parent.parent.includeVideo2 ? secondaryVideoControl : null
            currentItemSettingsKey: "MainFlyWindowView"
            z: 1
        }
    }
    function activateRouke() {
        if (_pipView._lowerItem === secondaryVideoControl) _pipView._activateSlot(1)
        else if (_pipView._upperItem === secondaryVideoControl) _pipView._activateSlot(2)
    }
    function detachRouke() { secondaryVideoControl.pipState.state = secondaryVideoControl.pipState.windowState }
    Text {
        anchors.top: parent.top; anchors.topMargin: 24
        anchors.horizontalCenter: parent.horizontalCenter
        text: "QML COMPONENT PREVIEW"; color: "#718b9c"
        font.family: "Microsoft YaHei"; font.pixelSize: 11; font.letterSpacing: 1.8
    }
    Loader {
        id: controls
        objectName: "productionColumn"
        x: parent.settingsStage || parent.mobileStage || parent.pipTestStage ? parent.width - width - 20 : (parent.width - width) / 2
        active: parent.columnActive
        anchors.top: parent.top
        anchors.topMargin: parent.mobileStage ? 48 : 66
        anchors.bottom: parent.mobileStage ? compassReserve.top : undefined
        anchors.bottomMargin: parent.mobileStage ? 8 : 0
        source: "qrc:/qml/QGroundControl/FlightDisplay/FlyViewTopRightColumnLayout.qml"
    }
    Rectangle {
        id: compassReserve
        objectName: "compassReserve"
        visible: parent.mobileStage
        width: 120 * layoutTestStyle.scale; height: 70 * layoutTestStyle.scale
        anchors.right: parent.right; anchors.rightMargin: 20
        anchors.bottom: parent.bottom; anchors.bottomMargin: 12
        radius: 12; color: "#243945"; border.color: "#476373"
        Text { anchors.centerIn: parent; text: "COMPASS SPACE"; color: "#a9bbc5"; font.pixelSize: 11 }
    }
}
'''.replace("__MAIN_VIEW_BINDING__", main_view_binding.group(1))
       .replace("__BOUNDS_BINDING__", bounds_binding.group(0))
       .replace("__BOUNDS_ITEM__", bounds_item.group(0).replace("id: cameraSettingsBounds", 'id: cameraSettingsBounds; objectName: "productionCameraSettingsBounds"')), encoding="utf-8")
    view.setResizeMode(QQuickView.SizeRootObjectToView)
    view.resize(380, 660)
    view.setSource(QUrl.fromLocalFile(str(harness)))
    view.show()
    QTest.qWait(200)
    assert view.status() != QQuickView.Error, "\n".join(warnings)
    host = view.rootObject()
    column = host.findChild(QQuickItem, "productionColumn").property("item")
    assert column is not None, "\n".join(warnings)

    def named(name):
        result = host.findChild(QObject, name)
        if result is None:
            result = next((item for item in ui.descendants(view.contentItem()) if item.objectName() == name), None)
        assert result is not None, (name, "\n".join(warnings))
        return result

    def click(name):
        item = named(name)
        if item.objectName() in ("cameraTab", "rangeTab", "timeTab"):
            navigation = named("settingsNavigationScroll")
            p = item.mapToItem(navigation.property("contentItem"), QPointF())
            navigation.setProperty("contentY", max(0, min(p.y() - 3,
                                     navigation.property("contentHeight") - navigation.height())))
            QTest.qWait(40)
        assert item.isEnabled(), name
        point = item.mapToScene(QPointF(item.width() / 2, item.height() / 2))
        assert 0 < point.x() < view.width() and 0 < point.y() < view.height(), (name, point)
        QTest.mouseClick(view, Qt.LeftButton, Qt.NoModifier, QPoint(int(point.x()), int(point.y())))
        QTest.qWait(100)

    def capture(name):
        QTest.mouseMove(view, QPoint(8, view.height() - 8))
        QTest.qWait(650)
        assert view.grabWindow().save(str(output / (name + ".png")))

    def tooltip_for(button):
        matches = [obj for obj in button.findChildren(QObject)
                   if "ToolTip" in obj.metaObject().className() and obj.property("timeout") is not None]
        assert len(matches) == 1, (button.objectName(), len(matches))
        return matches[0]

    def assert_tooltip_expires(button):
        tip = tooltip_for(button)
        assert tip.property("timeout") == 2000
        QTest.mouseMove(view, QPoint(8, view.height() - 8))
        QTest.qWait(50)
        point = button.mapToScene(QPointF(button.width() / 2, button.height() / 2)).toPoint()
        QTest.mouseMove(view, point)
        QTest.qWait(750)
        assert tip.property("visible"), button.objectName()
        QTest.qWait(2200)
        assert not tip.property("visible") and button.property("hovered"), "Tooltip expires while the pointer stays put"
        QTest.mouseMove(view, QPoint(8, view.height() - 8))
        QTest.qWait(100)
        QTest.mouseMove(view, point)
        QTest.qWait(750)
        assert tip.property("visible"), "A new hover can show the tooltip again"
        QTest.mouseMove(view, QPoint(8, view.height() - 8))
        QTest.qWait(150)
        assert not tip.property("visible")

    def icon_of(item):
        icons = [child for child in ui.descendants(item)
                 if child.metaObject().indexOfProperty("kind") >= 0 and child.isVisible()]
        assert len(icons) == 1, (item.objectName(), "One operation pictogram is expected")
        return icons[0]

    def surface_of(item):
        return item.property("background") if item.metaObject().indexOfProperty("background") >= 0 else item

    def is_recording_red(color):
        # Distinguish recording red from the darker amber waiting state.
        hue = color.hsvHue()
        return color.hsvSaturationF() > 0.4 and (0 <= hue <= 15 or hue >= 345)

    def ancestor_with_property(item, property_name):
        while item.metaObject().indexOfProperty(property_name) < 0:
            item = item.parentItem()
            assert item is not None, property_name
        return item

    def assert_panel_background(surface):
        assert abs(surface.property("color").alphaF() - 0.70) < 0.005, "Panel background uses 70% opacity"
        assert surface.opacity() == 1, "Text and icons must remain fully opaque"

    def assert_selection_outline(button, *, profile=False):
        background = button.property("background")
        selected = button.property("selected" if profile else "checked")
        assert background.property("selected") == selected, button.objectName()
        result = QQmlExpression(view.engine().rootContext(), background, "border.width").evaluate()
        stroke = result[0] if isinstance(result, tuple) else result
        assert (stroke >= 2) == selected, (button.objectName(), stroke, selected)
        if selected:
            fill = background.property("color")
            assert fill.lightnessF() > 0.8 and fill.alphaF() > 0.9, (button.objectName(), fill.name())
            assert icon_of(button).property("color").lightnessF() < 0.5, button.objectName()

    def assert_equal_panel_widths(record_name):
        selector = ancestor_with_property(named("selectA8"), "selectedCamera")
        panel = ancestor_with_property(named(record_name), "recordingSeconds")
        if record_name == "recordButton":
            rouke.assert_rouke_action_rows(panel, named)
        assert abs(selector.width() - panel.width()) <= 1, ("Selector and actions must have one width", selector.width(), panel.width())
        assert abs(selector.mapToScene(QPointF()).x() - panel.mapToScene(QPointF()).x()) <= 1
        # The former rail was 134 px at the fixture's 20 px base font.
        assert panel.width() < 134 * style.scale_value, "Lower action panel should be narrower"
        for key in ("cameraPanelToggle", "linkPanelToggle", "selectA8", "selectRouke"):
            assert_selection_outline(named(key))
        for surface in (named("cameraSettingsEntries"), selector, panel):
            assert_panel_background(surface)

    def assert_settings_anchor(popup):
        assert_panel_background(popup.property("background"))
        assert_selection_outline(named("cameraTab"))
        assert_selection_outline(named("settingsButton"))
        viewport = named("cameraColumnScroll")
        panel = ancestor_with_property(named("settingsButton"), "settingsOpen")
        assert panel.property("settingsAnchorItem") == viewport, (
            "Settings must anchor to the visible column, including its selector")
        top = viewport.mapToScene(QPointF()).y()
        margin = popup.property("edgeMargin")
        popup_top = popup.property("y")
        assert popup.property("width") <= 384 * style.scale_value + 1
        assert popup.property("height") <= 480 * style.scale_value + 1
        assert popup.property("x") >= 0 and popup_top >= 0
        assert popup.property("x") + popup.property("width") <= view.width() + 1
        assert popup_top + popup.property("height") <= view.height() + 1
        bounds = panel.property("settingsBoundsItem")
        assert bounds is not None, "The host must give settings the same compass-safe viewport as the rail"
        assert bounds == named("productionCameraSettingsBounds"), "Use the actual FlyView bridge rather than the column fallback"
        assert popup_top + popup.property("height") <= bounds.mapToScene(QPointF(0, bounds.height())).y() + 1
        if bounds.mapToScene(QPointF(0, bounds.height())).y() - top - margin >= popup.property("minimumUsableHeight"):
            assert -1 <= popup_top - top <= margin + 1, ("Popup top aligns with the rail inside its safety margin", popup_top, top)
        if viewport.property("contentHeight") > viewport.height() + 1:
            original = viewport.property("contentY")
            viewport.setProperty("contentY", viewport.property("contentHeight") - viewport.height())
            QTest.qWait(50)
            assert abs(popup.property("y") - popup_top) <= 1, "Scrolling the rail must not move its settings popup"
            viewport.setProperty("contentY", original)
            QTest.qWait(50)
        if view.height() >= 600:
            reserve = min(view.height() - 300, view.height() - bounds.height() + 60)
            host.setProperty("extraBottomInset", reserve)
            QTest.qWait(80)
            assert abs(bounds.height() - (view.height() - reserve)) <= 1, "FlyView takes the larger compass/center inset"
            assert popup.property("y") + popup.property("height") <= view.height() - reserve + 1
            host.setProperty("extraBottomInset", 0)
            QTest.qWait(80)

    def sd_snapshot():
        row = named("sdStatusRow")
        return (row.property("known"), row.property("inserted"), row.property("statusText"),
                row.property("statusColor").name())

    def exercise_sd_states(manager, panel, prefix):
        row = named("sdStatusRow")
        contents = next(child for child in row.childItems()
                        if child.metaObject().indexOfProperty("spacing") >= 0)
        center = contents.mapToItem(panel, QPointF(contents.width() / 2, 0)).x()
        # Layouts may align the outer item to a whole device pixel.
        assert abs(center - panel.width() / 2) <= 1.01, (
            "The complete SD icon/label/state row must be centered", prefix,
            center, panel.width(), row.width(), contents.width(), row.x(), contents.x(),
            "grid", row.parentItem().x(), row.parentItem().width(), row.parentItem().implicitWidth(),
            [(child.objectName(), child.width(), child.implicitWidth(), child.parentItem().width())
             for child in ui.descendants(panel) if child.objectName() == "zoomActionsGrid"])
        texts = [str(child.property("text")) for child in ui.descendants(panel)
                 if child.isVisible() and child.metaObject().indexOfProperty("text") >= 0]
        assert not any("LOCAL" in text.upper() or "本地" in text for text in texts), texts
        snapshots = []
        for known, inserted, label in ((False, False, "unknown"), (True, True, "inserted"), (True, False, "absent")):
            manager.update(sdCardStatusKnown=known, sdCardInserted=inserted)
            assert row.property("known") == known and row.property("inserted") == inserted
            color = row.property("statusColor")
            assert (color.green() > color.red()) == (known and inserted), "Only a confirmed inserted card is green"
            if not (known and inserted):
                assert is_recording_red(color), "Unconfirmed/absent cards use the red indicator"
            labels = [str(child.property("text")) for child in ui.descendants(row)
                      if child.isVisible() and child.metaObject().indexOfProperty("text") >= 0]
            assert labels == ["SD"], "The resting status row contains only the dot and SD label"
            snapshots.append(sd_snapshot())
            if known: capture(prefix + "-sd-" + label)
        assert len({snapshot[2] for snapshot in snapshots}) == 3, "Each SD state must have distinct accessible wording"
        manager.update(sdCardStatusKnown=False, sdCardInserted=False)
        return sd_snapshot()

    def photo_press_preview(manager, reference_name, prefix):
        photo, reference = named("photoButton"), named(reference_name)
        surface = surface_of(photo)
        QTest.mouseMove(view, QPoint(8, view.height() - 8))
        QTest.qWait(160)
        assert surface.property("color").alpha() == 0, "Resting shutter must have no filled background"
        assert abs(photo.width() - reference.width()) < 1 and abs(photo.height() - reference.height()) < 1
        assert abs(icon_of(photo).width() - icon_of(reference).width()) < 1, "Operation pictograms share one size"
        point = photo.mapToScene(QPointF(photo.width() / 2, photo.height() / 2))
        before = list(manager.actions)
        QTest.mousePress(view, Qt.LeftButton, Qt.NoModifier, QPoint(int(point.x()), int(point.y())))
        QTest.qWait(160)  # Let the production 90/100 ms press animations settle.
        assert surface.property("color").alpha() > 0, "A held press must provide visible feedback"
        assert manager.actions == before, "Holding the shutter must not dispatch early"
        assert view.grabWindow().save(str(output / (prefix + "-photo-pressed.png")))
        QTest.mouseRelease(view, Qt.LeftButton, Qt.NoModifier, QPoint(int(point.x()), int(point.y())))
        QTest.mouseMove(view, QPoint(8, view.height() - 8))
        QTest.qWait(180)
        assert manager.actions == before + ["photo"], "Release dispatches exactly one photo"
        assert surface.property("color").alpha() == 0, "Release restores the transparent resting state"
        assert view.grabWindow().save(str(output / (prefix + "-photo-released.png")))

    # The camera entry is available before either panel is shown. Opening and
    # closing it is presentation state, not a device command or saved setting.
    assert not column.property("_cameraControlsExpanded")
    assert named("cameraPanelToggle").isVisible()
    assert not named("cameraColumnScroll").isVisible()
    assert not named("selectA8").isVisible()
    collapsed_width = column.width()
    collapsed_top = named("cameraPanelToggle").mapToScene(QPointF()).y()
    assert abs(named("cameraControlDock").height() - named("cameraSettingsEntries").height()) <= 1
    assert named("linkPanelToggle").mapToScene(QPointF()).y() >= named("cameraPanelToggle").mapToScene(QPointF(0, named("cameraPanelToggle").height())).y()
    # The link icon opens the popup directly.
    host.setProperty("settingsStage", True)
    view.resize(1000, 700)
    QTest.qWait(100)
    assert named("activeLinkLabel").property("text") == "Local"
    assert named("linkPanelToggle").property("iconName") == "communication"
    assert named("activeLinkLabel").property("color").name() == "#63717d"
    core.links.finish("local")
    assert named("activeLinkLabel").property("color").name() == "#187653"

    def check_prompt_placement():
        prompt = named("weakSignalPrompt")
        assert prompt.property("visible") and not prompt.property("modal")
        origin = prompt.property("contentItem").mapToScene(QPointF(-prompt.property("leftPadding"),
                                                                  -prompt.property("topPadding")))
        dock = named("cameraControlDock").mapToScene(QPointF())
        assert abs(origin.y() - dock.y()) <= 2 and origin.x() + prompt.property("width") <= dock.x()
        assert origin.x() >= 0 and origin.y() + prompt.property("height") < view.height()
        assert origin.x() >= view.width() / 2 or origin.y() + prompt.property("height") < view.height() / 2

    for confirm in (False, True):
        core.links.prompt = True
        core.links.stateChanged.emit()
        QTest.qWait(80)
        check_prompt_placement()
        if confirm:
            capture("link-weak-signal")
        click("confirmWeakSignal" if confirm else "cancelWeakSignal")
        assert not named("weakSignalPrompt").property("visible")
        assert core.links.actions == (["cellular"] if confirm else [])
        assert named("activeLinkLabel").property("text") == "Local"
    core.links.finish("local")
    core.links.actions.clear()
    click("linkPanelToggle")
    assert column.property("_linkSettingsExpanded") and not column.property("_cameraControlsExpanded")
    link_popup = named("linkSettingsPopup")
    assert link_popup.property("visible") and link_popup.property("selectedPage") == 0
    assert_panel_background(link_popup.property("background"))
    assert_selection_outline(named("communicationLinkButton"))
    assert_selection_outline(named("videoLinkButton"))
    assert host.findChild(QObject, "linkControlPanel") is None
    assert abs(column.width() - collapsed_width) <= 1, "Only the popup expands, not an intermediate rail"
    assert link_popup.property("primaryVideoFact") == core.primaryVideoFact
    assert link_popup.property("secondaryVideoFact") == core.secondaryVideoFact
    for name, size, original, changed in (("overrideRateHzCombo", 4, "20 Hz", 50),
                                           ("qualityThresholdCombo", 46, "4", 5)):
        combo = named(name)
        assert combo.property("count") == size
        assert combo.property("displayText") == original
        click(name)
        assert named(name + "Popup").property("visible")
        if size == 46:
            capture("link-quality-threshold")
        QTest.keyClick(view, Qt.Key_Down)
        QTest.keyClick(view, Qt.Key_Return)
        QTest.qWait(100)
        assert not named(name + "Popup").property("visible")
        assert (core.links.rate if size == 4 else core.links.threshold) == changed
    core.links.set_rate(20)
    core.links.set_threshold(4)

    def video_urls():
        return core.primaryVideoFact.rawValue, core.secondaryVideoFact.rawValue

    def check_cancel_and_disconnect(current, candidate):
        before = video_urls()
        label = named("activeLinkLabel")
        current_label = label.property("text")
        current_stop = named(current + "Disconnect")
        candidate_stop = named(candidate + "Disconnect")
        click(candidate + "LinkProfile")
        assert core.links.pending_profile == candidate and core.links.open_profile == current
        assert named(current + "LinkProfile").property("selected")
        assert not named(candidate + "LinkProfile").property("selected")
        assert not current_stop.isEnabled() and candidate_stop.isEnabled()
        assert candidate_stop.property("text") == QGuiApplication.translate("FlyViewLinkSettings", "Cancel connection")
        assert label.property("text") == current_label and label.property("color").name() == "#187653"
        assert video_urls() == before
        click(candidate + "Disconnect")
        assert not core.links.pending_profile and core.links.open_profile == current
        assert current_stop.isEnabled() and not candidate_stop.isEnabled()
        assert label.property("text") == current_label and label.property("color").name() == "#187653"
        assert video_urls() == before
        click(current + "Disconnect")
        assert not core.links.open_profile and label.property("color").name() == "#63717d"
        assert not current_stop.isEnabled() and not candidate_stop.isEnabled()
        assert video_urls() == before

    capture("link-local")
    assert not named("localEditEndpoint").isEnabled() and named("localDisconnect").isEnabled()
    click("cellularEditEndpoint")
    named("cellularHostEditor").setProperty("text", "999.1.2.3")
    click("cellularSaveEndpoint")
    assert named("cellularHostEditor").isVisible()
    click("cellularCancelEndpoint")
    assert core.links.endpoints["cellular"] == ("119.45.168.211", 62154)
    check_cancel_and_disconnect("local", "cellular")
    assert core.links.actions == ["cellular"]
    core.links.actions.clear()
    capture("link-disconnected")
    click("localEditEndpoint")
    capture("link-edit-local")
    named("localHostEditor").setProperty("text", "192.168.144.126")
    named("localPortEditor").setProperty("text", "14551")
    click("localSaveEndpoint")
    assert core.links.endpoints["local"] == ("192.168.144.126", 14551)
    assert core.links.setEndpoint("local", "192.168.144.125", 14550)
    core.links.finish("local")

    # Outside-press closing must not swallow/reopen the gear's own release.
    click("linkPanelToggle")
    QTest.qWait(180)
    assert not link_popup.property("visible") and not column.property("_linkSettingsExpanded")
    click("linkPanelToggle")
    gear = named("linkPanelToggle")
    gear_point = gear.mapToScene(QPointF(gear.width() / 2, gear.height() / 2)).toPoint()
    QTest.mousePress(view, Qt.LeftButton, Qt.NoModifier, gear_point)
    QTest.qWait(700)
    QTest.mouseRelease(view, Qt.LeftButton, Qt.NoModifier, gear_point)
    QTest.qWait(250)
    assert not link_popup.property("visible"), "A long press must close once without reopening"
    click("linkPanelToggle")
    QTest.mouseClick(view, Qt.LeftButton, Qt.NoModifier, QPoint(12, 250))
    QTest.qWait(200)
    assert not link_popup.property("visible")
    click("linkPanelToggle")
    QTest.keyClick(view, Qt.Key_Escape)
    QTest.qWait(200)
    assert not link_popup.property("visible")
    click("linkPanelToggle")

    assert named("linkSettingsScroll").height() > 0, "The reopened popup must retain its body layout"
    click("cellularLinkProfile")
    assert core.links.actions == ["cellular"], (core.links.actions, link_popup.property("visible"),
        named("cellularLinkProfile").mapToScene(QPointF()), named("cellularLinkProfile").size())
    assert not named("localLinkProfile").isEnabled() and not named("cellularLinkProfile").isEnabled()
    original_secondary = core.secondaryVideoFact.rawValue
    assert not named("localDisconnect").isEnabled() and named("cellularDisconnect").isEnabled()
    core.links.busy, core.links.online, core.links.pending_profile = False, True, ""
    core.links.failure = "切换失败"
    core.links.stateChanged.emit()
    QTest.qWait(80)
    assert named("localLinkProfile").property("selected")
    assert named("linkConnectionStatus").property("color").name() == "#984516"
    assert named("linkConnectionStatus").property("text") == "切换失败"
    assert core.primaryVideoFact.rawValue == "rtsp://192.168.144.25:8554/main.264"
    click("cellularLinkProfile")
    core.links.finish("cellular")
    QTest.qWait(80)
    assert named("cellularLinkProfile").property("selected")
    assert named("activeLinkLabel").property("text") == "4G"
    assert named("activeLinkIcon").property("color").name() == "#187653"
    capture("link-cellular")
    assert_selection_outline(named("cellularLinkProfile"), profile=True)
    assert_selection_outline(named("localLinkProfile"), profile=True)
    check_cancel_and_disconnect("cellular", "local")
    assert core.links.actions == ["cellular", "cellular", "local"]
    core.links.actions.clear()
    core.links.finish("cellular")
    click("videoLinkButton")
    assert link_popup.property("visible") and link_popup.property("selectedPage") == 1
    primary_editor = named("primaryVideoUrlEditor")
    secondary_editor = named("secondaryVideoUrlEditor")
    assert primary_editor.property("text") == "rtsp://119.45.168.211:52154/main.264"
    assert secondary_editor.property("text") == original_secondary

    def enter_video_url(editor_name, value, press_enter=True):
        click(editor_name)
        QTest.keyClick(view, Qt.Key_A, Qt.ControlModifier)
        if value:
            QGuiApplication.clipboard().setText(value)
            QTest.keyClick(view, Qt.Key_V, Qt.ControlModifier)
        else:
            QTest.keyClick(view, Qt.Key_Backspace)
        assert named(editor_name).property("text") == value
        if press_enter:
            QTest.keyClick(view, Qt.Key_Return)
        elif press_enter is False:
            click("communicationLinkButton")  # Editing finishes when leaving the page.
        QTest.qWait(100)

    enter_video_url("primaryVideoUrlEditor", "rtsp://127.0.0.1:8554/camera1")
    assert core.primaryVideoFact.rawValue == "rtsp://127.0.0.1:8554/camera1"
    enter_video_url("secondaryVideoUrlEditor", "rtsp://127.0.0.1:8555/camera2", False)
    assert core.secondaryVideoFact.rawValue == "rtsp://127.0.0.1:8555/camera2"
    click("videoLinkButton")
    # Simulate edits through Application Settings, which owns these same Facts.
    core.primaryVideoFact.rawValue = "rtsp://127.0.0.1:8556/app-settings-primary"
    core.secondaryVideoFact.rawValue = "rtsp://127.0.0.1:8557/app-settings-secondary"
    QTest.qWait(100)
    assert primary_editor.property("text") == core.primaryVideoFact.rawValue
    assert secondary_editor.property("text") == core.secondaryVideoFact.rawValue
    assert abs(primary_editor.width() - secondary_editor.width()) <= 1
    for editor in (primary_editor, secondary_editor):
        result = QQmlExpression(view.engine().rootContext(), editor, "wrapMode === 0").evaluate()
        assert result[0] if isinstance(result, tuple) else result
    click("primaryVideoUrlEditor")
    assert primary_editor.property("activeFocus") and not primary_editor.property("dirty")
    core.primaryVideoFact.rawValue = "rtsp://127.0.0.1:8556/focused-external-update"
    QTest.qWait(80)
    assert primary_editor.property("text") == core.primaryVideoFact.rawValue
    enter_video_url("primaryVideoUrlEditor", "rtsp://127.0.0.1:8558/close-commit", None)
    core.primaryVideoFact.rawValue = "rtsp://127.0.0.1:8556/external-during-draft"
    QTest.qWait(80)
    assert primary_editor.property("text") == "rtsp://127.0.0.1:8558/close-commit"
    click("linkPanelToggle")
    assert core.primaryVideoFact.rawValue == "rtsp://127.0.0.1:8558/close-commit"
    click("linkPanelToggle")
    click("videoLinkButton")
    assert primary_editor.property("text") == core.primaryVideoFact.rawValue
    enter_video_url("secondaryVideoUrlEditor", "")
    assert core.secondaryVideoFact.rawValue == "", "Clearing URL 2 disables the second stream through the shared Fact"
    core.secondaryVideoFact.rawValue = "rtsp://127.0.0.1:8557/app-settings-secondary"
    QTest.qWait(80)
    assert secondary_editor.property("text") == core.secondaryVideoFact.rawValue
    primary_before_switch, secondary_before_switch = video_urls()
    click("communicationLinkButton")
    click("localLinkProfile")
    assert core.links.actions == ["local"]
    assert video_urls() == (primary_before_switch, secondary_before_switch)
    assert named("activeLinkLabel").property("text") == "4G"
    core.links.finish("local")
    QTest.qWait(100)
    assert_selection_outline(named("localLinkProfile"), profile=True)
    assert_selection_outline(named("cellularLinkProfile"), profile=True)
    assert core.primaryVideoFact.rawValue == "rtsp://192.168.144.25:8554/main.264"
    assert core.secondaryVideoFact.rawValue == secondary_before_switch
    click("videoLinkButton")
    assert primary_editor.property("text") == core.primaryVideoFact.rawValue
    assert secondary_editor.property("text") == secondary_before_switch
    click("linkPanelToggle")
    click("linkPanelToggle")
    assert link_popup.property("selectedPage") == 0, "Opening the gear always starts on communication settings"
    # At Android landscape size and enlarged fonts, the link page stays above
    # the compass and scrolls without sending another profile command.
    host.setProperty("mobileStage", True)
    style.mobile_value, style.scale_value, style.viewport_height = True, 1.5, 411
    style.changed.emit()
    style.mobileChanged.emit()
    view.resize(731, 411)
    QTest.qWait(180)
    link_scroll = named("linkSettingsScroll")
    bounds = named("productionCameraSettingsBounds")
    for navigation in ("communicationLinkButton", "videoLinkButton"):
        click(navigation)
        content = link_popup.property("contentItem")
        popup_origin = content.mapToScene(QPointF(-float(link_popup.property("leftPadding")),
                                                 -float(link_popup.property("topPadding"))))
        popup_bottom = popup_origin.y() + float(link_popup.property("height"))
        assert popup_bottom <= bounds.mapToScene(QPointF(0, bounds.height())).y() + 1
        assert popup_origin.x() >= 0
        assert popup_origin.x() + float(link_popup.property("width")) <= view.width() + 1
        assert link_scroll.property("contentHeight") > link_scroll.height()
        link_scroll.setProperty("contentY", link_scroll.property("contentHeight") - link_scroll.height())
        QTest.qWait(100)
        assert link_scroll.property("contentY") > 0, "Both pages remain scrollable at 150% scale"
        capture("link-" + navigation + "-731x411-150")
    assert core.links.actions == ["local"]
    click("linkPanelToggle")
    core.links.prompt = True
    core.links.stateChanged.emit()
    QTest.qWait(100)
    capture("link-weak-signal-731x411-150")
    check_prompt_placement()
    click("cancelWeakSignal")
    click("linkPanelToggle")
    host.setProperty("mobileStage", False)
    style.mobile_value, style.scale_value, style.viewport_height = False, 1.0, 660
    style.changed.emit()
    style.mobileChanged.emit()
    view.resize(1000, 700)
    QTest.qWait(120)
    click("cameraPanelToggle")
    QTest.qWait(150)
    assert not column.property("_linkSettingsExpanded") and not link_popup.property("visible")
    assert column.property("_cameraControlsExpanded")
    click("cameraPanelToggle")
    host.setProperty("settingsStage", False)
    view.resize(380, 660)
    QTest.qWait(100)
    assert_tooltip_expires(named("cameraPanelToggle"))
    before_open = (list(a8.actions), list(payload.actions))
    click("cameraPanelToggle")
    assert column.property("_cameraControlsExpanded")
    assert named("cameraColumnScroll").isVisible()
    assert column.width() > collapsed_width
    entry = named("cameraPanelToggle")
    rail = named("cameraColumnScroll")
    assert rail.mapToScene(QPointF(rail.width(), 0)).x() < entry.mapToScene(QPointF()).x()
    assert abs(entry.mapToScene(QPointF()).y() - rail.mapToScene(QPointF()).y()) <= 1
    assert abs(entry.mapToScene(QPointF()).y() - collapsed_top) <= 1
    assert (a8.actions, payload.actions) == before_open

    if not (args.mobile_only or args.recording_layout_only):
        # Exercise production PIP/PipState and the native column together. The
        # bridge above is taken from FlyView, so a missing/renamed binding does
        # not silently pass through direct writes to the column's selection.
        host.setProperty("pipTestStage", True)
        view.resize(1200, 800)
        QTest.qWait(100)
        pip = named("productionPip")

        def select_main(key):
            expected = {"map": "testMap", "video1": "testVideo1", "video2": "testVideo2"}[key]
            content = named(expected)
            assert pip.property("_fullItem") != content, (key, "Test must click a PIP thumbnail")
            point = content.mapToScene(QPointF(content.width() / 2, content.height() / 2)).toPoint()
            QTest.mouseClick(view, Qt.LeftButton, Qt.NoModifier, point)
            QTest.qWait(100)
            assert pip.property("mainViewKey") == key
            assert host.property("_cameraMainViewKey") == key
            assert column.property("_mainViewKey") == key

        assert pip.property("mainViewKey") == "map"
        click("cameraPanelToggle")
        select_main("video2")
        assert column.property("_selectedCamera") == 1
        assert not column.property("_cameraControlsExpanded")
        assert not named("cameraColumnScroll").isVisible()
        select_main("video1")
        assert column.property("_selectedCamera") == 0
        select_main("map")
        assert column.property("_selectedCamera") == 0
        click("cameraPanelToggle")
        assert column.property("_cameraControlsExpanded")
        click("selectRouke")
        assert column.property("_selectedCamera") == 1
        select_main("video1")
        assert column.property("_selectedCamera") == 0
        click("selectRouke")
        click("cameraPanelToggle")
        assert not column.property("_cameraControlsExpanded")
        click("cameraPanelToggle")
        assert column.property("_selectedCamera") == 0, "Reopening follows the current main video after a manual override"
        click("selectRouke")
        a8.update(sdCardStatusKnown=True, sdCardInserted=True)
        assert column.property("_selectedCamera") == 1, "Ordinary telemetry must preserve a manual selection"
        select_main("map")
        assert column.property("_selectedCamera") == 1, "Mission main view must retain the selected panel"
        select_main("video1")
        assert column.property("_selectedCamera") == 0

        # Collapsing while a zoom press still owns the mouse grab cancels the
        # continuous input, but leaves camera acquisition/recording alone.
        zoom = named("zoomInButton")
        point = zoom.mapToScene(QPointF(zoom.width() / 2, zoom.height() / 2)).toPoint()
        cancelled = a8.actions.count("cancelZoom")
        QTest.mousePress(view, Qt.LeftButton, Qt.NoModifier, point)
        QTest.qWait(500)
        named("cameraPanelToggle").forceActiveFocus()
        QTest.keyClick(view, Qt.Key_Space)
        QTest.qWait(100)
        assert not column.property("_cameraControlsExpanded")
        assert a8.actions.count("cancelZoom") > cancelled
        QTest.mouseRelease(view, Qt.LeftButton, Qt.NoModifier, point)
        click("cameraPanelToggle")

        # A8 continuous zoom is cancelled through the old manager even if a
        # different view becomes main while its mouse grab is still active.
        zoom = named("zoomInButton")
        point = zoom.mapToScene(QPointF(zoom.width() / 2, zoom.height() / 2)).toPoint()
        cancelled = a8.actions.count("cancelZoom")
        payload_before = list(payload.actions)
        QTest.mousePress(view, Qt.LeftButton, Qt.NoModifier, point)
        QTest.qWait(500)
        assert QMetaObject.invokeMethod(host, "activateRouke", Qt.DirectConnection)
        QTest.qWait(100)
        QTest.mouseRelease(view, Qt.LeftButton, Qt.NoModifier, point)
        assert pip.property("mainViewKey") == "video2" and column.property("_selectedCamera") == 1
        assert a8.actions.count("cancelZoom") > cancelled
        assert payload.actions == payload_before, "Switching views must not send a Rouke camera action"

        # The Loader can be constructed after PIP initialization/restoration.
        # Its default A8 index must immediately follow an already-main Video 2.
        host.setProperty("columnActive", False)
        QTest.qWait(80)
        host.setProperty("columnActive", True)
        QTest.qWait(150)
        column = named("productionColumn").property("item")
        assert column.property("_selectedCamera") == 1
        assert not column.property("_cameraControlsExpanded"), "A recreated column starts collapsed"
        click("cameraPanelToggle")
        click("settingsButton")
        popup = named("settingsPopup")
        assert popup.property("visible")
        assert_tooltip_expires(named("read_iso"))
        # Collapse closes overlay popups while preserving the loaded editor,
        # parameter drafts and independently running media sessions.
        editor = named("editor_whiteBalance")
        editor.setProperty("text", "7")
        payload.update(recordingSessionActive=True, recordingSessionCapturing=True,
                       localRecording=True, recordingStopRequired=True)
        before_collapse = list(payload.actions)
        click("cameraPanelToggle")
        QTest.qWait(100)
        assert not popup.property("visible")
        assert not column.property("_cameraControlsExpanded"), "Entry closes both the rail and its settings"
        assert isValid(editor) and editor.property("text") == "7"
        assert payload.actions == before_collapse
        assert payload.values["recordingSessionActive"] and payload.values["localRecording"]
        click("cameraPanelToggle")
        assert column.property("_cameraControlsExpanded")
        QTest.qWait(180)
        click("settingsButton")
        assert named("editor_whiteBalance") == editor and editor.property("text") == "7"
        assert popup.property("visible")
        payload.finish_recording_stop()
        QMetaObject.invokeMethod(popup, "close", Qt.DirectConnection)
        QTest.qWait(180)
        before_switch = list(payload.actions)
        click("viewButton")
        assert payload.actions == before_switch + [5]
        assert named("viewButton").property("caption") == "LR1"
        click("cameraPanelToggle")
        assert not column.property("_cameraControlsExpanded")
        payload.update(pending=False, viewKnown=True, viewType=5)
        click("cameraPanelToggle")
        QTest.qWait(180)
        assert named("viewButton").property("caption") == "OV"
        click("viewButton")
        assert payload.actions == before_switch + [5, 4]
        payload.update(pending=False, viewType=4)
        assert named("viewButton").property("caption") == "LR1"
        click("settingsButton")
        select_main("video1")
        assert column.property("_selectedCamera") == 0
        assert not isValid(popup) or not popup.property("visible"), "Automatic panel switch must close the settings popup"

        # Detaching/returning a thumbnail and hiding PIP do not change main.
        assert QMetaObject.invokeMethod(host, "detachRouke", Qt.DirectConnection)
        QTest.qWait(80)
        assert pip.property("mainViewKey") == "video1" and column.property("_selectedCamera") == 0
        for window in QGuiApplication.topLevelWindows():
            if window != view and window.isVisible():
                window.close()
        QTest.qWait(80)
        pip.setProperty("show", False)
        QTest.qWait(30)
        assert column.property("_selectedCamera") == 0
        pip.setProperty("show", True)

        payload.update(enabled=False)
        select_main("video2")
        assert column.property("_selectedCamera") == 0, "A disabled module must not be selected"
        payload.update(enabled=True)
        assert column.property("_selectedCamera") == 1, "Enabling the main video's module must select it"
        a8.update(enabled=False)
        select_main("video1")
        assert column.property("_selectedCamera") == 1
        a8.update(enabled=True)
        assert column.property("_selectedCamera") == 0
        select_main("video2")
        warnings_before_removal = len(warnings)
        host.setProperty("includeVideo2", False)
        QTest.qWait(100)
        # The existing PipState restoration emits eight transient anchor
        # warnings after a detached view later becomes main and is removed.
        # Reproduced against the unmodified DualPipView. Limit this allowance
        # to this transition and verify its final hierarchy; all other stages
        # retain the normal strict QML-warning check.
        removal_warnings = warnings[warnings_before_removal:]
        assert len(removal_warnings) in (0, 8), removal_warnings
        assert all(message.endswith("QML PipContent: Cannot anchor to an item that isn't a parent or sibling.")
                   for message in removal_warnings), removal_warnings
        del warnings[warnings_before_removal:]
        assert pip.property("mainViewKey") == "map"
        assert pip.property("_fullItem") == named("testMap")
        assert named("testMap").parentItem() == pip.parentItem()
        assert column.property("_selectedCamera") == 1, "Video removal falls back to map without changing the panel"
        host.setProperty("includeVideo2", True)
        QTest.qWait(100)
        assert pip.property("mainViewKey") == "map" and column.property("_selectedCamera") == 1
        # Recreate the entire host with a persisted Video 2 main-view choice,
        # exercising the real PIP initialization and column creation order.
        core.settings["MainFlyWindowView"] = "video2"
        view.setSource(QUrl())
        QTest.qWait(80)
        view.setSource(QUrl.fromLocalFile(str(harness)))
        QTest.qWait(200)
        assert view.status() != QQuickView.Error, "\n".join(warnings)
        host = view.rootObject()
        column = named("productionColumn").property("item")
        pip = named("productionPip")
        assert pip.property("mainViewKey") == "video2"
        assert column.property("_selectedCamera") == 1, "Restored Video 2 must initialize the Rouke panel"
        assert not column.property("_cameraControlsExpanded")
        click("cameraPanelToggle")
        host.setProperty("pipTestStage", True)
        select_main("map")
        assert column.property("_selectedCamera") == 1
        click("selectA8")
        # Reset only fixture state for the existing action/visual scenarios.
        a8.update(sdCardStatusKnown=False, sdCardInserted=False)
        a8.actions.clear()
        payload.actions.clear()
        host.setProperty("pipTestStage", False)
        view.resize(380, 660)
        QTest.qWait(100)
        if args.pip_only:
            view.setSource(QUrl())
            QTest.qWait(60)
            rouke.assert_no_qml_warnings(warnings)
            print("PASS: direct gear popup and short/long press/outside/ESC close; vertical navigation, shared dual RTSP Facts, editing/clearing/draft protection/external updates; local/4G changes only URL 1; 150% mobile scroll and bounds; default-collapsed camera entry, PIP/main-video synchronization, preserved drafts/media, timed tooltips, restored main view, module changes, detach/hide, zoom and popup cleanup; no unexpected QML warnings")
            view.close()
            return

    if not (args.mobile_only or args.recording_layout_only):
        assert_equal_panel_widths("videoButton")
        capture("01-a8-controls")
        photo_press_preview(a8, "zoomInButton", "01a-a8")
        a8_panel = named("videoButton").parentItem()
        while a8_panel.metaObject().indexOfProperty("recordingSeconds") < 0:
            a8_panel = a8_panel.parentItem()
        frame_radius = a8_panel.property("radius")
        assert 0 < frame_radius < a8_panel.width() * 0.25, "A8 uses a rounded rectangular frame"
        idle_width, video_width = a8_panel.width(), named("videoButton").width()
        unknown_sd = exercise_sd_states(a8, a8_panel, "01c-a8")
        video_icon = icon_of(named("videoButton"))
        resting_record_color = video_icon.property("color")
        a8.update(recordingSessionActive=True, cameraRecordingPending=True)
        QTest.qWait(160)
        assert not is_recording_red(video_icon.property("color")), "Pending intent is not confirmed recording"
        assert sd_snapshot() == unknown_sd, "Recording intent must not imply that an SD card is inserted"
        capture("01d-a8-recording-pending")
        a8.update(cameraRecordingPending=False, recordingSessionCapturing=True, recordingSessionActive=True,
                  recording=True, localRecording=True)
        a8_panel.setProperty("recordingSeconds", 5025)
        QTest.qWait(60)
        assert abs(a8_panel.width() - idle_width) < 1
        assert abs(named("videoButton").width() - video_width) < 1
        timer_label = named("videoStatusLabel")
        assert timer_label.property("paintedWidth") <= timer_label.width() + 1
        assert video_icon.property("kind") == "recordStop" and is_recording_red(video_icon.property("color"))
        assert sd_snapshot() == unknown_sd, "Confirmed capture still must not fabricate SD presence"
        capture("01b-a8-long-recording")
        a8.update(recordingSessionCapturing=False, recordingSessionActive=False, recording=False, localRecording=False)
        a8.recordingSessionStateChanged.emit()
        QTest.qWait(160)
        assert video_icon.property("kind") == "record" and video_icon.property("color") == resting_record_color
        for name in ("zoomInButton", "zoomOutButton", "photoButton", "videoButton"):
            click(name)
        assert all(action in a8.actions for action in ("zoomIn", "zoomOut", "photo", "video")), a8.actions
        zoom = named("zoomInButton")
        point = zoom.mapToScene(QPointF(zoom.width() / 2, zoom.height() / 2))
        tap_count = a8.actions.count("zoomIn")
        QTest.mousePress(view, Qt.LeftButton, Qt.NoModifier, QPoint(int(point.x()), int(point.y())))
        QTest.qWait(500)
        QTest.mouseRelease(view, Qt.LeftButton, Qt.NoModifier, QPoint(int(point.x()), int(point.y())))
        QTest.qWait(80)
        assert any(isinstance(action, tuple) and action[0] == "hold" for action in a8.actions), a8.actions
        assert "stopZoom" in a8.actions and a8.actions.count("zoomIn") == tap_count
        # Switch using the real keyboard-enabled selector while a zoom hold is
        # still active. Disposal must cancel A8 using its original manager.
        cancelled_before_switch = a8.actions.count("cancelZoom")
        QTest.mousePress(view, Qt.LeftButton, Qt.NoModifier, QPoint(int(point.x()), int(point.y())))
        QTest.qWait(500)
        named("selectRouke").forceActiveFocus()
        QTest.keyClick(view, Qt.Key_Space)
        QTest.qWait(150)
        QTest.mouseRelease(view, Qt.LeftButton, Qt.NoModifier, QPoint(int(point.x()), int(point.y())))
        assert column.property("_selectedCamera") == 1
        assert a8.actions.count("cancelZoom") > cancelled_before_switch, a8.actions
        assert payload.actions == [], "A8 disposal must not call into the Rouke manager"
        rouke_panel = named("settingsButton").parentItem()
        while rouke_panel.metaObject().indexOfProperty("settingsOpen") < 0:
            rouke_panel = rouke_panel.parentItem()
        assert abs(rouke_panel.property("radius") - frame_radius) < 1, "Payload frames share one corner radius"
        assert_equal_panel_widths("recordButton")
        payload.update(sdCardStatusKnown=True, sdCardInserted=True,
                       cameraParameters={"photoMode": 0, "triggerPhoto": 0})
        assert named("focusModeButton").property("caption") == "MF" and not named("focusButton").isEnabled()
        if args.translation:
            assert named("focusButton").property("caption") == "对焦"
            assert named("saveFocusValueButton").property("caption") == "存储"
        capture("02-rouke-controls")
        payload.acknowledge("focusMode", 0)
        capture("02-rouke-af-s")
        payload.acknowledge("focusMode", 4)
        payload.focusValueSaved.emit()
        capture("02-rouke-mf-saved")
        payload.update(sdCardStatusKnown=False, sdCardInserted=False, cameraParameters={})
        photo_press_preview(payload, "centerButton", "02a-rouke")
        unknown_sd = exercise_sd_states(payload, rouke_panel, "02c-rouke")
        assert host.findChild(QObject, "stopButton") is None, "Rouke presents one recording toggle"
        record_icon = icon_of(named("recordButton"))
        resting_record_color = record_icon.property("color")
        rail_width, record_width = rouke_panel.width(), named("recordButton").width()
        click("recordButton")
        assert payload.actions[-1] == "start"
        QTest.qWait(160)
        assert not is_recording_red(record_icon.property("color")), "Pending intent is not confirmed recording"
        assert sd_snapshot() == unknown_sd
        assert named("recordButton").isEnabled() and record_icon.property("kind") == "recordStop"
        capture("02d-rouke-recording-pending")
        click("recordButton")
        assert payload.actions[-1] == "stop", "The same button stops a start that is awaiting its ACK"
        # The transport's C++ tests decide when this obligation persists. The UI
        # must respect a supplied stop obligation after a rejected/lost response.
        payload.update(pending=False, cameraRecordingPending=False, lastError="Stop acknowledgement timed out")
        QTest.qWait(160)
        assert not is_recording_red(record_icon.property("color"))
        assert record_icon.property("kind") == "recordStop" and named("recordButton").isEnabled()
        capture("02e-rouke-recording-retry")
        click("recordButton")
        assert payload.actions[-1] == "stop", "A retained stop obligation must never restart recording"
        payload.finish_recording_stop()
        QTest.mouseMove(view, QPoint(8, view.height() - 8))
        QTest.qWait(160)
        assert record_icon.property("kind") == "record" and record_icon.property("color") == resting_record_color
        click("recordButton")
        assert payload.actions[-1] == "start"
        payload.update(pending=False, cameraRecordingPending=False, recordingSessionCapturing=True,
                       recordingSessionActive=True, recording=True, localRecording=True)
        rouke_panel.setProperty("recordingSeconds", 5025)
        QTest.qWait(150)
        assert is_recording_red(record_icon.property("color")), "Confirmed recording is red"
        assert record_icon.property("kind") == "recordStop"
        assert abs(rouke_panel.width() - rail_width) < 1 and abs(named("recordButton").width() - record_width) < 1
        timer_label = named("videoStatusLabel")
        assert timer_label.property("paintedWidth") <= timer_label.width() + 1
        assert sd_snapshot() == unknown_sd
        capture("02b-rouke-recording")
        click("recordButton")
        assert payload.actions[-1] == "stop"
        payload.finish_recording_stop()
        QTest.mouseMove(view, QPoint(8, view.height() - 8))
        QTest.qWait(160)
        assert record_icon.property("kind") == "record" and record_icon.property("color") == resting_record_color
        previous_actions = list(payload.actions)
        click("viewButton")
        assert payload.actions == previous_actions + [5]
        assert named("viewButton").property("caption") == "LR1"
        payload.update(pending=False, viewKnown=True, viewType=5)
        assert named("viewButton").property("caption") == "OV"
        capture("03-rouke-ov")
        # The same production column and camera selector remain visible next to
        # the expanded settings; there is no fabricated navigation in this host.
        host.setProperty("settingsStage", True)
        view.resize(880, 900)
        QTest.qWait(120)
        refreshes_before = payload.refresh_requests
        click("settingsButton")
        QTest.qWait(160)
        popup = named("settingsPopup")
        assert popup.property("visible")
        rouke.assert_control_fonts(named)
        assert_settings_anchor(popup)
        assert payload.actions == previous_actions + [5], "Opening settings must not send a write"
        assert payload.refresh_requests == refreshes_before, "Settings only displays the cache"
        camera = named("cameraSettingsScroll")
        for fraction, label in ((0, "04-camera-upper"), (0.5, "05-camera-middle"), (1, "06-camera-lower")):
            camera.setProperty("contentY", max(0, camera.property("contentHeight") - camera.height()) * fraction)
            capture(label)
        click("rangeTab")
        for key, text in (("photoMode", "Manual capture"), ("triggerPhoto", "Off")):
            assert not named("parameter_" + key).property("known")
            assert named("parameter_" + key).property("valid")
            assert named("choice_" + key).property("currentIndex") == 0
            assert named("choice_" + key).property("displayText") == app.translate("RoukeCameraSettings", text)
        assert payload.actions == previous_actions + [5]
        capture("07-range-default")
        ranging = named("rangeSettingsScroll")
        ranging.setProperty("contentY", max(0, ranging.property("contentHeight") - ranging.height()))
        capture("08-range-lower")
        # Verify both surfaces in the flight-view host while the settings popup stays open.
        previous_parameters = dict(payload.values["cameraParameters"])
        payload.update(cameraParameters=dict(previous_parameters, photoMode=1, triggerPhoto=1))
        assert named("tofPhotoModeButton").property("checked")
        assert named("choice_triggerPhoto").property("currentIndex") == 1
        capture("08-tof-active")
        payload.update(cameraParameters=dict(previous_parameters, photoMode=1, triggerPhoto=0))
        payload.photoCaptureCompleted.emit()
        assert not named("tofPhotoModeButton").property("checked")
        assert not named("manualPhotoModeButton").property("checked")
        assert named("choice_photoMode").property("currentIndex") == 1
        assert named("choice_triggerPhoto").property("currentIndex") == 0
        capture("08-tof-completed")
        payload.update(cameraParameters=previous_parameters)
        click("timeTab")
        payload.update(timeSyncStates={target: {"status": "success", "message": app.translate("RoukePayloadController", "Time synchronization confirmed by the device."),
                                               "time": QDateTime.currentDateTime().toString("yyyy-MM-dd HH:mm:ss t")}
                                       for target in ("osdk", "psdk")})
        capture("08b-device-time-confirmed-preview")
        payload.update(timeSyncStates={})
        # Actual production selector disposes the Rouke rail and its popup.
        click("selectA8")
        assert column.property("_selectedCamera") == 0
        assert not isValid(popup) or not popup.property("visible")
        capture("09-a8-settings-closed")

    # Match FlyViewWidgetLayer's top/bottom anchoring above the instruments.
    # The compass is a labelled space reservation, not a fabricated QGC view.
    host.setProperty("settingsStage", False)
    host.setProperty("mobileStage", True)
    style.mobile_value = True
    touch_device = QTest.createTouchDevice()

    def reveal(item):
        scroll = named("cameraColumnScroll")
        for _ in range(25):
            p = item.mapToItem(scroll, QPointF(0, 0))
            if p.y() >= -0.5 and p.y() + item.height() <= scroll.height() + 0.5:
                return
            direction = 120 if p.y() < 0 else -120
            wheel_point = scroll.mapToScene(QPointF(2, scroll.height() / 2))
            QTest.wheelEvent(view, wheel_point, QPoint(0, direction))
            QTest.qWait(50)
        view.grabWindow().save(str(output / "mobile-scroll-failure.png"))
        raise AssertionError(("Action cannot be scrolled into view", item.objectName(), p, item.height(),
                              scroll.height(), scroll.property("contentY"), scroll.property("contentHeight")))

    def touch_scroll(scroll, start_item=None):
        scroll.setProperty("contentY", 0)
        if start_item is not None:
            reveal(start_item)
            start = start_item.mapToScene(QPointF(start_item.width() / 2, start_item.height() / 2))
        else:
            start = scroll.mapToScene(QPointF(scroll.width() / 2, scroll.height() * 0.8))
        origin = scroll.property("contentY")
        direction = 1 if origin > 0 else -1
        gesture = QTest.touchEvent(view, touch_device, False)
        gesture.press(0, QPoint(round(start.x()), round(start.y())), view).commit()
        QTest.qWait(30)
        for step in range(1, 6):
            gesture.move(0, QPoint(round(start.x()), round(start.y() + direction * step * scroll.height() * 0.07)), view).commit()
            QTest.qWait(30)
        gesture.release(0, QPoint(round(start.x()), round(start.y() + direction * scroll.height() * 0.35)), view).commit()
        QTest.qWait(150)
        if abs(scroll.property("contentY") - origin) < 1:
            view.grabWindow().save(str(output / "mobile-touch-failure.png"))
        assert abs(scroll.property("contentY") - origin) >= 1, (
            "A finger drag must scroll the column", start_item.objectName() if start_item else "column gap",
            origin, scroll.property("contentY"), scroll.property("contentHeight"), scroll.height())
        scroll.setProperty("contentY", 0)

    def click_mobile(name):
        reveal(named(name))
        click(name)

    def offline_settings_preview(width, height, scale):
        before = list(payload.actions)
        # A configured endpoint permits read-only first-response probes.
        # Parameter writes still require a responding device.
        payload.update(controlAvailable=True, sdkResponding=False, lastError="")
        refreshes_before = payload.refresh_requests
        click_mobile("settingsButton")
        QTest.qWait(160)  # Wait for the popup entrance transition.
        assert payload.refresh_requests == refreshes_before
        popup = named("settingsPopup")
        assert popup.property("visible") and popup.property("selectedPage") == 0
        assert_settings_anchor(popup)
        navigation = named("settingsNavigationScroll")
        if navigation.property("contentHeight") > navigation.height():
            point = navigation.mapToScene(QPointF(navigation.width() / 2, navigation.height() / 2))
            QTest.wheelEvent(view, point, QPoint(0, -120))
            QTest.qWait(60)
            assert navigation.property("contentY") > 0, "Overflowing icon navigation must support the mouse wheel"
            touch_scroll(navigation)
        camera_form = named("cameraSettingsScroll")
        iso_position = named("editor_iso").mapToItem(camera_form.property("contentItem"), QPointF())
        camera_form.setProperty("contentY", max(0, min(iso_position.y() - 10,
                                                       camera_form.property("contentHeight") - camera_form.height())))
        QTest.qWait(60)
        assert named("editor_iso").isEnabled()
        click("editor_iso")
        QTest.keyClick(view, Qt.Key_A, Qt.ControlModifier)
        QTest.keyClick(view, Qt.Key_1)
        QTest.keyClick(view, Qt.Key_2)
        assert named("parameter_iso").property("draftValue") == 12, (
            "Offline numeric edit", width, height, scale, named("editor_iso").property("text"))
        for item in host.findChildren(QObject):
            if item.objectName().startswith("apply_"):
                assert not item.isEnabled(), ("Offline parameter write enabled", item.objectName())
            elif item.objectName().startswith("read_"):
                assert item.isEnabled(), ("Offline GET probe unavailable", item.objectName())
        if width == 800 and scale == 1:
            capture("offline-camera-settings")
        click("timeTab")
        assert popup.property("selectedPage") == 2
        time_form = named("timeSettingsScroll")
        # Clock tools remain usable with a configured endpoint while the
        # payload is offline. Verify actual mobile touch targets can scroll
        # clear of the header/footer at normal and enlarged font sizes.
        for target in ("osdk", "psdk"):
            sync = named("syncTime_" + target)
            p = sync.mapToItem(time_form.property("contentItem"), QPointF())
            time_form.setProperty("contentY", max(0, min(p.y() - 10,
                                                time_form.property("contentHeight") - time_form.height())))
            QTest.qWait(60)
            point = sync.mapToItem(time_form, QPointF())
            assert sync.isEnabled(), "Clock sync does not require payload liveness"
            assert point.y() >= -1 and point.y() + sync.height() <= time_form.height() + 1
            assert sync.height() >= 32 * scale
            capture(f"mobile-time-sync-{target}-{width}x{height}-{scale}")
        capture(f"mobile-time-sync-{width}x{height}-{scale}")
        assert payload.actions == before, "Scrolling clock tools must not send requests"
        click("rangeTab")
        assert popup.property("selectedPage") == 1
        ranging = named("rangeSettingsScroll")
        # Scroll editable rows into view without making the popup taller.
        def reveal_field(name):
            item = named(name)
            p = item.mapToItem(ranging.property("contentItem"), QPointF())
            ranging.setProperty("contentY", max(0, min(p.y() - 10,
                                                       ranging.property("contentHeight") - ranging.height())))
            QTest.qWait(60)
        reveal_field("choice_triggerPhoto")
        assert not named("parameter_triggerPhoto").property("known")
        assert named("parameter_triggerPhoto").property("valid")
        assert named("choice_triggerPhoto").property("currentIndex") == 0
        assert named("choice_triggerPhoto").property("displayText") == app.translate("RoukeCameraSettings", "Off")
        click("choice_triggerPhoto")
        QTest.keyClick(view, Qt.Key_End)
        QTest.keyClick(view, Qt.Key_Return)
        QTest.qWait(60)
        assert named("parameter_triggerPhoto").property("draftValue") == 1
        assert not named("apply_triggerPhoto").isEnabled()
        reveal_field("apply_triggerPhoto")
        point = named("apply_triggerPhoto").mapToScene(QPointF(named("apply_triggerPhoto").width() / 2,
                                                              named("apply_triggerPhoto").height() / 2))
        QTest.mouseClick(view, Qt.LeftButton, Qt.NoModifier, QPoint(round(point.x()), round(point.y())))
        assert payload.actions == before, "Offline trigger drafts must never send a capture command"
        # Select Off explicitly before capturing the user preview.
        reveal_field("choice_triggerPhoto")
        click("choice_triggerPhoto")
        QTest.keyClick(view, Qt.Key_Home)
        QTest.keyClick(view, Qt.Key_Return)
        QTest.qWait(60)
        assert named("parameter_triggerPhoto").property("draftValue") == 0
        if width == 800 and scale == 1:
            capture("offline-range-settings")
        reveal_field("editor_distanceThreshold")
        click("editor_distanceThreshold")
        QTest.keyClick(view, Qt.Key_A, Qt.ControlModifier)
        QTest.keyClick(view, Qt.Key_5)
        QTest.keyClick(view, Qt.Key_0)
        assert named("editor_distanceThreshold").property("text") == "50"
        assert named("parameter_distanceThreshold").property("draftValue") == 5000
        assert not named("apply_distanceThreshold").isEnabled()
        assert payload.actions == before
        click("cameraTab")
        payload.update(sdkResponding=True)
        assert popup.property("visible") and named("parameter_iso").property("draftValue") == 12
        assert payload.actions == before, "Reconnection must not apply a saved draft"
        assert payload.refresh_requests == refreshes_before, "Navigation and connectivity changes must not send reads"
        if width == 800 and scale == 1:
            # Actual QML with simulated response state, solely for UI previews.
            payload.update(timeSyncStates={target: {"status": "success",
                "message": app.translate("RoukePayloadController", "Time synchronization confirmed by the device."),
                "time": QDateTime.currentDateTime().toString("yyyy-MM-dd HH:mm:ss t")}
                for target in ("osdk", "psdk")})
            for tab, form, label in (("cameraTab", camera_form, "camera"),
                                     ("rangeTab", ranging, "range"), ("timeTab", time_form, "time")):
                click(tab)
                form.setProperty("contentY", 0)
                capture("preview-" + label + "-800x480")
            payload.update(timeSyncStates={})
            click("cameraTab")
        payload.update(sdkResponding=False)
        assert popup.property("visible"), "The page must remain open when the device disconnects"
        assert named("parameter_iso").property("draftValue") == 12
        assert named("editor_iso").isEnabled() and not named("apply_iso").isEnabled()
        # Real keyboard navigation activates the selector even on a small
        # screen where the popup covers it; disposal must close the popup.
        cancellations_before = payload.refresh_cancellations
        named("selectA8").forceActiveFocus()
        QTest.keyClick(view, Qt.Key_Space)
        QTest.qWait(160)
        assert column.property("_selectedCamera") == 0
        assert not isValid(popup) or not popup.property("visible")
        assert payload.refresh_cancellations == cancellations_before, "Payload switching must not cancel backend event reads"
        assert payload.actions == before
        click_mobile("selectRouke")
        QTest.qWait(160)

    def recording_status_geometry(manager, record_name):
        record = named(record_name)
        panel = ancestor_with_property(record, "recordingSeconds")
        label = named("videoStatusLabel")
        sd = named("sdStatusRow")
        idle_height, idle_width = record.height(), panel.width()
        idle_sd_y = sd.mapToItem(panel, QPointF()).y()
        assert not label.isVisible() and label.property("text") == ""
        expected_height = panel.property("actionSize" if record_name == "videoButton" else "recordingActionSize")
        assert abs(record.height() - expected_height) <= 1, "Idle recording has no empty status slot"
        icon = icon_of(record)
        assert icon.property("kind") == "record" and icon.property("color").name() == "#152733"
        assert icon.metaObject().indexOfProperty("accentColor") < 0, "Recording uses the restored single-color pictogram"
        manager.update(controlAvailable=False, sdkResponding=False)
        QTest.qWait(120)
        assert not record.isEnabled() and icon.property("color").name() == "#8795a3"
        manager.update(controlAvailable=True, sdkResponding=True)

        for phase in ("starting", "recording", "stopping-active", "failed", "stopping"):
            capturing = phase in ("recording", "stopping-active")
            waiting = phase in ("starting", "stopping-active", "stopping")
            manager.update(recordingSessionActive=True, recordingStopRequired=True,
                           recordingSessionCapturing=capturing, recording=capturing,
                           localRecording=capturing, cameraRecordingPending=waiting,
                           localRecordingPending=False, pending=waiting,
                           lastError="Recording request failed" if phase == "failed" else "")
            panel.setProperty("recordingSeconds", 5025)
            QTest.qWait(120)
            assert icon.property("kind") == "recordStop", phase
            assert icon.property("color").name() == ("#c73d4d" if capturing else "#96621d"), phase
            assert label.isVisible() and label.property("text"), phase
            assert abs(panel.width() - idle_width) <= 1, "Status changes retain rail width"
            assert record.height() > idle_height, (phase, record.height(), idle_height)
            assert label.property("paintedWidth") <= label.width() + 1, phase
            assert label.property("paintedHeight") <= label.height() + 1, phase
            label_position = label.mapToItem(record, QPointF())
            assert label_position.y() >= -1 and label_position.y() + label.height() <= record.height() + 1, phase
            sd_y = sd.mapToItem(panel, QPointF()).y()
            assert sd_y > idle_sd_y, "SD status moves down with the active recording status"
            for name in (record_name, "photoButton"):
                action = named(name)
                bottom = action.mapToItem(panel, QPointF(0, action.height())).y()
                assert bottom <= sd_y + 1, (phase, name, bottom, sd_y)
            assert sd_y + sd.height() <= panel.height() + 1, phase
            reveal(record)
            reveal(sd)
            scroll = named("cameraColumnScroll")
            assert scroll.mapToScene(QPointF(0, scroll.height())).y() <= named("compassReserve").mapToScene(QPointF()).y() - 7
            assert record.isEnabled(), "A pending or failed recording must remain stoppable"
        manager.finish_recording_stop()
        QTest.qWait(100)
        assert not label.isVisible() and label.property("text") == ""
        assert abs(record.height() - idle_height) <= 1
        assert abs(sd.mapToItem(panel, QPointF()).y() - idle_sd_y) <= 1

    if args.recording_layout_only:
        for width, height, scale in ((1280, 720, 1.0), (731, 411, 1.0), (800, 480, 1.5)):
            style.scale_value, style.viewport_height = scale, height
            style.changed.emit()
            style.mobileChanged.emit()
            view.resize(width, height)
            QTest.qWait(100)
            for manager, selector, record_name in ((a8, "selectA8", "videoButton"),
                                                   (payload, "selectRouke", "recordButton")):
                manager.finish_recording_stop()
                manager.update(controlAvailable=True, sdkResponding=True)
                click_mobile(selector)
                recording_status_geometry(manager, record_name)
            center = named("centerButton")
            assert not center.property("caption") and center.property("text"), "Center has an icon and an accessible name"
            # Only the confirmed capture mode gets the persistent outline.
            for mode in (1, 0):
                payload.update(cameraParameters={"photoMode": mode, "triggerPhoto": mode})
                QTest.mouseMove(view, QPoint(8, view.height() - 8))
                QTest.qWait(120)
                rouke.assert_rouke_action_rows(ancestor_with_property(center, "recordingSeconds"), named)
                for name in ("tofPhotoModeButton", "manualPhotoModeButton"):
                    button = named(name)
                    caption = next(child for child in ui.descendants(button)
                                   if child.property("text") == button.property("caption") and child.isVisible())
                    assert_selection_outline(button)
                    assert button.property("checked") == (name == ("tofPhotoModeButton" if mode else "manualPhotoModeButton"))
                    if not button.property("checked"):
                        assert button.property("background").property("color").alphaF() == 0
                    assert caption.property("color").name() == ("#14232e" if button.property("checked") else "#3d5262"), "Confirmed mode highlights its caption"
                    assert icon_of(button).property("color").name() == ("#14232e" if button.property("checked") else "#152733")
                    reveal(button)
        view.setSource(QUrl())
        QTest.qWait(60)
        rouke.assert_no_qml_warnings(warnings)
        print("PASS: both camera rails idle/pending/recording/failure/stop geometry, readable status, SD movement without overlap, compact idle return, recording STOP reachability and compass/scroll bounds; aligned focus and capture rows with full touch targets, light selected background with a distinct outline and dark icon/caption; no QML warnings")
        view.close()
        return

    for width, height, scale in ((731, 411, 1.0), (800, 480, 1.0),
                                 (731, 411, 1.5), (800, 480, 1.5)):
        style.scale_value, style.viewport_height = scale, height
        style.changed.emit()
        style.mobileChanged.emit()
        view.resize(width, height)
        QTest.qWait(180)
        entry_before = named("cameraPanelToggle").mapToScene(QPointF(named("cameraPanelToggle").width(), 0))
        click("cameraPanelToggle")
        assert not column.property("_cameraControlsExpanded")
        entry_after = named("cameraPanelToggle").mapToScene(QPointF(named("cameraPanelToggle").width(), 0))
        # Qt Quick rounds separate layout widths at fractional font scales.
        assert (entry_before - entry_after).manhattanLength() <= 2, ("The persistent entry must not jump when collapsed", width, height, scale, entry_before, entry_after)
        assert abs(named("cameraControlDock").height() - named("cameraSettingsEntries").height()) <= 1
        click("cameraPanelToggle")
        assert (entry_before - named("cameraPanelToggle").mapToScene(QPointF(named("cameraPanelToggle").width(), 0))).manhattanLength() <= 2
        for manager, selector, prefix, action_names, record_name in (
                (a8, "selectA8", "a8", ("zoomInButton", "zoomOutButton", "photoButton", "videoButton"), "videoButton"),
                (payload, "selectRouke", "rouke", ("viewButton", "focusModeButton", "centerButton", "settingsButton", "photoButton", "recordButton", "focusButton", "saveFocusValueButton", "tofPhotoModeButton", "manualPhotoModeButton"), "recordButton")):
            manager.finish_recording_stop()
            manager.update(controlAvailable=True, sdkResponding=True, lastError="")
            if prefix == "rouke":
                manager.acknowledge("focusMode", 0)
            click_mobile(selector)
            QTest.qWait(160)
            scroll = named("cameraColumnScroll")
            compass = named("compassReserve")
            assert named("cameraActionsGrid").property("columns") == 2
            assert_equal_panel_widths(record_name)
            viewport_bottom = scroll.mapToScene(QPointF(0, scroll.height())).y()
            assert viewport_bottom <= compass.mapToScene(QPointF(0, 0)).y() - 7, "Camera viewport overlaps compass"
            assert scroll.property("clip") and scroll.height() > 90 * scale
            if prefix == "rouke" and (width, height, scale) == (800, 480, 1.0):
                assert scroll.property("contentHeight") <= scroll.height() + 1, (
                    "The idle rail should fit above the compass", scroll.property("contentHeight"), scroll.height())
            if scroll.property("contentHeight") > scroll.height() + 1:
                touch_scroll(scroll)
            minimum_touch = max(20, 20 * scale * 2.25)
            online_icon_colors = {}
            for name in action_names:
                item = named(name)
                assert item.width() + 1 >= minimum_touch and item.height() + 1 >= minimum_touch, (
                    "Mobile touch targets must not shrink", name, item.width(), item.height(), minimum_touch)
                reveal(item)
                assert item.isEnabled(), ("Online action disabled", name)
                online_icon_colors[name] = icon_of(item).property("color")
            reveal(named("sdStatusRow"))  # Bottom status remains reachable above the compass.
            # At least the shutter must dispatch after genuine scrolling.
            before = list(manager.actions)
            click_mobile("photoButton")
            assert manager.actions == before + ["photo"]
            if scroll.property("contentHeight") > scroll.height() + 1:
                before = list(manager.actions)
                touch_scroll(scroll, named("photoButton"))
                assert manager.actions == before, "Dragging from the shutter must cancel its click"
            scroll.setProperty("contentY", 0)
            capture(f"mobile-{prefix}-{width}x{height}-{scale}-online")

            # Keep service-level local-media capability true. The visual
            # online gate, not the fixture, must reject new offline actions.
            manager.update(controlAvailable=False, sdkResponding=False, lastError="Camera response timed out")
            QTest.qWait(160)
            before = list(manager.actions)
            for name in action_names:
                item = named(name)
                reveal(item)
                if name == "settingsButton":
                    assert item.isEnabled(), "Offline settings navigation remains available"
                    continue
                assert not item.isEnabled(), ("Offline action remains enabled", name)
                disabled_color = icon_of(item).property("color")
                channels = (disabled_color.red(), disabled_color.green(), disabled_color.blue())
                assert max(channels) - min(channels) <= 40, ("Offline icons must be neutral grey", name, disabled_color.name())
                assert disabled_color.lightnessF() > online_icon_colors[name].lightnessF(), (
                    "Disabled grey must be lighter than the active dark icon", name, disabled_color.name())
                point = item.mapToScene(QPointF(item.width() / 2, item.height() / 2))
                QTest.mouseClick(view, Qt.LeftButton, Qt.NoModifier, QPoint(int(point.x()), int(point.y())))
                QTest.qWait(30)
            assert manager.actions == before, "Offline clicks must not dispatch camera actions"
            assert not any(item.isVisible() and item.property("kind") == "warning"
                           for item in ui.descendants(column)), "Primary rail must not show a warning triangle"
            scroll.setProperty("contentY", 0)
            capture(f"mobile-{prefix}-{width}x{height}-{scale}-offline")

            if prefix == "rouke":
                offline_settings_preview(width, height, scale)

            # Disconnecting a live recording must leave its STOP reachable.
            manager.update(recordingSessionActive=True, recordingSessionCapturing=True,
                           recordingStopRequired=True, recording=True)
            click_mobile(record_name)
            assert manager.actions[-1] == "stop", "An offline active recording must still be stoppable"
            manager.finish_recording_stop()
            manager.update(controlAvailable=True, sdkResponding=True, lastError="")
        # At large fonts the real column must scroll, preserving its bottom.
        if scroll.property("contentHeight") > scroll.height() + 1:
            scroll.setProperty("contentY", 0)
            point = scroll.mapToScene(QPointF(2, scroll.height() / 2))
            QTest.wheelEvent(view, point, QPoint(0, -240))
            QTest.qWait(100)
            assert scroll.property("contentY") > 0, "Constrained column must scroll"
            reveal(named("sdStatusRow"))
            capture(f"mobile-rouke-{width}x{height}-{scale}-scrolled")
    view.setSource(QUrl())
    QTest.qWait(60)
    rouke.assert_no_qml_warnings(warnings)
    scope = "mobile cases only" if args.mobile_only else "desktop actions/settings and mobile cases"
    print(f"PASS: default-collapsed camera entry with stable positioning, reopen/main-video synchronization, preserved drafts/media and transient-UI cleanup, timed tooltips, native QRC module entry, PIP/main-view camera selection, {scope}, dual columns at 731x411/800x480 and 100/150%, compass bounds, wheel/touch scrolling, offline grey disabled actions/no dispatch, disconnected recording STOP, bundled semibold glyphs; no unexpected QML warnings")
    view.close()


if __name__ == "__main__":
    main()
