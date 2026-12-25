cmake_minimum_required(VERSION 3.21)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION")
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" isflab_version LIMIT_COUNT 1)
if(DEFINED ISFLAB_TAG_VERSION)
    set(isflab_version "${ISFLAB_TAG_VERSION}")
endif()
project(ISFLab VERSION "${isflab_version}" LANGUAGES CXX)

# Published tag builds carry the plain release number ("0.2.1"); every other build also carries the commits since
# that release ("0.2.1+3") and a trailing "+" when it has uncommitted changes ("0.2.1+3+").
set(ISFLAB_DISPLAY_VERSION "${PROJECT_VERSION}")
if(NOT DEFINED ISFLAB_TAG_VERSION AND NOT ISFLAB_RELEASE_BUILD)
    include(third_party/pxs-qt/cmake/PixelStereoBuildId.cmake)
    pxs_nearest_release("${CMAKE_CURRENT_SOURCE_DIR}" isflab_release)
    if(NOT isflab_release STREQUAL "")
        set(ISFLAB_DISPLAY_VERSION "${isflab_release}") # the tag the commits are counted from, even before VERSION catches up
    endif()
    pxs_build_suffix("${CMAKE_CURRENT_SOURCE_DIR}" isflab_suffix)
    string(APPEND ISFLAB_DISPLAY_VERSION "${isflab_suffix}")
    execute_process(COMMAND git symbolic-ref -q HEAD WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        OUTPUT_VARIABLE isflab_branch_ref OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    foreach(isflab_ref HEAD ${isflab_branch_ref} packed-refs)
        execute_process(COMMAND git rev-parse --path-format=absolute --git-path ${isflab_ref}
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" OUTPUT_VARIABLE isflab_ref_path
            OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
        if(EXISTS "${isflab_ref_path}")
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${isflab_ref_path}")
        endif()
    endforeach()
endif()

# QRhi (Metal, Direct3D 11, OpenGL on Linux) and its shaders, baked at run time. QRhiWidget needs Qt 6.7; QRhi is
# semi-public, in Qt's private headers.
set(QT_NO_PRIVATE_MODULE_WARNING ON)
find_package(Qt6 6.7 REQUIRED COMPONENTS Widgets Multimedia ShaderTools)
foreach(private GuiPrivate ShaderToolsPrivate)
    if(NOT TARGET Qt6::${private}) # up to Qt 6.8 they come with their public modules
        find_package(Qt6 QUIET COMPONENTS ${private})
    endif()
    if(NOT TARGET Qt6::${private})
        message(FATAL_ERROR "Qt6::${private} not found: QRhi needs Qt's private headers")
    endif()
endforeach()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

add_library(ISFLabCore STATIC
    src/core/ISFScanner.h src/core/ISFScanner.cpp
    src/core/Library.h src/core/Library.cpp
    src/core/ZipExport.h src/core/ZipExport.cpp
)
target_include_directories(ISFLabCore PUBLIC src/core)
target_link_libraries(ISFLabCore PUBLIC Qt6::Core)

add_library(ISFLabEngine STATIC
    src/engine/ShaderEngine.h src/engine/ShaderEngine.cpp
    src/engine/DimensionExpression.h src/engine/DimensionExpression.cpp
    src/engine/MaterialGenerators.h src/engine/MaterialGenerators.cpp
    src/engine/MaterialSource.h src/engine/MaterialSource.cpp
    src/engine/TestPatterns.h src/engine/TestPatterns.cpp
    src/engine/ShaderChecker.h src/engine/ShaderChecker.cpp
    src/engine/ShaderThumbnail.h src/engine/ShaderThumbnail.cpp
    src/engine/RhiSupport.h src/engine/RhiSupport.cpp
)
target_include_directories(ISFLabEngine PUBLIC src/engine src/engine/input)
target_link_libraries(ISFLabEngine PUBLIC ISFLabCore Qt6::Gui Qt6::GuiPrivate Qt6::ShaderToolsPrivate)

qt_add_resources(ISFLabEngine madmapper PREFIX "/madmapper" BASE "third_party/madmapper"
    FILES third_party/madmapper/MadCommon.glsl third_party/madmapper/MadNoise.glsl
          third_party/madmapper/MadSDF.glsl third_party/madmapper/noiseLUT.png)

qt_add_executable(ISFLab WIN32 MACOSX_BUNDLE
    src/app/main.cpp
    src/app/AppStyle.h src/app/AppStyle.cpp
    src/app/SettingsKeys.h
    src/app/ShaderTypes.h src/app/ShaderTypes.cpp
    src/app/MainWindow.h src/app/MainWindow.cpp
    src/app/MediaBin.h src/app/MediaBin.cpp
    src/app/LibraryActions.h src/app/LibraryActions.cpp
    src/app/PreviewPanel.h src/app/PreviewPanel.cpp
    src/app/ParameterPanel.h src/app/ParameterPanel.cpp
    src/app/ShaderDocument.h src/app/ShaderDocument.cpp
    src/app/SourceEditor.h src/app/SourceEditor.cpp
    src/app/FindBar.h src/app/FindBar.cpp
    src/app/ShaderCheckWorker.h src/app/ShaderCheckWorker.cpp
    src/app/HeaderInspector.h src/app/HeaderInspector.cpp
    src/app/DiagnosticsPanel.h src/app/DiagnosticsPanel.cpp
    src/app/UiHelpers.h
    src/app/ShaderPreview.h src/app/ShaderPreview.cpp
)
qt_add_resources(ISFLab branding PREFIX "/" FILES assets/ISFLab-rounded.png)
# Network transports and local GPU sharing.
if(APPLE)
    enable_language(C OBJC OBJCXX) # before pxs-texshare: Syphon's sources are Objective-C
endif()
add_subdirectory(third_party/pxs-av EXCLUDE_FROM_ALL)
add_subdirectory(third_party/pxs-texshare EXCLUDE_FROM_ALL)

set(live_source src/engine/input/NoLiveInput.cpp)
set(live_libraries)
if(APPLE)
    set_property(TARGET ISFLabEngine PROPERTY OBJCXX_STANDARD 20)
    set(live_source src/engine/input/SyphonInput.mm)
    set_source_files_properties(src/engine/input/SyphonInput.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    set(live_libraries pxs-texshare::syphon "-framework Metal")
elseif(WIN32)
    set(live_source src/engine/input/SpoutInput.cpp)
    set(live_libraries pxs-texshare::spout d3d11)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(GSTREAMER QUIET IMPORTED_TARGET gstreamer-app-1.0 gstreamer-video-1.0)
        if(GSTREAMER_FOUND)
            set(live_source src/engine/input/ShmInput.cpp)
            set(live_libraries PkgConfig::GSTREAMER)
        endif()
    endif()
endif()
target_sources(ISFLabEngine PRIVATE src/engine/input/LiveInput.h src/engine/input/NetworkInput.cpp ${live_source})
target_link_libraries(ISFLabEngine PRIVATE ${live_libraries})

# Video outputs: the rendered picture shared with other software. Each one is optional at build time (an option, and
# its platform) and does nothing until it is enabled in the application.
#  - Syphon (macOS), Spout (Windows): the GPU texture is shared, never read back
#  - v4l2loopback (Linux): a virtual webcam; needs the kernel's V4L2 header, and the module at run time
#  - NDI and OMT (all platforms): network, as sources too; the NDI runtime, libomt and libvmx are loaded at run time
option(ISFLAB_OUTPUT_SYPHON "Syphon video output (macOS)" ON)
option(ISFLAB_OUTPUT_SPOUT "Spout video output (Windows)" ON)
option(ISFLAB_OUTPUT_V4L2 "Virtual webcam video output through v4l2loopback (Linux)" ON)
option(ISFLAB_OUTPUT_OMT "OMT (Open Media Transport) network video, libomt loaded at run time" ON)
option(ISFLAB_OUTPUT_NDI "NDI network video, the NDI runtime loaded at run time" ON)
target_sources(ISFLabEngine PRIVATE
    src/engine/output/VideoOutput.h src/engine/output/PixelConvert.h src/engine/output/PixelConvert.cpp
    src/engine/output/CpuSendThread.h src/engine/output/CpuSendThread.cpp
    src/engine/output/OutputManager.h src/engine/output/OutputManager.cpp
    src/engine/output/OutputNone.cpp)
target_include_directories(ISFLabEngine PUBLIC src/engine/output)
if(APPLE AND ISFLAB_OUTPUT_SYPHON)
    target_sources(ISFLabEngine PRIVATE src/engine/output/OutputSyphon.mm)
    set_source_files_properties(src/engine/output/OutputSyphon.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    target_compile_definitions(ISFLabEngine PRIVATE ISFLAB_OUTPUT_SYPHON)
endif()
if(WIN32 AND ISFLAB_OUTPUT_SPOUT)
    target_sources(ISFLabEngine PRIVATE src/engine/output/OutputSpout.cpp)
    target_compile_definitions(ISFLabEngine PRIVATE ISFLAB_OUTPUT_SPOUT)
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND ISFLAB_OUTPUT_V4L2)
    include(CheckIncludeFileCXX)
    check_include_file_cxx(linux/videodev2.h isflab_has_v4l2)
    if(isflab_has_v4l2)
        target_sources(ISFLabEngine PRIVATE src/engine/output/OutputV4l2.cpp)
        target_compile_definitions(ISFLabEngine PRIVATE ISFLAB_OUTPUT_V4L2)
    else()
        message(WARNING "linux/videodev2.h not found: built without the virtual webcam output")
    endif()
endif()
if(ISFLAB_OUTPUT_OMT)
    target_compile_definitions(ISFLabEngine PRIVATE ISFLAB_OUTPUT_OMT)
    target_link_libraries(ISFLabEngine PRIVATE pxs-av::omt)
endif()
if(ISFLAB_OUTPUT_NDI)
    target_compile_definitions(ISFLabEngine PRIVATE ISFLAB_OUTPUT_NDI)
    target_link_libraries(ISFLabEngine PRIVATE pxs-av::ndi)
endif()
if(ISFLAB_OUTPUT_OMT OR ISFLAB_OUTPUT_NDI)
    target_sources(ISFLabEngine PRIVATE src/engine/output/OutputNetwork.cpp)
endif()
target_link_libraries(ISFLabEngine PRIVATE pxs-av::core)
# Shared Pixel Stereo code (SliderField, ColorPicker), pinned as a submodule
set(PXS_BUILD_TESTS OFF)
add_subdirectory(third_party/pxs-qt pxs EXCLUDE_FROM_ALL)
target_link_libraries(ISFLab PRIVATE ISFLabEngine Qt6::Widgets Qt6::Multimedia pxs::theme pxs::widgets pxs::coreui)
target_compile_definitions(ISFLab PRIVATE ISFLAB_VERSION="${ISFLAB_DISPLAY_VERSION}")
if(MSVC)
    target_compile_options(ISFLab PRIVATE /utf-8)
    target_compile_options(ISFLabEngine PRIVATE /utf-8)
    target_compile_options(ISFLabCore PRIVATE /utf-8)
endif()
# The application carries its version in its name ("ISFLab 0.1.5.app"), as NyxMap does.
# Linux keeps the plain executable name that the .desktop entry launches.
# Qt's Windows deploy script cannot take a space in the executable name: on Windows the build keeps
# ISFLab.exe and the CI renames it to "ISFLab 0.1.7.exe" once the install has deployed Qt.
set(ISFLAB_APP_NAME "ISFLab ${ISFLAB_DISPLAY_VERSION}")
if(APPLE)
    set_target_properties(ISFLab PROPERTIES OUTPUT_NAME "${ISFLAB_APP_NAME}")
endif()
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/application.json"
    CONTENT "{\"name\":\"${ISFLAB_APP_NAME}\",\"version\":\"${ISFLAB_DISPLAY_VERSION}\",\"executable\":\"$<TARGET_FILE_NAME:ISFLab>\"}\n")
set_target_properties(ISFLab PROPERTIES
    MACOSX_BUNDLE_GUI_IDENTIFIER "studio.pixelstereo.isflab"
    MACOSX_BUNDLE_BUNDLE_NAME "${ISFLAB_APP_NAME}"
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
    MACOSX_BUNDLE_COPYRIGHT "Pixel Stereo"
    MACOSX_BUNDLE_ICON_FILE "ISFLab.icns"
)

if(WIN32)
    configure_file(src/app/windows.rc.in windows.rc @ONLY)
    target_sources(ISFLab PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/windows.rc")
endif()

set(madmapper_resources
    third_party/madmapper/MadCommon.glsl
    third_party/madmapper/MadNoise.glsl
    third_party/madmapper/MadSDF.glsl
    third_party/madmapper/noiseLUT.png
    third_party/madmapper/LICENSE
    third_party/madmapper/LICENSE-webgl-noise
    third_party/madmapper/README.md
)
set(demo_shaders examples/ColorWave.fs examples/Invert.fs examples/Crossfade.fs)
if(APPLE)
    file(READ "${CMAKE_ROOT}/Modules/MacOSXBundleInfo.plist.in" macos_bundle_plist)
    # The file types the Quick Look extensions preview: .fs is declared by macOS as a GLSL fragment shader (imported
    # here for systems where it is not), .isf by ISFLab.
    file(READ src/quicklook/ContentTypes.plist.fragment macos_content_types)
    string(REPLACE "</dict>" "    <key>NSMicrophoneUsageDescription</key>\n    <string>ISFLab uses audio input for audio-reactive shader previews.</string>\n${macos_content_types}</dict>"
        macos_bundle_plist "${macos_bundle_plist}")
    file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/ISFLabInfo.plist.in"
        CONTENT "${macos_bundle_plist}" @ONLY)
    set_target_properties(ISFLab PROPERTIES MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_BINARY_DIR}/ISFLabInfo.plist.in")
    if(TARGET Qt6::QDarwinMicrophonePermissionPlugin)
        qt_import_plugins(ISFLab INCLUDE Qt6::QDarwinMicrophonePermissionPlugin)
    endif()
    target_sources(ISFLab PRIVATE src/app/MacApplicationIcon.mm ${demo_shaders} third_party/pxs-texshare/third_party/syphon/License.txt assets/ISFLab.icns ${madmapper_resources})
    set_source_files_properties(${madmapper_resources} PROPERTIES MACOSX_PACKAGE_LOCATION "Resources/madmapper")
    target_link_libraries(ISFLab PRIVATE "-framework AppKit")
    set_source_files_properties(assets/ISFLab.icns PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")
    set_source_files_properties(third_party/pxs-texshare/third_party/syphon/License.txt PROPERTIES MACOSX_PACKAGE_LOCATION "Resources/licenses")
    set_source_files_properties(${demo_shaders} PROPERTIES MACOSX_PACKAGE_LOCATION "Resources/examples")
else()
    add_custom_command(TARGET ISFLab POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:ISFLab>/examples"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${demo_shaders} "$<TARGET_FILE_DIR:ISFLab>/examples"
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
endif()

# isflab-thumbnail: the still of a shader that file browsers show (Quick Look, Explorer, freedesktop thumbnailers),
# rendered in a process of its own. Qt GUI only. WIN32: Explorer starts it without a console window.
include(GNUInstallDirs)
qt_add_executable(isflab-thumbnail WIN32 src/thumbnail/main.cpp)
target_link_libraries(isflab-thumbnail PRIVATE ISFLabEngine)
if(MSVC)
    target_compile_options(isflab-thumbnail PRIVATE /utf-8)
endif()
if(APPLE)
    # Inside the Quick Look extensions (Contents/PlugIns/<extension>.appex/Contents/MacOS): the application's Qt
    set_property(TARGET isflab-thumbnail APPEND PROPERTY BUILD_RPATH "@executable_path/../../../../Frameworks")
else()
    set_target_properties(isflab-thumbnail PROPERTIES INSTALL_RPATH "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}")
    install(TARGETS isflab-thumbnail RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
endif()

# Explorer thumbnails (Windows): a COM thumbnail provider that runs isflab-thumbnail.exe from its folder. Its own C
# runtime is linked in: Explorer loads it in a process that does not look next to it for one. ISFLab registers it for
# the current user when it starts.
if(WIN32)
    add_library(isflab-thumbnail-provider SHARED src/windows/ThumbnailProvider.cpp src/windows/ThumbnailProvider.def)
    set_target_properties(isflab-thumbnail-provider PROPERTIES AUTOMOC OFF PREFIX ""
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    target_compile_definitions(isflab-thumbnail-provider PRIVATE UNICODE _UNICODE)
    target_link_libraries(isflab-thumbnail-provider PRIVATE ole32 uuid shell32 advapi32 windowscodecs)
    add_dependencies(ISFLab isflab-thumbnail-provider isflab-thumbnail)
    install(FILES "$<TARGET_FILE:isflab-thumbnail-provider>" DESTINATION "${CMAKE_INSTALL_BINDIR}")
endif()

# Quick Look (macOS): Finder icons and the space-bar preview of ISF shaders. The extensions are embedded in
# Contents/PlugIns and signed with the App Sandbox entitlement that macOS requires of every app extension. That sandbox
# forbids starting a process, so they render in their own process, with the engine linked in and the application's Qt.
option(ISFLAB_QUICKLOOK "Quick Look thumbnail and preview extensions (macOS)" ON)
if(APPLE AND ISFLAB_QUICKLOOK)
    function(isflab_quicklook_extension target suffix name point class attributes)
        set(extension_name "${name}")
        set(extension_point "${point}")
        set(extension_class "${class}")
        set(extension_attributes "${attributes}")
        configure_file(src/quicklook/Extension.plist.in "${CMAKE_CURRENT_BINARY_DIR}/${target}.plist.in" @ONLY)
        add_executable(${target} MACOSX_BUNDLE ${ARGN} src/quicklook/ShaderImage.h src/quicklook/ShaderImage.mm)
        set_target_properties(${target} PROPERTIES BUNDLE_EXTENSION appex AUTOMOC OFF OBJCXX_STANDARD 20
            MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_BINARY_DIR}/${target}.plist.in"
            MACOSX_BUNDLE_GUI_IDENTIFIER "studio.pixelstereo.isflab.${suffix}"
            MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
            MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
            MACOSX_BUNDLE_COPYRIGHT "Pixel Stereo")
        # ISFLab.app/Contents/PlugIns/<extension>.appex/Contents/MacOS: the application's Qt
        set_property(TARGET ${target} APPEND PROPERTY BUILD_RPATH "@executable_path/../../../../Frameworks")
        target_compile_options(${target} PRIVATE -fobjc-arc)
        target_link_options(${target} PRIVATE -e _NSExtensionMain)
        target_link_libraries(${target} PRIVATE ISFLabEngine "-framework Foundation" "-framework QuickLookThumbnailing"
            "-framework QuickLookUI" "-framework CoreGraphics" "-framework UniformTypeIdentifiers")
        add_dependencies(ISFLab ${target})
        # Embedded when the extension is built, which may happen without the application being linked again
        set(appex "$<TARGET_BUNDLE_CONTENT_DIR:ISFLab>/PlugIns/${target}.appex")
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E remove_directory "${appex}"
            COMMAND "${CMAKE_COMMAND}" -E copy_directory "$<TARGET_BUNDLE_DIR:${target}>" "${appex}"
            # The sandbox lets the extension list only its own bundle: Qt's platform plugin is found there.
            COMMAND "${CMAKE_COMMAND}" -E copy "$<TARGET_FILE:Qt6::QCocoaIntegrationPlugin>"
                "${appex}/Contents/PlugIns/platforms/libqcocoa.dylib"
            COMMAND codesign --force --sign - "${appex}/Contents/PlugIns/platforms/libqcocoa.dylib"
            COMMAND codesign --force --sign - --entitlements
                "${CMAKE_CURRENT_SOURCE_DIR}/src/quicklook/Extension.entitlements" "${appex}"
            VERBATIM)
    endfunction()
    isflab_quicklook_extension(ISFLabThumbnail thumbnail "ISFLab Thumbnail" com.apple.quicklook.thumbnail
        ISFLabThumbnailProvider "\n            <key>QLThumbnailMinimumDimension</key>\n            <integer>0</integer>"
        src/quicklook/ThumbnailProvider.m)
    isflab_quicklook_extension(ISFLabPreview preview "ISFLab Preview" com.apple.quicklook.preview
        ISFLabPreviewProvider "\n            <key>QLIsDataBasedPreview</key>\n            <true/>"
        src/quicklook/PreviewProvider.m)
endif()

include(GNUInstallDirs)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    install(FILES assets/studio.pixelstereo.isflab.desktop DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
    install(FILES assets/ISFLab-256.png DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/256x256/apps"
        RENAME studio.pixelstereo.isflab.png)
    # File manager icons of ISF shaders (Nautilus, Nemo, Caja, Thunar through Tumbler): the MIME type, and the
    # thumbnailer that runs isflab-thumbnail. The MIME database is updated by the package manager, or by
    # update-mime-database for an install by hand.
    install(FILES assets/studio.pixelstereo.isflab.xml DESTINATION "${CMAKE_INSTALL_DATADIR}/mime/packages")
    install(FILES assets/studio.pixelstereo.isflab.thumbnailer DESTINATION "${CMAKE_INSTALL_DATADIR}/thumbnailers")
endif()
install(TARGETS ISFLab BUNDLE DESTINATION . RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
if(WIN32)
    install(FILES third_party/pxs-texshare/third_party/spout2/LICENSE DESTINATION licenses RENAME Spout.txt)
endif()
if(NOT APPLE)
    install(FILES ${demo_shaders} DESTINATION examples)
    install(FILES ${madmapper_resources} DESTINATION "${CMAKE_INSTALL_DATADIR}/isflab/madmapper")
endif()
if(APPLE OR WIN32 OR (CMAKE_SYSTEM_NAME STREQUAL "Linux" AND Qt6_VERSION VERSION_GREATER_EQUAL 6.8))
    set(ISFLAB_MACOS_DEPLOY_LIBPATH "" CACHE PATH "Extra framework location for macdeployqt")
    set(deploy_options)
    if(APPLE AND ISFLAB_MACOS_DEPLOY_LIBPATH)
        list(APPEND deploy_options DEPLOY_TOOL_OPTIONS "-libpath=${ISFLAB_MACOS_DEPLOY_LIBPATH}")
    endif()
    qt_generate_deploy_app_script(TARGET ISFLab OUTPUT_SCRIPT deploy_script NO_UNSUPPORTED_PLATFORM_ERROR ${deploy_options})
    install(SCRIPT "${deploy_script}")
    if(APPLE AND ISFLAB_QUICKLOOK)
        install(CODE "set(BUNDLE \"\${CMAKE_INSTALL_PREFIX}/${ISFLAB_APP_NAME}.app\")
            include(\"${CMAKE_CURRENT_SOURCE_DIR}/cmake/QuickLookDeploy.cmake\")")
    endif()
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(ISFLabLibraryTest tests/LibraryTest.cpp)
    target_compile_definitions(ISFLabLibraryTest PRIVATE ISFLAB_EXAMPLES="${CMAKE_CURRENT_SOURCE_DIR}/examples")
    target_link_libraries(ISFLabLibraryTest PRIVATE ISFLabCore)
    add_test(NAME library COMMAND ISFLabLibraryTest)
    add_executable(ISFLabScannerTest tests/ScannerTest.cpp)
    target_link_libraries(ISFLabScannerTest PRIVATE ISFLabCore)
    add_test(NAME scanner COMMAND ISFLabScannerTest)
    add_executable(ISFLabEngineTest tests/EngineTest.cpp)
    target_link_libraries(ISFLabEngineTest PRIVATE ISFLabEngine)
    add_test(NAME engine COMMAND ISFLabEngineTest)
    add_test(NAME thumbnail COMMAND "${CMAKE_COMMAND}" "-DTHUMBNAIL=$<TARGET_FILE:isflab-thumbnail>"
        "-DEXAMPLES=${CMAKE_CURRENT_SOURCE_DIR}/examples" "-DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/thumbnails"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/ThumbnailTest.cmake")
    set_tests_properties(thumbnail PROPERTIES TIMEOUT 90)
    add_executable(ISFLabOutputTest tests/OutputTest.cpp)
    target_link_libraries(ISFLabOutputTest PRIVATE ISFLabEngine)
    add_test(NAME output COMMAND ISFLabOutputTest)
    if(ISFLAB_OUTPUT_OMT)
        # With the real libomt: skipped (77) when the library or its discovery service is not installed
        add_executable(ISFLabOmtTest tests/OmtTest.cpp)
        target_link_libraries(ISFLabOmtTest PRIVATE ISFLabEngine pxs-av::omt)
        add_test(NAME omt COMMAND ISFLabOmtTest)
        set_tests_properties(omt PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77)
    endif()
endif()

if(BUILD_TESTING)
    add_test(NAME archive COMMAND "${CMAKE_COMMAND}" -E tar tf "${CMAKE_CURRENT_BINARY_DIR}/test-library.zip")
    set_tests_properties(library PROPERTIES FIXTURES_SETUP exported_library)
    set_tests_properties(archive PROPERTIES FIXTURES_REQUIRED exported_library
        PASS_REGULAR_EXPRESSION "Transitions/Crossfade.fs")
endif()

if(BUILD_TESTING)
    # The Media Bin's filters, offscreen (no display or GPU needed)
    qt_add_executable(ISFLabMediaBinTest tests/MediaBinTest.cpp src/app/MediaBin.h src/app/MediaBin.cpp
        src/app/ShaderTypes.h src/app/ShaderTypes.cpp src/app/AppStyle.h src/app/AppStyle.cpp)
    target_include_directories(ISFLabMediaBinTest PRIVATE src/app)
    target_link_libraries(ISFLabMediaBinTest PRIVATE ISFLabCore ISFLabEngine Qt6::Widgets pxs::theme)
    add_test(NAME mediabin COMMAND ISFLabMediaBinTest)
    set_tests_properties(mediabin PROPERTIES TIMEOUT 60)
endif()

if(BUILD_TESTING)
    # The Parameters panel, offscreen: nothing is drawn, no GPU needed
    qt_add_executable(ISFLabPanelTest tests/PanelTest.cpp src/app/ParameterPanel.h src/app/ParameterPanel.cpp
        src/app/ShaderPreview.h src/app/ShaderPreview.cpp)
    target_include_directories(ISFLabPanelTest PRIVATE src/app)
    target_link_libraries(ISFLabPanelTest PRIVATE ISFLabCore ISFLabEngine Qt6::Widgets Qt6::Multimedia
        pxs::theme pxs::widgets pxs::coreui)
    add_test(NAME panel COMMAND ISFLabPanelTest)
    set_tests_properties(panel PROPERTIES TIMEOUT 60 ENVIRONMENT QT_QPA_PLATFORM=offscreen)
endif()

option(ISFLAB_TEST_GPU "Run the preview and Syphon tests in a graphical session" OFF)
if(BUILD_TESTING AND ISFLAB_TEST_GPU)
    add_executable(ISFLabPreviewTest tests/PreviewTest.cpp src/app/ShaderPreview.cpp)
    target_include_directories(ISFLabPreviewTest PRIVATE src/app)
    target_compile_definitions(ISFLabPreviewTest PRIVATE ISFLAB_EXAMPLES="${CMAKE_CURRENT_SOURCE_DIR}/examples")
    target_link_libraries(ISFLabPreviewTest PRIVATE ISFLabEngine Qt6::Widgets Qt6::Multimedia)
    add_test(NAME preview COMMAND ISFLabPreviewTest)
    set_tests_properties(preview PROPERTIES TIMEOUT 15 SKIP_RETURN_CODE 77)
endif()

if(APPLE AND BUILD_TESTING AND ISFLAB_TEST_GPU)
    add_executable(ISFLabSyphonTest MACOSX_BUNDLE tests/SyphonTest.mm)
    set_target_properties(ISFLabSyphonTest PROPERTIES AUTOMOC OFF OBJCXX_STANDARD 20
        MACOSX_BUNDLE_GUI_IDENTIFIER "studio.pixelstereo.isflab.syphon-test")
    set_source_files_properties(tests/SyphonTest.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    target_link_libraries(ISFLabSyphonTest PRIVATE Qt6::Widgets ISFLabEngine pxs-texshare::syphon "-framework Metal")
    add_test(NAME syphon COMMAND "$<TARGET_FILE:ISFLabSyphonTest>" --automated)
    set_tests_properties(syphon PROPERTIES TIMEOUT 15 SKIP_RETURN_CODE 77)
endif()
