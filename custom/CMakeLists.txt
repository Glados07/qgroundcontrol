message(STATUS "QGC: Adding Custom Plugin")

set_property(DIRECTORY ${CMAKE_SOURCE_DIR}
    APPEND PROPERTY COMPILE_DEFINITIONS
    QGC_CUSTOM_BUILD
    QGC_CUSTOM_RTSP_SOURCE_HEADER="VideoManager/VideoReceiver/GStreamer/CustomRtspSource.h"
    CUSTOMHEADER="CustomPlugin.h"
    CUSTOMCLASS=CustomPlugin
)

# Android 的 JNI 固定查找 org.mavlink.qgroundcontrol.QGCUsbSerialManager。
# 将原生 Android 模板复制到构建目录，再用 custom/android 的同路径文件覆盖；Gradle
# 最终只会看到一个同名 Java 类，修复逻辑因此无需散落到根 android/ 或 src/。
if(ANDROID)
    set(_qgc_default_android_dir "${CMAKE_SOURCE_DIR}/android")
    set(_qgc_custom_android_dir "${CMAKE_CURRENT_SOURCE_DIR}/android")
    set(_qgc_final_android_dir "${CMAKE_CURRENT_BINARY_DIR}/android")

    file(GLOB_RECURSE _qgc_default_android_files CONFIGURE_DEPENDS LIST_DIRECTORIES false
        "${_qgc_default_android_dir}/src/*"
        "${_qgc_default_android_dir}/res/*"
        "${_qgc_default_android_dir}/gradle/*"
        "${_qgc_default_android_dir}/*.gradle"
        "${_qgc_default_android_dir}/gradle.properties"
        "${_qgc_default_android_dir}/gradlew*"
        "${_qgc_default_android_dir}/AndroidManifest.xml"
    )
    file(GLOB_RECURSE _qgc_custom_android_files CONFIGURE_DEPENDS LIST_DIRECTORIES false
        "${_qgc_custom_android_dir}/*"
    )
    list(FILTER _qgc_custom_android_files EXCLUDE REGEX "/(\\.gradle|build)/")
    list(FILTER _qgc_custom_android_files EXCLUDE REGEX "/local\\.properties$")

    if(_qgc_custom_android_files)
        cmake_path(IS_PREFIX CMAKE_BINARY_DIR "${_qgc_final_android_dir}" NORMALIZE _qgc_final_android_in_binary)
        cmake_path(IS_PREFIX _qgc_default_android_dir "${_qgc_final_android_dir}" NORMALIZE _qgc_final_in_default_source)
        cmake_path(IS_PREFIX _qgc_custom_android_dir "${_qgc_final_android_dir}" NORMALIZE _qgc_final_in_custom_source)
        if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR
            OR NOT _qgc_final_android_in_binary
            OR _qgc_final_in_default_source
            OR _qgc_final_in_custom_source
        )
            message(FATAL_ERROR
                "QGC: Android custom overlay requires an out-of-source build; refusing to remove a source directory"
            )
        endif()

        # GLOB 的 CONFIGURE_DEPENDS 负责发现增删；显式文件依赖负责已有 Java/Gradle
        # 文件内容变化时重新 configure，从而刷新构建目录中的 overlay。
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
            ${_qgc_default_android_files}
            ${_qgc_custom_android_files}
        )

        message(STATUS "QGC: Overlaying custom Android package files")
        # 这是构建目录中的生成副本；每次 configure 重建可避免已删除的 overlay 文件残留。
        file(REMOVE_RECURSE "${_qgc_final_android_dir}")
        file(MAKE_DIRECTORY "${_qgc_final_android_dir}")
        file(COPY "${_qgc_default_android_dir}/." DESTINATION "${_qgc_final_android_dir}"
            PATTERN ".gradle" EXCLUDE
            PATTERN "build" EXCLUDE
            PATTERN "local.properties" EXCLUDE
        )
        file(COPY "${_qgc_custom_android_dir}/." DESTINATION "${_qgc_final_android_dir}"
            PATTERN ".gradle" EXCLUDE
            PATTERN "build" EXCLUDE
            PATTERN "local.properties" EXCLUDE
        )

        # file(COPY) may skip an override when both source timestamps match.
        foreach(_qgc_custom_android_file IN LISTS _qgc_custom_android_files)
            file(RELATIVE_PATH _qgc_android_relative_file "${_qgc_custom_android_dir}" "${_qgc_custom_android_file}")
            if(EXISTS "${_qgc_default_android_dir}/${_qgc_android_relative_file}")
                configure_file("${_qgc_custom_android_file}"
                    "${_qgc_final_android_dir}/${_qgc_android_relative_file}" COPYONLY)
            endif()
        endforeach()

        # UniRC channel input uses the Android Bluetooth adapter as a Classic
        # RFCOMM client. Qt requests the runtime permission; the corresponding
        # platform declarations still have to be present in the APK manifest.
        set(_qgc_android_manifest "${_qgc_final_android_dir}/AndroidManifest.xml")
        if(NOT EXISTS "${_qgc_android_manifest}")
            message(FATAL_ERROR "QGC: Generated Android package is missing AndroidManifest.xml")
        endif()
        file(READ "${_qgc_android_manifest}" _qgc_android_manifest_contents)
        set(_qgc_android_permission_anchor "    <!-- %%INSERT_PERMISSIONS -->")
        set(_qgc_bluetooth_manifest_injection "")

        string(FIND "${_qgc_android_manifest_contents}"
            "android:name=\"android.permission.BLUETOOTH\""
            _qgc_legacy_bluetooth_permission_position
        )
        if(_qgc_legacy_bluetooth_permission_position EQUAL -1)
            string(APPEND _qgc_bluetooth_manifest_injection
                "\n    <uses-permission android:name=\"android.permission.BLUETOOTH\" android:maxSdkVersion=\"30\" />"
            )
        elseif(NOT _qgc_android_manifest_contents MATCHES
            "<uses-permission[^>]*android:name=\"android\\.permission\\.BLUETOOTH\"[^>]*android:maxSdkVersion=\"30\"[^>]*/>"
        )
            message(FATAL_ERROR
                "QGC: Existing android.permission.BLUETOOTH must be limited to maxSdkVersion 30"
            )
        endif()

        string(FIND "${_qgc_android_manifest_contents}"
            "android:name=\"android.permission.BLUETOOTH_ADMIN\""
            _qgc_legacy_bluetooth_admin_permission_position
        )
        if(_qgc_legacy_bluetooth_admin_permission_position EQUAL -1)
            string(APPEND _qgc_bluetooth_manifest_injection
                "\n    <uses-permission android:name=\"android.permission.BLUETOOTH_ADMIN\" android:maxSdkVersion=\"30\" />"
            )
        endif()

        string(FIND "${_qgc_android_manifest_contents}"
            "android:name=\"android.permission.ACCESS_FINE_LOCATION\""
            _qgc_legacy_bluetooth_location_permission_position
        )
        if(_qgc_legacy_bluetooth_location_permission_position EQUAL -1)
            string(APPEND _qgc_bluetooth_manifest_injection
                "\n    <uses-permission android:name=\"android.permission.ACCESS_FINE_LOCATION\" android:maxSdkVersion=\"30\" />"
            )
        endif()

        string(FIND "${_qgc_android_manifest_contents}"
            "android:name=\"android.permission.BLUETOOTH_CONNECT\""
            _qgc_bluetooth_connect_permission_position
        )
        if(_qgc_bluetooth_connect_permission_position EQUAL -1)
            string(APPEND _qgc_bluetooth_manifest_injection
                "\n    <uses-permission android:name=\"android.permission.BLUETOOTH_CONNECT\" />"
            )
        endif()

        string(FIND "${_qgc_android_manifest_contents}"
            "android:name=\"android.permission.BLUETOOTH_SCAN\""
            _qgc_bluetooth_scan_permission_position
        )
        if(_qgc_bluetooth_scan_permission_position EQUAL -1)
            string(APPEND _qgc_bluetooth_manifest_injection
                "\n    <uses-permission android:name=\"android.permission.BLUETOOTH_SCAN\" android:usesPermissionFlags=\"neverForLocation\" />"
            )
        endif()

        if(_qgc_bluetooth_manifest_injection)
            string(FIND "${_qgc_android_manifest_contents}"
                "${_qgc_android_permission_anchor}"
                _qgc_android_permission_anchor_position
            )
            if(_qgc_android_permission_anchor_position EQUAL -1)
                message(FATAL_ERROR
                    "QGC: AndroidManifest.xml is missing the permission insertion anchor"
                )
            endif()
            string(REPLACE
                "${_qgc_android_permission_anchor}"
                "${_qgc_android_permission_anchor}${_qgc_bluetooth_manifest_injection}"
                _qgc_android_manifest_contents
                "${_qgc_android_manifest_contents}"
            )
            file(WRITE "${_qgc_android_manifest}" "${_qgc_android_manifest_contents}")
        endif()

        file(READ "${_qgc_android_manifest}" _qgc_android_manifest_validation)
        if(NOT _qgc_android_manifest_validation MATCHES
            "<uses-permission[^>]*android:name=\"android\\.permission\\.BLUETOOTH\"[^>]*android:maxSdkVersion=\"30\"[^>]*/>"
        )
            message(FATAL_ERROR
                "QGC: Generated AndroidManifest.xml is missing the maxSdkVersion 30 BLUETOOTH permission"
            )
        endif()
        string(FIND "${_qgc_android_manifest_validation}"
            "android:name=\"android.permission.BLUETOOTH_CONNECT\""
            _qgc_generated_bluetooth_connect_permission_position
        )
        if(_qgc_generated_bluetooth_connect_permission_position EQUAL -1)
            message(FATAL_ERROR
                "QGC: Generated AndroidManifest.xml is missing BLUETOOTH_CONNECT"
            )
        endif()
        string(FIND "${_qgc_android_manifest_validation}"
            "android:name=\"android.permission.BLUETOOTH_SCAN\""
            _qgc_generated_bluetooth_scan_permission_position
        )
        if(_qgc_generated_bluetooth_scan_permission_position EQUAL -1)
            message(FATAL_ERROR
                "QGC: Generated AndroidManifest.xml is missing BLUETOOTH_SCAN"
            )
        endif()

        # Qt's Android deployment invokes Gradle from a generated project. Keep the
        # regular build cache, but disable configuration-cache reuse for the custom
        # package so stale instrumented AGP classes cannot break APK packaging before
        # the project build script is evaluated.
        set(_qgc_gradle_properties "${_qgc_final_android_dir}/gradle.properties")
        if(NOT EXISTS "${_qgc_gradle_properties}")
            message(FATAL_ERROR "QGC: Generated Android package is missing gradle.properties")
        endif()
        file(READ "${_qgc_gradle_properties}" _qgc_gradle_properties_contents)
        if(_qgc_gradle_properties_contents MATCHES "org\\.gradle\\.configuration-cache[ \t]*=[ \t]*true")
            string(REGEX REPLACE
                "org\\.gradle\\.configuration-cache[ \t]*=[ \t]*true"
                "org.gradle.configuration-cache=false"
                _qgc_gradle_properties_contents
                "${_qgc_gradle_properties_contents}"
            )
            file(WRITE "${_qgc_gradle_properties}" "${_qgc_gradle_properties_contents}")
        elseif(NOT _qgc_gradle_properties_contents MATCHES "org\\.gradle\\.configuration-cache[ \t]*=[ \t]*false")
            file(APPEND "${_qgc_gradle_properties}"
                "\n# Custom Android build stability\norg.gradle.configuration-cache=false\n"
            )
        endif()

        set(_qgc_usb_manager_overlay
            "${_qgc_final_android_dir}/src/org/mavlink/qgroundcontrol/QGCUsbSerialManager.java"
        )
        if(NOT EXISTS "${_qgc_usb_manager_overlay}")
            message(FATAL_ERROR "QGC: Custom Android USB serial manager overlay was not generated")
        endif()
        file(READ "${_qgc_usb_manager_overlay}" _qgc_usb_manager_overlay_header LIMIT 4096)
        if(NOT _qgc_usb_manager_overlay_header MATCHES "QGC_CUSTOM_ANDROID_USB_SERIAL_MANAGER_V1")
            message(FATAL_ERROR "QGC: Generated Android package does not contain the custom USB serial manager")
        endif()

        set(_qgc_media_library_overlay
            "${_qgc_final_android_dir}/src/org/mavlink/qgroundcontrol/QGCCustomMediaLibrary.java"
        )
        if(NOT EXISTS "${_qgc_media_library_overlay}")
            message(FATAL_ERROR "QGC: Custom Android media library overlay was not generated")
        endif()
        file(READ "${_qgc_media_library_overlay}" _qgc_media_library_overlay_header LIMIT 4096)
        if(NOT _qgc_media_library_overlay_header MATCHES "QGC_CUSTOM_ANDROID_MEDIA_LIBRARY_V2")
            message(FATAL_ERROR "QGC: Generated Android package does not contain the custom media library")
        endif()

        set(QGC_ANDROID_PACKAGE_SOURCE_DIR "${_qgc_final_android_dir}"
            CACHE PATH "Path to the merged custom Android package template" FORCE
        )
        message(STATUS "QGC: Android package template path: ${QGC_ANDROID_PACKAGE_SOURCE_DIR}")
    else()
        set(QGC_ANDROID_PACKAGE_SOURCE_DIR "${_qgc_default_android_dir}"
            CACHE PATH "Path to the default Android package template" FORCE
        )
    endif()
endif()

# Viewer3D 本地场景需要 Quick3D；AssetUtils 用于 OBJ/glTF/GLB 运行时加载。
list(APPEND CUSTOM_QT_COMPONENTS
    Bluetooth
    Quick3D
    Quick3DAssetUtils
)
list(REMOVE_DUPLICATES CUSTOM_QT_COMPONENTS)
set(CUSTOM_QT_COMPONENTS ${CUSTOM_QT_COMPONENTS} CACHE INTERNAL "" FORCE)

# Google 3D Maps 是可选能力。没有 WebEngine 时仍可构建本地 Viewer3D。
find_package(Qt6 COMPONENTS WebEngineQuick QUIET)

function(_qgc_viewer3d_promote_local_imported_target target_name)
    if(TARGET ${target_name})
        get_property(_viewer3d_imported_targets DIRECTORY PROPERTY IMPORTED_TARGETS)
        if("${target_name}" IN_LIST _viewer3d_imported_targets)
            set_target_properties(${target_name} PROPERTIES IMPORTED_GLOBAL TRUE)
        endif()
    endif()
endfunction()

set(CUSTOM_VIEWER3D_GOOGLE_LIBRARIES)
if(TARGET Qt6::WebEngineQuick)
    _qgc_viewer3d_promote_local_imported_target(Qt6::WebEngineQuick)
    list(APPEND CUSTOM_VIEWER3D_GOOGLE_LIBRARIES Qt6::WebEngineQuick)
    set_property(DIRECTORY ${CMAKE_SOURCE_DIR}
        APPEND PROPERTY COMPILE_DEFINITIONS
        QGC_VIEWER3D_GOOGLE_WEBENGINE
    )
    message(STATUS "QGC: Viewer3D Google 3D Maps source enabled with Qt WebEngineQuick")
else()
    message(STATUS "QGC: Viewer3D Google 3D Maps source disabled: Qt6::WebEngineQuick was not found")
endif()

list(APPEND CUSTOM_RESOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/custom.qrc
)
set(QGC_RESOURCES ${QGC_RESOURCES} ${CUSTOM_RESOURCES} CACHE STRING "Paths to .qrc Resources" FORCE)

# Register only the reusable custom QML controls used by this project.
qt_add_library(CustomModule STATIC)
set_source_files_properties(
    src/QmlControls/FuelStatusIndicatorPage.qml
    PROPERTIES QT_RESOURCE_ALIAS FuelStatusIndicatorPage.qml
)
set_source_files_properties(
    src/QmlControls/ProximityRadarIndicatorPage.qml
    PROPERTIES QT_RESOURCE_ALIAS ProximityRadarIndicatorPage.qml
)
set_source_files_properties(
    src/QmlControls/UniRcLinkIndicatorPage.qml
    PROPERTIES QT_RESOURCE_ALIAS UniRcLinkIndicatorPage.qml
)
set_source_files_properties(
    src/QmlControls/UniRcSignalIcon.qml
    PROPERTIES QT_RESOURCE_ALIAS UniRcSignalIcon.qml
)
set_source_files_properties(
    src/FlightDisplay/GeneratorBusVoltageAlert.qml
    PROPERTIES QT_RESOURCE_ALIAS GeneratorBusVoltageAlert.qml
)
set_source_files_properties(
    src/QmlControls/PowerSystemIndicatorPage.qml
    PROPERTIES QT_RESOURCE_ALIAS PowerSystemIndicatorPage.qml
)
qt_add_qml_module(CustomModule
    URI Custom.Widgets
    VERSION 1.0
    RESOURCE_PREFIX /qml
    QML_FILES
        src/QmlControls/FuelStatusIndicatorPage.qml
        src/QmlControls/PowerSystemIndicatorPage.qml
        src/QmlControls/ProximityRadarIndicatorPage.qml
        src/QmlControls/UniRcLinkIndicatorPage.qml
        src/QmlControls/UniRcSignalIcon.qml
        src/FlightDisplay/GeneratorBusVoltageAlert.qml
    NO_PLUGIN
)

# QML types which extend the native FlightDisplay tree live in custom/src/FlightDisplay,
# but use their own module so that upstream QGroundControl.FlightDisplay stays untouched.
qt_add_library(CustomFlightDisplayModule STATIC)
set_source_files_properties(
    src/FlightDisplay/DualPipView.qml
    PROPERTIES QT_RESOURCE_ALIAS DualPipView.qml
)
set_source_files_properties(
    src/FlightDisplay/FlyViewSecondaryVideo.qml
    PROPERTIES QT_RESOURCE_ALIAS FlyViewSecondaryVideo.qml
)
set_source_files_properties(
    src/FlightDisplay/FlightDisplayViewSecondaryVideo.qml
    PROPERTIES QT_RESOURCE_ALIAS FlightDisplayViewSecondaryVideo.qml
)
# Native FlightDisplay overrides retain their original module base URL. Export
# the selector and its dependencies explicitly; custom.qrc alone only packages
# files and does not make new types visible from the native module.
set_source_files_properties(
    src/FlightDisplay/CameraPayloadSelector.qml
    PROPERTIES QT_RESOURCE_ALIAS CameraPayloadSelector.qml
)
set_source_files_properties(
    src/FlightDisplay/CameraControlButton.qml
    PROPERTIES QT_RESOURCE_ALIAS CameraControlButton.qml
)
set_source_files_properties(
    src/FlightDisplay/CameraControlHighlight.qml
    PROPERTIES QT_RESOURCE_ALIAS CameraControlHighlight.qml
)
set_source_files_properties(
    src/FlightDisplay/CameraControlIcon.qml
    PROPERTIES QT_RESOURCE_ALIAS CameraControlIcon.qml
)
set_source_files_properties(
    src/FlightDisplay/CameraControlToolTip.qml
    PROPERTIES QT_RESOURCE_ALIAS CameraControlToolTip.qml
)
set_source_files_properties(
    src/FlightDisplay/FlyViewLinkSettings.qml
    PROPERTIES QT_RESOURCE_ALIAS FlyViewLinkSettings.qml
)
set_source_files_properties(
    src/FlightDisplay/WeakSignalPrompt.qml
    PROPERTIES QT_RESOURCE_ALIAS WeakSignalPrompt.qml
)
qt_add_qml_module(CustomFlightDisplayModule
    URI Custom.FlightDisplay
    VERSION 1.0
    RESOURCE_PREFIX /qml
    QML_FILES
        src/FlightDisplay/DualPipView.qml
        src/FlightDisplay/FlyViewSecondaryVideo.qml
        src/FlightDisplay/FlightDisplayViewSecondaryVideo.qml
        src/FlightDisplay/CameraPayloadSelector.qml
        src/FlightDisplay/CameraControlButton.qml
        src/FlightDisplay/CameraControlHighlight.qml
        src/FlightDisplay/CameraControlIcon.qml
        src/FlightDisplay/CameraControlToolTip.qml
        src/FlightDisplay/FlyViewLinkSettings.qml
        src/FlightDisplay/WeakSignalPrompt.qml
    NO_PLUGIN
)

# 只收集 custom 真正修改或新增的 Viewer3D 实现。
file(GLOB_RECURSE VIEWER3D_CUSTOM_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Viewer3D/*.cc
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Viewer3D/*.h
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Viewer3D/*.hpp
)

# 以下文件与 QGC src 完全一致，直接复用原生实现，不在 custom 保存副本。
set(VIEWER3D_NATIVE_SOURCES
    ${CMAKE_SOURCE_DIR}/src/Viewer3D/CityMapGeometry.h
    ${CMAKE_SOURCE_DIR}/src/Viewer3D/earcut.hpp
    ${CMAKE_SOURCE_DIR}/src/Viewer3D/OsmParser.h
    ${CMAKE_SOURCE_DIR}/src/Viewer3D/OsmParserThread.cc
    ${CMAKE_SOURCE_DIR}/src/Viewer3D/OsmParserThread.h
    ${CMAKE_SOURCE_DIR}/src/Viewer3D/Viewer3DQmlVariableTypes.h
    ${CMAKE_SOURCE_DIR}/src/Viewer3D/Viewer3DTerrainGeometry.h
    ${CMAKE_SOURCE_DIR}/src/Viewer3D/Viewer3DTerrainTexture.cc
    ${CMAKE_SOURCE_DIR}/src/Viewer3D/Viewer3DTerrainTexture.h
    ${CMAKE_SOURCE_DIR}/src/Viewer3D/Viewer3DTileQuery.cc
    ${CMAKE_SOURCE_DIR}/src/Viewer3D/Viewer3DTileQuery.h
    ${CMAKE_SOURCE_DIR}/src/Viewer3D/Viewer3DTileReply.cc
    ${CMAKE_SOURCE_DIR}/src/Viewer3D/Viewer3DTileReply.h
    ${CMAKE_SOURCE_DIR}/src/Viewer3D/Viewer3DUtils.cc
    ${CMAKE_SOURCE_DIR}/src/Viewer3D/Viewer3DUtils.h
)

file(GLOB_RECURSE GIMBAL_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Gimbal/*.cc
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Gimbal/*.h
)

# This product profile uses Rouke over MAVLink. Keep the previous backend and
# its regression fixtures in source history without linking its UDP SDK.
list(FILTER GIMBAL_SOURCES EXCLUDE REGEX "/Mt11[^/]*\\.(cc|h)$")

file(GLOB_RECURSE COMMS_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Comms/*.cc
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Comms/*.h
)

file(GLOB_RECURSE VIDEO_MANAGER_CUSTOM_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/VideoManager/*.cc
    ${CMAKE_CURRENT_SOURCE_DIR}/src/VideoManager/*.h
)

file(GLOB_RECURSE SETTINGS_CUSTOM_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Settings/*.cc
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Settings/*.h
)

file(GLOB_RECURSE ANDROID_CUSTOM_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Android/*.cc
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Android/*.h
)

# Cache metadata resources during vehicle initialization. Reuse the native
# headers/moc and compile only the custom implementations in the app target.
set_source_files_properties(
    "${CMAKE_SOURCE_DIR}/src/Utilities/FileSystem/QGCFileDownload.cc"
    "${CMAKE_SOURCE_DIR}/src/Utilities/FileSystem/QGCCachedFileDownload.cc"
    "${CMAKE_SOURCE_DIR}/src/Vehicle/ComponentInformation/ComponentInformationManager.cc"
    "${CMAKE_SOURCE_DIR}/src/Vehicle/ComponentInformation/ComponentInformationCache.cc"
    DIRECTORY "${CMAKE_SOURCE_DIR}"
    PROPERTIES HEADER_FILE_ONLY TRUE
)

# Flight-view links use a fixed UDP peer and a cancellable cellular TCP handshake.
# Both transports use the native declarations and moc.
set_source_files_properties(
    "${CMAKE_SOURCE_DIR}/src/Comms/UDPLink.cc"
    "${CMAKE_SOURCE_DIR}/src/Comms/TCPLink.cc"
    DIRECTORY "${CMAKE_SOURCE_DIR}"
    PROPERTIES HEADER_FILE_ONLY TRUE
)

set(CUSTOM_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Utilities/FileSystem/ComponentMetadataCache.h
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Utilities/FileSystem/ComponentMetadataCache.cc
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Vehicle/ComponentInformation/ComponentInformationManager.cc
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Vehicle/ComponentInformation/ComponentInformationCache.cc
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Utilities/FileSystem/FileDownloadPolicy.h
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Utilities/FileSystem/QGCFileDownload.cc
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Utilities/FileSystem/QGCCachedFileDownload.cc
    ${CMAKE_CURRENT_SOURCE_DIR}/src/CustomPlugin.cc
    ${CMAKE_CURRENT_SOURCE_DIR}/src/CustomPlugin.h
    ${CMAKE_CURRENT_SOURCE_DIR}/src/FuelCellController/FuelCellControllerManager.cc
    ${CMAKE_CURRENT_SOURCE_DIR}/src/FuelCellController/FuelCellControllerManager.h
    ${CMAKE_CURRENT_SOURCE_DIR}/src/FuelCellMonitor/FuelCellMonitorManager.cc
    ${CMAKE_CURRENT_SOURCE_DIR}/src/FuelCellMonitor/FuelCellMonitorManager.h
    ${CMAKE_CURRENT_SOURCE_DIR}/src/FuelCellMonitor/FuelCellMonitorProtocol.h
    ${CMAKE_CURRENT_SOURCE_DIR}/src/FuelCellTelemetry/FuelCellTelemetry.cc
    ${CMAKE_CURRENT_SOURCE_DIR}/src/FuelCellTelemetry/FuelCellTelemetry.h
    ${CMAKE_CURRENT_SOURCE_DIR}/src/AutoPilotPlugin/CustomAutoPilotPlugin.cc
    ${CMAKE_CURRENT_SOURCE_DIR}/src/AutoPilotPlugin/CustomAutoPilotPlugin.h
    ${CMAKE_CURRENT_SOURCE_DIR}/src/FirmwarePlugin/CustomFirmwarePlugin.cc
    ${CMAKE_CURRENT_SOURCE_DIR}/src/FirmwarePlugin/CustomFirmwarePlugin.h
    ${CMAKE_CURRENT_SOURCE_DIR}/src/FirmwarePlugin/CustomFirmwarePluginFactory.cc
    ${CMAKE_CURRENT_SOURCE_DIR}/src/FirmwarePlugin/CustomFirmwarePluginFactory.h
    ${VIEWER3D_CUSTOM_SOURCES}
    ${VIEWER3D_NATIVE_SOURCES}
    ${GIMBAL_SOURCES}
    ${COMMS_SOURCES}
    ${VIDEO_MANAGER_CUSTOM_SOURCES}
    ${SETTINGS_CUSTOM_SOURCES}
    ${ANDROID_CUSTOM_SOURCES}
    CACHE INTERNAL "" FORCE
)

add_subdirectory(src/MAVLink)

set(CUSTOM_LIBRARIES
    CustomModule
    CustomFlightDisplayModule
    CustomMAVLink
    Qt6::Bluetooth
    Qt6::Quick3D
    Qt6::Quick3DAssetUtils
    ${CUSTOM_VIEWER3D_GOOGLE_LIBRARIES}
    CACHE INTERNAL "" FORCE
)

set(CUSTOM_INCLUDE_DIRECTORIES
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/AutoPilotPlugin
    ${CMAKE_CURRENT_SOURCE_DIR}/src/FirmwarePlugin
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Viewer3D
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Gimbal
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Comms
    ${CMAKE_CURRENT_SOURCE_DIR}/src/VideoManager
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Settings
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Android
    ${CMAKE_SOURCE_DIR}/src/Viewer3D
    CACHE INTERNAL "" FORCE
)

# 协议测试保持在 custom 内，避免为了私有云台功能修改原生 test 框架。
# 移动端构建不生成额外测试应用；桌面 Debug/显式测试构建可直接运行该用例。
if(QGC_BUILD_TESTING AND NOT ANDROID AND NOT IOS)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    enable_testing()

    qt_add_executable(FileDownloadRecoveryTest
        test/Utilities/FileSystem/FileDownloadRecoveryTest.cc
        test/Utilities/FileSystem/FileDownloadRecoveryTest.qrc
        src/Utilities/FileSystem/FileDownloadPolicy.h
        src/Utilities/FileSystem/ComponentMetadataCache.h
        src/Utilities/FileSystem/ComponentMetadataCache.cc
        src/Utilities/FileSystem/QGCFileDownload.cc
        src/Utilities/FileSystem/QGCCachedFileDownload.cc
        ${CMAKE_SOURCE_DIR}/src/Utilities/FileSystem/QGCFileDownload.h
        ${CMAKE_SOURCE_DIR}/src/Utilities/FileSystem/QGCCachedFileDownload.h
        ${CMAKE_SOURCE_DIR}/src/Utilities/Compression/QGCLZMA.cc
        ${CMAKE_SOURCE_DIR}/src/Utilities/Compression/QGCLZMA.h
    )
    target_include_directories(FileDownloadRecoveryTest PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/test/Utilities/FileSystem/Stubs
        ${CMAKE_CURRENT_SOURCE_DIR}/src/Utilities/FileSystem
        ${CMAKE_SOURCE_DIR}/src/Utilities/FileSystem
        ${CMAKE_SOURCE_DIR}/src/Utilities/Compression
    )
    target_link_libraries(FileDownloadRecoveryTest PRIVATE Qt6::Core Qt6::Network Qt6::Test xz)
    add_test(NAME FileDownloadRecoveryTest COMMAND $<TARGET_FILE:FileDownloadRecoveryTest>)
    add_custom_target(check_file_download_recovery
        COMMAND $<TARGET_FILE:FileDownloadRecoveryTest>
        DEPENDS FileDownloadRecoveryTest
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
        USES_TERMINAL
    )

    qt_add_executable(ComponentMetadataFileCacheTest
        test/Vehicle/ComponentInformation/ComponentMetadataFileCacheTest.cc
        src/Vehicle/ComponentInformation/ComponentInformationCache.cc
        ${CMAKE_SOURCE_DIR}/src/Vehicle/ComponentInformation/ComponentInformationCache.h
    )
    target_include_directories(ComponentMetadataFileCacheTest PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/test/Utilities/FileSystem/Stubs
        ${CMAKE_SOURCE_DIR}/src/Vehicle/ComponentInformation
    )
    target_link_libraries(ComponentMetadataFileCacheTest PRIVATE Qt6::Core Qt6::Test)
    add_test(NAME ComponentMetadataFileCacheTest COMMAND $<TARGET_FILE:ComponentMetadataFileCacheTest>)
    add_custom_target(check_component_metadata_cache
        COMMAND $<TARGET_FILE:ComponentMetadataFileCacheTest>
        DEPENDS ComponentMetadataFileCacheTest
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
        USES_TERMINAL
    )

    qt_add_executable(RoukeProtocolTest
        test/Gimbal/RoukeProtocolTest.cc
        src/Gimbal/RoukeProtocol.cc
        src/Gimbal/RoukeProtocol.h
    )
    target_include_directories(RoukeProtocolTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/Gimbal)
    target_link_libraries(RoukeProtocolTest PRIVATE Qt6::Core Qt6::Test)
    add_test(NAME RoukeProtocolTest COMMAND $<TARGET_FILE:RoukeProtocolTest>)
    add_custom_target(check_rouke_protocol
        COMMAND $<TARGET_FILE:RoukeProtocolTest>
        DEPENDS RoukeProtocolTest
    )

    # custom is configured before src/MAVLink. Request the same pinned CPM
    # package here for real wire-message tests; CPM reuses it for the app.
    CPMAddPackage(
        NAME mavlink
        GIT_REPOSITORY ${QGC_MAVLINK_GIT_REPO}
        GIT_TAG ${QGC_MAVLINK_GIT_TAG}
    )
    set(_mavlink_test_include_dirs "${mavlink_SOURCE_DIR}" "${mavlink_SOURCE_DIR}/all")

    add_executable(RoukeMavlinkTest test/MAVLink/RoukeMavlinkTest.cc)
    target_include_directories(RoukeMavlinkTest BEFORE PRIVATE
        ${_mavlink_test_include_dirs}
        ${CMAKE_SOURCE_DIR}/src/MAVLink
    )
    target_link_libraries(RoukeMavlinkTest PRIVATE CustomMAVLink)
    add_test(NAME RoukeMavlinkTest COMMAND $<TARGET_FILE:RoukeMavlinkTest>)

    qt_add_executable(UniRcOverrideTest
        test/Comms/UniRcOverrideTest.cc
        test/Comms/RCOverrideStubs/LinkInterface.h
        src/Comms/UniRcOverrideController.cc
        src/Comms/UniRcOverrideController.h
        src/Comms/UniRcOverridePolicy.h
    )
    target_include_directories(UniRcOverrideTest BEFORE PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/test/Comms/RCOverrideStubs
        ${CMAKE_CURRENT_SOURCE_DIR}/src/Comms
        ${CMAKE_SOURCE_DIR}/src/MAVLink
        ${_mavlink_test_include_dirs}
    )
    target_link_libraries(UniRcOverrideTest PRIVATE Qt6::Core Qt6::Gui Qt6::Test)
    add_test(NAME UniRcOverrideTest COMMAND $<TARGET_FILE:UniRcOverrideTest>)
    add_custom_target(check_unirc_override
        COMMAND $<TARGET_FILE:UniRcOverrideTest>
        DEPENDS UniRcOverrideTest
        USES_TERMINAL
    )

    qt_add_executable(DefaultCommunicationLinkInstallerTest
        test/Comms/DefaultCommunicationLinkInstallerTest.cc
        src/Comms/DefaultCommunicationLinkInstaller.cc
    )
    target_include_directories(DefaultCommunicationLinkInstallerTest PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/Comms
        ${CMAKE_SOURCE_DIR}/src/Comms
    )
    target_link_libraries(DefaultCommunicationLinkInstallerTest PRIVATE Qt6::Core Qt6::Test)
    add_test(NAME DefaultCommunicationLinkInstallerTest COMMAND $<TARGET_FILE:DefaultCommunicationLinkInstallerTest>)

    qt_add_executable(FlyViewLinkControllerTest
        test/Comms/FlyViewLinkControllerTest.cc
        test/Comms/LinkProfileStubs/TestDoubles.h
        src/Android/UniRcLinkStatus.cc
        src/Android/UniRcLinkStatus.h
        src/Comms/FlyViewLinkController.cc
        src/Comms/FlyViewLinkController.h
    )
    target_include_directories(FlyViewLinkControllerTest BEFORE PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/test/Comms/LinkProfileStubs
        ${CMAKE_CURRENT_SOURCE_DIR}/src/Android
        ${CMAKE_CURRENT_SOURCE_DIR}/src/Comms
        ${CMAKE_SOURCE_DIR}/src/MAVLink
        ${_mavlink_test_include_dirs}
    )
    target_link_libraries(FlyViewLinkControllerTest PRIVATE Qt6::Core Qt6::Network Qt6::Test)
    add_test(NAME FlyViewLinkControllerTest COMMAND $<TARGET_FILE:FlyViewLinkControllerTest>)

    qt_add_executable(UDPFixedPeerTest
        test/Comms/UDPFixedPeerTest.cc
        test/Comms/UDPStubs/TransportBases.cc
        src/Comms/UDPLink.cc
        ${CMAKE_SOURCE_DIR}/src/Comms/UDPLink.h
        ${CMAKE_SOURCE_DIR}/src/Comms/LinkConfiguration.h
        ${CMAKE_SOURCE_DIR}/src/Comms/LinkInterface.h
    )
    target_include_directories(UDPFixedPeerTest BEFORE PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/test/Comms/UDPStubs
        ${CMAKE_SOURCE_DIR}/src/Comms
    )
    target_precompile_headers(UDPFixedPeerTest PRIVATE
        <memory> <limits> <QtCore/QSet> <QtCore/QElapsedTimer>
    )
    target_link_libraries(UDPFixedPeerTest PRIVATE Qt6::Core Qt6::Network Qt6::Test)
    add_test(NAME UDPFixedPeerTest COMMAND $<TARGET_FILE:UDPFixedPeerTest>)

    qt_add_executable(TCPHandshakeTest
        test/Comms/TCPHandshakeTest.cc
        test/Comms/UDPStubs/TransportBases.cc
        src/Comms/TCPLink.cc
        ${CMAKE_SOURCE_DIR}/src/Comms/TCPLink.h
        ${CMAKE_SOURCE_DIR}/src/Comms/LinkConfiguration.h
        ${CMAKE_SOURCE_DIR}/src/Comms/LinkInterface.h
    )
    target_include_directories(TCPHandshakeTest BEFORE PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/test/Comms/UDPStubs
        ${CMAKE_SOURCE_DIR}/src/Comms
    )
    target_precompile_headers(TCPHandshakeTest PRIVATE
        <memory> <limits> <QtCore/QSet> <QtCore/QElapsedTimer>
    )
    target_link_libraries(TCPHandshakeTest PRIVATE Qt6::Core Qt6::Network Qt6::Test)
    add_test(NAME TCPHandshakeTest COMMAND $<TARGET_FILE:TCPHandshakeTest>)
    add_custom_target(check_flyview_link
        COMMAND $<TARGET_FILE:DefaultCommunicationLinkInstallerTest>
        COMMAND $<TARGET_FILE:FlyViewLinkControllerTest>
        COMMAND $<TARGET_FILE:UDPFixedPeerTest>
        COMMAND $<TARGET_FILE:TCPHandshakeTest>
        DEPENDS DefaultCommunicationLinkInstallerTest FlyViewLinkControllerTest UDPFixedPeerTest TCPHandshakeTest
        USES_TERMINAL
    )

    qt_add_executable(RoukePayloadControllerTest
        test/Gimbal/RoukePayloadControllerTest.cc
        src/Gimbal/RoukePayloadController.cc
        src/Gimbal/RoukePayloadController.h
        src/Gimbal/RoukeProtocol.cc
        src/Gimbal/RoukeProtocol.h
    )
    target_include_directories(RoukePayloadControllerTest BEFORE PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/test/Gimbal/RoukeStubs
        ${_mavlink_test_include_dirs}
        ${CMAKE_CURRENT_SOURCE_DIR}/src/Gimbal
    )
    target_link_libraries(RoukePayloadControllerTest PRIVATE Qt6::Core Qt6::Network Qt6::Test)
    add_test(NAME RoukePayloadControllerTest COMMAND $<TARGET_FILE:RoukePayloadControllerTest>)
    qt_add_executable(RoukeGimbalControllerTest
        test/Gimbal/RoukeGimbalControllerTest.cc
        src/Gimbal/RoukeGimbalController.cc
        src/Gimbal/RoukeGimbalController.h
        src/Gimbal/RoukeGimbalSpeed.h
        src/Gimbal/RoukePayloadController.cc
        src/Gimbal/RoukePayloadController.h
        src/Gimbal/RoukeProtocol.cc
        src/Gimbal/RoukeProtocol.h
    )
    target_include_directories(RoukeGimbalControllerTest BEFORE PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/test/Gimbal/RoukeStubs
        ${_mavlink_test_include_dirs}
        ${CMAKE_CURRENT_SOURCE_DIR}/src/Gimbal
    )
    target_link_libraries(RoukeGimbalControllerTest PRIVATE Qt6::Core Qt6::Network Qt6::Test)
    add_test(NAME RoukeGimbalControllerTest COMMAND $<TARGET_FILE:RoukeGimbalControllerTest>)
    add_custom_target(check_rouke_payload
        COMMAND $<TARGET_FILE:RoukeMavlinkTest>
        COMMAND $<TARGET_FILE:RoukeProtocolTest>
        COMMAND $<TARGET_FILE:RoukePayloadControllerTest>
        COMMAND $<TARGET_FILE:RoukeGimbalControllerTest>
        DEPENDS RoukeMavlinkTest RoukeProtocolTest RoukePayloadControllerTest RoukeGimbalControllerTest
    )
    qt_add_executable(A8RtspRecoveryPolicyTest
        test/VideoManager/VideoReceiver/GStreamer/A8RtspRecoveryPolicyTest.cc
        src/VideoManager/FpvRtspProfile.h
        src/VideoManager/VideoReceiver/GStreamer/A8RtspRecoveryPolicy.cc
        src/VideoManager/VideoReceiver/GStreamer/A8RtspRecoveryPolicy.h
    )
    target_include_directories(A8RtspRecoveryPolicyTest PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/VideoManager
        ${CMAKE_CURRENT_SOURCE_DIR}/src/VideoManager/VideoReceiver/GStreamer
    )
    target_link_libraries(A8RtspRecoveryPolicyTest PRIVATE Qt6::Core Qt6::Test)
    add_test(NAME A8RtspRecoveryPolicyTest COMMAND $<TARGET_FILE:A8RtspRecoveryPolicyTest>)
    add_custom_target(check_a8_rtsp_recovery_policy
        COMMAND $<TARGET_FILE:A8RtspRecoveryPolicyTest>
        DEPENDS A8RtspRecoveryPolicyTest
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
        USES_TERMINAL
    )
    qt_add_executable(FpvAccessUnitStatsTest
        test/VideoManager/VideoReceiver/GStreamer/FpvAccessUnitStatsTest.cc
        src/VideoManager/VideoReceiver/GStreamer/FpvAccessUnitStats.h
    )
    target_include_directories(FpvAccessUnitStatsTest PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/VideoManager/VideoReceiver/GStreamer
    )
    target_link_libraries(FpvAccessUnitStatsTest PRIVATE Qt6::Core Qt6::Test)
    add_test(NAME FpvAccessUnitStatsTest COMMAND $<TARGET_FILE:FpvAccessUnitStatsTest>)
    qt_add_executable(SiyiProtocolTest
        test/Gimbal/SiyiProtocolTest.cc
        src/Gimbal/A8MiniSdkPollPolicy.h
        src/Gimbal/A8MiniZoomPolicy.cc
        src/Gimbal/A8MiniZoomPolicy.h
        src/Gimbal/SiyiProtocol.cc
        src/Gimbal/SiyiProtocol.h
        src/Gimbal/ZoomStepPolicy.cc
        src/Gimbal/ZoomStepPolicy.h
    )
    target_include_directories(SiyiProtocolTest PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/Gimbal
    )
    target_link_libraries(SiyiProtocolTest PRIVATE Qt6::Core Qt6::Test)
    add_test(NAME SiyiProtocolTest COMMAND $<TARGET_FILE:SiyiProtocolTest>)
    add_custom_target(check_siyi_protocol
        COMMAND $<TARGET_FILE:SiyiProtocolTest>
        DEPENDS SiyiProtocolTest
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
        USES_TERMINAL
    )

    qt_add_executable(Mt11ProtocolTest
        test/Gimbal/Mt11ProtocolTest.cc
        src/Gimbal/Mt11Protocol.cc
        src/Gimbal/Mt11Protocol.h
        src/Gimbal/Mt11ZoomPolicy.cc
        src/Gimbal/Mt11ZoomPolicy.h
        src/Gimbal/ZoomStepPolicy.cc
        src/Gimbal/ZoomStepPolicy.h
    )
    target_include_directories(Mt11ProtocolTest PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/Gimbal
    )
    target_link_libraries(Mt11ProtocolTest PRIVATE
        Qt6::Core
        Qt6::Test
    )
    add_test(NAME Mt11ProtocolTest COMMAND $<TARGET_FILE:Mt11ProtocolTest>)
    add_custom_target(check_mt11_protocol
        COMMAND $<TARGET_FILE:Mt11ProtocolTest>
        DEPENDS Mt11ProtocolTest
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
        USES_TERMINAL
    )

    qt_add_executable(Mt11GimbalControllerTest
        test/Gimbal/Mt11GimbalControllerTest.cc
        src/Gimbal/Mt11GimbalController.cc
        src/Gimbal/Mt11GimbalController.h
        src/Gimbal/Mt11Sdk.cc
        src/Gimbal/Mt11Sdk.h
        src/Gimbal/Mt11Protocol.cc
        src/Gimbal/Mt11Protocol.h
    )
    target_include_directories(Mt11GimbalControllerTest BEFORE PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/test/Gimbal/ModeStubs
        ${CMAKE_CURRENT_SOURCE_DIR}/src/Gimbal
    )
    target_link_libraries(Mt11GimbalControllerTest PRIVATE Qt6::Core Qt6::Network Qt6::Test)
    add_test(NAME Mt11GimbalControllerTest COMMAND $<TARGET_FILE:Mt11GimbalControllerTest>)
    add_custom_target(check_mt11_gimbal_control
        COMMAND $<TARGET_FILE:Mt11GimbalControllerTest>
        DEPENDS Mt11GimbalControllerTest
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
        USES_TERMINAL
    )

    qt_add_executable(GimbalMediaSessionPolicyTest
        test/Gimbal/GimbalMediaSessionPolicyTest.cc
        src/Gimbal/GimbalMediaSessionPolicy.cc
        src/Gimbal/GimbalMediaSessionPolicy.h
    )
    target_include_directories(GimbalMediaSessionPolicyTest PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/Gimbal
    )
    target_link_libraries(GimbalMediaSessionPolicyTest PRIVATE Qt6::Core Qt6::Test)
    add_test(NAME GimbalMediaSessionPolicyTest COMMAND $<TARGET_FILE:GimbalMediaSessionPolicyTest>)
    add_custom_target(check_gimbal_media_session_policy
        COMMAND $<TARGET_FILE:GimbalMediaSessionPolicyTest>
        DEPENDS GimbalMediaSessionPolicyTest
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
        USES_TERMINAL
    )

    qt_add_executable(GimbalPhotoCapturePolicyTest
        test/Gimbal/GimbalPhotoCapturePolicyTest.cc
        src/Gimbal/GimbalPhotoCapturePolicy.cc
        src/Gimbal/GimbalPhotoCapturePolicy.h
    )
    target_include_directories(GimbalPhotoCapturePolicyTest PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/Gimbal
    )
    target_link_libraries(GimbalPhotoCapturePolicyTest PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Test
    )
    add_test(NAME GimbalPhotoCapturePolicyTest COMMAND $<TARGET_FILE:GimbalPhotoCapturePolicyTest>)
    add_custom_target(check_gimbal_photo_capture_policy
        COMMAND $<TARGET_FILE:GimbalPhotoCapturePolicyTest>
        DEPENDS GimbalPhotoCapturePolicyTest
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
        USES_TERMINAL
    )

    qt_add_executable(GimbalAzimuthPolicyTest
        test/Gimbal/GimbalAzimuthPolicyTest.cc
        src/Gimbal/GimbalAzimuthPolicy.cc
        src/Gimbal/GimbalAzimuthPolicy.h
        src/Gimbal/GimbalHeadingTelemetry.cc
        src/Gimbal/GimbalHeadingTelemetry.h
    )
    target_include_directories(GimbalAzimuthPolicyTest PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/Gimbal
    )
    target_link_libraries(GimbalAzimuthPolicyTest PRIVATE Qt6::Core Qt6::Test)
    add_test(NAME GimbalAzimuthPolicyTest COMMAND $<TARGET_FILE:GimbalAzimuthPolicyTest>)
    add_custom_target(check_gimbal_azimuth_policy
        COMMAND $<TARGET_FILE:GimbalAzimuthPolicyTest>
        DEPENDS GimbalAzimuthPolicyTest
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
        USES_TERMINAL
    )

    # Compile the production coordinator against test-only transport/telemetry
    # doubles. Never add these include directories to the application target.
    qt_add_executable(GimbalCenterCoordinatorTest
        test/Gimbal/GimbalCenterCoordinatorTest.cc
        test/Gimbal/CoordinatorStubs/TestDoubles.h
        src/Gimbal/GimbalCenterCoordinator.cc
        src/Gimbal/GimbalCenterCoordinator.h
        src/Gimbal/Ch10GimbalActionState.h
        src/Android/UniRcChannelPolicy.cc
        src/Android/UniRcChannelPolicy.h
    )
    target_include_directories(GimbalCenterCoordinatorTest BEFORE PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/test/Gimbal/CoordinatorStubs
        ${CMAKE_CURRENT_SOURCE_DIR}/src/Gimbal
        ${CMAKE_CURRENT_SOURCE_DIR}/src/Android
    )
    target_link_libraries(GimbalCenterCoordinatorTest PRIVATE Qt6::Core Qt6::Test)
    add_test(NAME GimbalCenterCoordinatorTest COMMAND $<TARGET_FILE:GimbalCenterCoordinatorTest>)
    add_custom_target(check_gimbal_center_coordinator
        COMMAND $<TARGET_FILE:GimbalCenterCoordinatorTest>
        DEPENDS GimbalCenterCoordinatorTest
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
        USES_TERMINAL
    )

    qt_add_executable(GimbalHeadingTelemetryTest
        test/Gimbal/GimbalHeadingTelemetryTest.cc
        src/Gimbal/GimbalHeadingTelemetry.cc
        src/Gimbal/GimbalHeadingTelemetry.h
    )
    target_include_directories(GimbalHeadingTelemetryTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/Gimbal)
    target_link_libraries(GimbalHeadingTelemetryTest PRIVATE Qt6::Core Qt6::Test)
    add_test(NAME GimbalHeadingTelemetryTest COMMAND $<TARGET_FILE:GimbalHeadingTelemetryTest>)
    add_custom_target(check_gimbal_heading_telemetry
        COMMAND $<TARGET_FILE:GimbalHeadingTelemetryTest>
        DEPENDS GimbalHeadingTelemetryTest
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
        USES_TERMINAL
    )

    qt_add_executable(GimbalAzimuthProviderTest
        test/Gimbal/GimbalAzimuthProviderTest.cc
        test/Gimbal/AzimuthStubs/TestDoubles.h
        src/Gimbal/GimbalAzimuthProvider.cc
        src/Gimbal/GimbalAzimuthProvider.h
        src/Gimbal/GimbalAzimuthPolicy.cc
        src/Gimbal/GimbalAzimuthPolicy.h
        src/Gimbal/GimbalHeadingTelemetry.cc
        src/Gimbal/GimbalHeadingTelemetry.h
    )
    target_include_directories(GimbalAzimuthProviderTest BEFORE PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/test/Gimbal/AzimuthStubs
        ${CMAKE_CURRENT_SOURCE_DIR}/src/Gimbal
        ${mavlink_SOURCE_DIR}
    )
    target_link_libraries(GimbalAzimuthProviderTest PRIVATE Qt6::Core Qt6::Test)
    add_test(NAME GimbalAzimuthProviderTest COMMAND $<TARGET_FILE:GimbalAzimuthProviderTest>)
    add_custom_target(check_gimbal_azimuth_provider
        COMMAND $<TARGET_FILE:GimbalAzimuthProviderTest>
        DEPENDS GimbalAzimuthProviderTest
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
        USES_TERMINAL
    )

    qt_add_executable(GimbalModeControllerTest
        test/Gimbal/GimbalModeControllerTest.cc
        test/Gimbal/ModeStubs/TestDoubles.h
        src/Gimbal/GimbalModeController.cc
        src/Gimbal/GimbalModeController.h
    )
    target_include_directories(GimbalModeControllerTest BEFORE PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/test/Gimbal/ModeStubs
        ${CMAKE_CURRENT_SOURCE_DIR}/src/Gimbal
        ${mavlink_SOURCE_DIR}
    )
    target_link_libraries(GimbalModeControllerTest PRIVATE Qt6::Core Qt6::Test)
    add_test(NAME GimbalModeControllerTest COMMAND $<TARGET_FILE:GimbalModeControllerTest>)

    qt_add_executable(FuelCellControllerManagerTest
        test/FuelCellController/FuelCellControllerManagerTest.cc
        test/FuelCellController/Stubs/TestDoubles.h
        src/FuelCellController/FuelCellControllerManager.cc
        src/FuelCellController/FuelCellControllerManager.h
        src/FuelCellTelemetry/FuelCellTelemetry.cc
        src/FuelCellTelemetry/FuelCellTelemetry.h
    )
    target_include_directories(FuelCellControllerManagerTest BEFORE PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/test/FuelCellController/Stubs
        ${CMAKE_CURRENT_SOURCE_DIR}/src/FuelCellController
        ${CMAKE_CURRENT_SOURCE_DIR}/src/FuelCellTelemetry
        ${CMAKE_SOURCE_DIR}/src/MAVLink
        ${mavlink_SOURCE_DIR}
        ${mavlink_SOURCE_DIR}/all
    )
    target_link_libraries(FuelCellControllerManagerTest PRIVATE Qt6::Core Qt6::Network Qt6::Test)
    add_test(NAME FuelCellControllerManagerTest COMMAND $<TARGET_FILE:FuelCellControllerManagerTest>)

    qt_add_executable(SiyiModeQueryTest
        test/Gimbal/SiyiModeQueryTest.cc
        src/Gimbal/SiyiSdk.cc
        src/Gimbal/SiyiSdk.h
        src/Gimbal/SiyiProtocol.cc
        src/Gimbal/SiyiProtocol.h
    )
    target_include_directories(SiyiModeQueryTest BEFORE PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/test/Gimbal/ModeStubs
        ${CMAKE_CURRENT_SOURCE_DIR}/src/Gimbal
    )
    target_link_libraries(SiyiModeQueryTest PRIVATE Qt6::Core Qt6::Network Qt6::Test)
    add_test(NAME SiyiModeQueryTest COMMAND $<TARGET_FILE:SiyiModeQueryTest>)
    add_custom_target(check_gimbal_mode_sync
        COMMAND $<TARGET_FILE:GimbalModeControllerTest>
        COMMAND $<TARGET_FILE:SiyiModeQueryTest>
        DEPENDS GimbalModeControllerTest SiyiModeQueryTest
        USES_TERMINAL
    )

    qt_add_executable(UniRcProtocolTest
        test/Android/UniRcProtocolTest.cc
        src/Android/UniRcChannelPolicy.cc
        src/Android/UniRcChannelPolicy.h
        src/Android/UniRcProtocol.cc
        src/Android/UniRcProtocol.h
        src/Gimbal/Ch10GimbalActionState.h
    )
    target_include_directories(UniRcProtocolTest PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/Android
        ${CMAKE_CURRENT_SOURCE_DIR}/src/Gimbal
    )
    target_link_libraries(UniRcProtocolTest PRIVATE
        Qt6::Core
        Qt6::Test
    )
    add_test(NAME UniRcProtocolTest COMMAND $<TARGET_FILE:UniRcProtocolTest>)
    add_custom_target(check_unirc_protocol
        COMMAND $<TARGET_FILE:UniRcProtocolTest>
        DEPENDS UniRcProtocolTest
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
        USES_TERMINAL
    )

    qt_add_executable(UniRcLinkStatusTest
        test/Android/UniRcLinkStatusTest.cc
        src/Android/UniRcLinkStatus.cc
        src/Android/UniRcLinkStatus.h
    )
    target_include_directories(UniRcLinkStatusTest PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/Android
    )
    target_link_libraries(UniRcLinkStatusTest PRIVATE Qt6::Core Qt6::Test)
    add_test(NAME UniRcLinkStatusTest COMMAND $<TARGET_FILE:UniRcLinkStatusTest>)
    add_custom_target(check_unirc_link_status
        COMMAND $<TARGET_FILE:UniRcLinkStatusTest>
        DEPENDS UniRcLinkStatusTest
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
        USES_TERMINAL
    )

    qt_add_executable(UniRcSerialPortTest
        test/Android/UniRcSerialPortTest.cc
        src/Android/UniRcSerialPort.cc
        src/Android/UniRcSerialPort.h
    )
    target_include_directories(UniRcSerialPortTest PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/Android
    )
    target_link_libraries(UniRcSerialPortTest PRIVATE Qt6::Core Qt6::Test)
    add_test(NAME UniRcSerialPortTest COMMAND $<TARGET_FILE:UniRcSerialPortTest>)
    add_custom_target(check_unirc_serial_port
        COMMAND $<TARGET_FILE:UniRcSerialPortTest>
        DEPENDS UniRcSerialPortTest
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
        USES_TERMINAL
    )

    qt_add_executable(AndroidH265DecoderRoutePolicyTest
        test/VideoManager/VideoReceiver/GStreamer/AndroidH265DecoderRoutePolicyTest.cc
        src/VideoManager/VideoReceiver/GStreamer/AndroidH265DecoderCapsPolicy.cc
        src/VideoManager/VideoReceiver/GStreamer/AndroidH265DecoderCapsPolicy.h
        src/VideoManager/VideoReceiver/GStreamer/AndroidH265DecoderRoutePolicy.cc
        src/VideoManager/VideoReceiver/GStreamer/AndroidH265DecoderRoutePolicy.h
        src/VideoManager/VideoReceiver/GStreamer/AndroidH265StreamFormatPolicy.cc
        src/VideoManager/VideoReceiver/GStreamer/AndroidH265StreamFormatPolicy.h
    )
    target_include_directories(AndroidH265DecoderRoutePolicyTest PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/VideoManager/VideoReceiver/GStreamer
    )
    target_link_libraries(AndroidH265DecoderRoutePolicyTest PRIVATE
        Qt6::Core
        Qt6::Test
    )
    add_test(
        NAME AndroidH265DecoderRoutePolicyTest
        COMMAND $<TARGET_FILE:AndroidH265DecoderRoutePolicyTest>
    )
    add_custom_target(check_android_h265_decoder_route_policy
        COMMAND $<TARGET_FILE:AndroidH265DecoderRoutePolicyTest>
        DEPENDS AndroidH265DecoderRoutePolicyTest
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
        USES_TERMINAL
    )
endif()

# custom.ts 仅作为模板；实际语言目录由根目录 qt_add_translations 编译。
file(GLOB CUSTOM_TS_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/translations/custom_*.ts"
)
set(CUSTOM_TS_SOURCES "${CUSTOM_TS_SOURCES}" PARENT_SCOPE)
