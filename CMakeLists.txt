cmake_minimum_required(VERSION 3.22)

if(CMAKE_HOST_APPLE AND NOT CMAKE_SYSTEM_NAME)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "14.0" CACHE STRING
        "Minimum macOS version supported by Trichrome Lab")
    set(CMAKE_OSX_ARCHITECTURES "arm64" CACHE STRING
        "Supported macOS architecture (Apple Silicon)")
endif()

project(SoftLoafTrichrome
    VERSION 0.6
    DESCRIPTION "Trichrome Lab desktop application, based on SoftLoaf-Trichrome"
    LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(TRICHROME_DISPLAY_VERSION "${PROJECT_VERSION}")

option(SOFTLOAF_TRICHROME_BUILD_TOOLS "Build command line tools" ON)
option(SOFTLOAF_TRICHROME_BUILD_TESTS "Build smoke tests" ON)
option(SOFTLOAF_TRICHROME_BUILD_APP "Build Qt desktop app" ON)

if(WIN32)
    add_compile_definitions(
        WINVER=0x0A00
        _WIN32_WINNT=0x0A00
        NTDDI_VERSION=0x0A000000)
endif()

find_package(ZLIB REQUIRED)
find_package(OpenCV REQUIRED COMPONENTS core imgproc imgcodecs)
if(OpenCV_VERSION_MAJOR GREATER_EQUAL 5)
    find_package(OpenCV REQUIRED COMPONENTS core imgproc imgcodecs geometry)
endif()
find_package(TIFF REQUIRED)
find_package(lcms2 CONFIG QUIET)
if(TARGET lcms2::lcms2)
    set(SOFTLOAF_LCMS_TARGET lcms2::lcms2)
elseif(TARGET lcms2)
    set(SOFTLOAF_LCMS_TARGET lcms2)
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(LCMS2 REQUIRED IMPORTED_TARGET lcms2)
    set(SOFTLOAF_LCMS_TARGET PkgConfig::LCMS2)
endif()

option(TRICHROME_BUNDLED_LIBRAW "Build the included thread-safe LibRaw with OpenMP" ${WIN32})
if(TRICHROME_BUNDLED_LIBRAW)
    function(trichrome_add_libraw)
        set(BUILD_SHARED_LIBS OFF)
        set(ENABLE_OPENMP ON)
        set(ENABLE_EXAMPLES OFF)
        set(LIBRAW_INSTALL OFF)
        set(CMAKE_REQUIRE_FIND_PACKAGE_OpenMP ON)
        set(CMAKE_REQUIRE_FIND_PACKAGE_JPEG ON)
        add_subdirectory(third_party/libraw EXCLUDE_FROM_ALL)
        # Upstream expects GNU math constants (M_PI etc.) on MinGW.
        set_target_properties(raw_r PROPERTIES CXX_STANDARD 17 CXX_EXTENSIONS ON)
    endfunction()
    trichrome_add_libraw()
    set(SOFTLOAF_LIBRAW_TARGET raw_r)
else()
find_package(libraw CONFIG QUIET)
if(TARGET libraw::raw_r)
    set(SOFTLOAF_LIBRAW_TARGET libraw::raw_r)
elseif(APPLE)
    # The isolated autotools install supplies no CMake config. Require the
    # thread-safe library, including when pkg-config is not on the host.
    find_path(TRICHROME_LIBRAW_INCLUDE_DIR libraw/libraw.h REQUIRED)
    find_library(TRICHROME_LIBRAW_LIBRARY NAMES raw_r REQUIRED)
    add_library(trichrome_raw_r UNKNOWN IMPORTED)
    set_target_properties(trichrome_raw_r PROPERTIES
        IMPORTED_LOCATION "${TRICHROME_LIBRAW_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${TRICHROME_LIBRAW_INCLUDE_DIR}")
    set(SOFTLOAF_LIBRAW_TARGET trichrome_raw_r)
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(LIBRAW REQUIRED IMPORTED_TARGET libraw_r)
    set(SOFTLOAF_LIBRAW_TARGET PkgConfig::LIBRAW)
endif()
endif()

add_library(softloaf_trichrome INTERFACE)
target_include_directories(softloaf_trichrome INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)
target_link_libraries(softloaf_trichrome INTERFACE ZLIB::ZLIB ${OpenCV_LIBS} ${SOFTLOAF_LCMS_TARGET})

add_library(softloaf_trichrome_color STATIC
    src/color_management.cpp)
target_include_directories(softloaf_trichrome_color PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)
target_link_libraries(softloaf_trichrome_color PUBLIC
    ${SOFTLOAF_LCMS_TARGET})

if(SOFTLOAF_TRICHROME_BUILD_APP)
    add_subdirectory(third_party/adobe_dng)
    find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Qml Quick QuickControls2 QuickDialogs2 SerialPort Widgets)
    if(APPLE)
        enable_language(OBJCXX)
    endif()
    qt_standard_project_setup(REQUIRES 6.6)
    qt_policy(SET QTP0004 NEW)

    if(APPLE)
        set(SOFTLOAF_TRICHROME_NATIVE_OPEN_PANEL
            src/native_open_panel.mm
            src/native_open_panel.hpp)
        set(SOFTLOAF_TRICHROME_PLATFORM_RESOURCES
            resources/AppIconRounded.icns)
    else()
        set(SOFTLOAF_TRICHROME_NATIVE_OPEN_PANEL
            src/native_open_panel_stub.cpp
            src/native_open_panel.hpp)
        set(SOFTLOAF_TRICHROME_PLATFORM_RESOURCES)
        if(WIN32)
            set(SOFTLOAF_TRICHROME_PLATFORM_RESOURCES
                resources/windows_app_icon.rc)
            set_property(SOURCE resources/windows_app_icon.rc PROPERTY
                OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/resources/AppIcon.ico")
        endif()
    endif()

    qt_add_executable(softloaf_trichrome_app
        src/main.cpp
        src/desktop_decoder.cpp
        src/desktop_decoder.hpp
        src/ccm_calibration_controller.cpp
        src/ccm_calibration_controller.hpp
        src/export_writer.cpp
        src/export_writer.hpp
        src/dcp_pipeline.cpp
        src/dcp_pipeline.hpp
        src/input_icc.cpp src/input_icc.hpp src/studio_profiles.hpp
        src/hot_folder.cpp
        src/hot_folder.hpp
        ${SOFTLOAF_TRICHROME_NATIVE_OPEN_PANEL}
        src/obs_log.cpp
        src/obs_log.hpp
        src/rgb_light_controller.cpp
        src/rgb_light_controller.hpp
        src/rgb_light_protocol.cpp
        src/rgb_light_protocol.hpp
        src/trichrome_cache.cpp
        src/trichrome_cache.hpp
        src/light_calibration.cpp src/light_calibration.hpp src/light_meter.cpp src/light_meter.hpp
        src/light_advice.hpp src/light_delivery.hpp src/light_exposure_guide.hpp
        src/studio.cpp src/studio.hpp src/frame_geometry.hpp src/studio_optics.hpp src/studio_flat.hpp src/child_window_chrome.hpp
        src/trichrome_controller.cpp
        src/trichrome_controller.hpp
        src/trichrome_image_provider.cpp
        src/trichrome_image_provider.hpp
        ${SOFTLOAF_TRICHROME_PLATFORM_RESOURCES})

    # Qt 6.11 generates a QML type registration unit that includes the
    # controller as <ccm_calibration_controller.hpp>. Expose src/ so that
    # the generated unit can resolve that header on Windows/MinGW as well.
    target_include_directories(softloaf_trichrome_app PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(softloaf_trichrome_app PRIVATE trichrome_adobe_dng)
    target_compile_definitions(softloaf_trichrome_app PRIVATE
        SOFTLOAF_TRICHROME_APP_VERSION="${TRICHROME_DISPLAY_VERSION}")

    if(APPLE)
        set_source_files_properties(resources/AppIconRounded.icns
            PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")
    endif()

    set_target_properties(softloaf_trichrome_app PROPERTIES
        OUTPUT_NAME "Trichrome Lab"
        MACOSX_BUNDLE TRUE
        WIN32_EXECUTABLE TRUE
        MACOSX_BUNDLE_BUNDLE_NAME "Trichrome Lab"
        MACOSX_BUNDLE_GUI_IDENTIFIER "lab.trichrome.desktop"
        MACOSX_BUNDLE_ICON_FILE "AppIconRounded.icns"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${TRICHROME_DISPLAY_VERSION}"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}")

    if(APPLE)
        set_source_files_properties(src/native_open_panel.mm
            PROPERTIES LANGUAGE OBJCXX COMPILE_FLAGS "-fobjc-arc")
        set_target_properties(softloaf_trichrome_app PROPERTIES
            OBJCXX_STANDARD 20
            OBJCXX_STANDARD_REQUIRED YES
            MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/packaging/macos/Info.plist.in")
        target_link_libraries(softloaf_trichrome_app PRIVATE
            "-framework UniformTypeIdentifiers"
            "-framework Metal"
            "-framework AppKit"
            "-framework Foundation")
    elseif(WIN32)
        target_link_libraries(softloaf_trichrome_app PRIVATE
            d3d12 dxgi dxguid d3dcompiler comctl32)
    endif()

    file(GLOB LENS_XML CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/lensdb/db/*.xml")
    qt_add_resources(softloaf_trichrome_app "lensdb" PREFIX "/lensdb" BASE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/lensdb/db" FILES ${LENS_XML})
    set_source_files_properties(qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
    qt_add_qml_module(softloaf_trichrome_app
        URI SoftLoafTrichrome
        VERSION 1.0
        QML_FILES
            qml/Theme.qml
            qml/ControlSurface.qml
            qml/StudioIcon.qml
            qml/ErrorGuide.qml
            qml/StudioHistogram.qml
            qml/PanelGrip.qml
            qml/StudioTitleBar.qml
            qml/FrameNavigator.qml
            qml/FrameEditBar.qml
            qml/FrameCropOverlay.qml
            qml/LabToolButton.qml
            qml/TonePicker.qml
            qml/CaptureAutomation.qml
            qml/StudioWindow.qml
            qml/InputProfilePanel.qml
            qml/LightCalibrationWindow.qml
            qml/LightViewport.qml
            qml/LightShotGuide.qml
            qml/LightExposureCoach.qml
            qml/CalibrationComplete.qml
            qml/LightSetupGuide.qml
            qml/SettingsWindow.qml
            qml/SpectralCalibrationDialog.qml
            qml/CalibrationViewport.qml
            qml/StatusText.js
            qml/PresetDeleteDialog.qml
            qml/OrientationButton.qml
            qml/RgbLightWindow.qml
            qml/ThemedButton.qml
            qml/ThemedComboBox.qml
        RESOURCES
            resources/CuteNewDesignLogo.jpg
            resources/TrichromeLabIconRounded.png
            resources/TrichromeLabIconWindows.png
            qml/icons/rotate-ccw.svg
            qml/icons/rotate-cw.svg
            qml/icons/flip-horizontal.svg
            qml/icons/flip-vertical.svg)

    # 内置色卡定义随应用打包:
    #   macOS → bundle Resources/charts, 其他平台 → 可执行文件旁 charts/
    add_custom_command(TARGET softloaf_trichrome_app POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            ${CMAKE_CURRENT_SOURCE_DIR}/charts
            $<IF:$<PLATFORM_ID:Darwin>,$<TARGET_BUNDLE_CONTENT_DIR:softloaf_trichrome_app>/Resources/charts,$<TARGET_FILE_DIR:softloaf_trichrome_app>/charts>)

    target_link_libraries(softloaf_trichrome_app PRIVATE
        softloaf_trichrome
        softloaf_trichrome_color
        ${SOFTLOAF_LIBRAW_TARGET}
        TIFF::TIFF
        Qt6::Core
        Qt6::Gui
        Qt6::Qml
        Qt6::Quick
        Qt6::QuickControls2
        Qt6::QuickDialogs2
        Qt6::SerialPort
        Qt6::Widgets)
endif()

if(SOFTLOAF_TRICHROME_BUILD_TOOLS)
    add_executable(softloaf_trichrome_check tools/softloaf_trichrome_check.cpp)
    target_link_libraries(softloaf_trichrome_check PRIVATE softloaf_trichrome)

    if(SOFTLOAF_TRICHROME_BUILD_APP)
        add_executable(softloaf_raw_probe
            tools/softloaf_raw_probe.cpp
            src/desktop_decoder.cpp)
        target_include_directories(softloaf_raw_probe PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src)
        target_link_libraries(softloaf_raw_probe PRIVATE
            softloaf_trichrome
            ${SOFTLOAF_LIBRAW_TARGET}
            Qt6::Core)

        add_executable(softloaf_raw_provenance_matrix
            tools/softloaf_raw_provenance_matrix.cpp
            src/desktop_decoder.cpp)
        target_include_directories(softloaf_raw_provenance_matrix PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src)
        target_link_libraries(softloaf_raw_provenance_matrix PRIVATE
            softloaf_trichrome
            ${SOFTLOAF_LIBRAW_TARGET}
            Qt6::Core)
    endif()

    add_executable(softloaf_rt32_compare tools/softloaf_rt32_compare.cpp)
    target_link_libraries(softloaf_rt32_compare PRIVATE softloaf_trichrome)

    add_executable(softloaf_image_stats tools/softloaf_image_stats.cpp)
    target_link_libraries(softloaf_image_stats PRIVATE softloaf_trichrome)
endif()

if(SOFTLOAF_TRICHROME_BUILD_TESTS)
    enable_testing()
    if(SOFTLOAF_TRICHROME_BUILD_APP)
        add_executable(input_icc_test tests/input_icc_test.cpp src/input_icc.cpp)
        target_include_directories(input_icc_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
        target_link_libraries(input_icc_test PRIVATE softloaf_trichrome softloaf_trichrome_color Qt6::Core)
        add_test(NAME input_icc COMMAND input_icc_test)

        foreach(unit light_advice light_delivery light_meter lab_upgrade)
            add_executable(${unit}_test tests/${unit}_test.cpp)
            target_include_directories(${unit}_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
            target_link_libraries(${unit}_test PRIVATE Qt6::Core)
            add_test(NAME ${unit} COMMAND ${unit}_test)
        endforeach()
        target_sources(light_meter_test PRIVATE src/light_meter.cpp)
        target_link_libraries(light_meter_test PRIVATE softloaf_trichrome ${SOFTLOAF_LIBRAW_TARGET} TIFF::TIFF Qt6::Gui)
        add_executable(calibration_metadata_test
            tests/calibration_metadata_test.cpp src/ccm_calibration_controller.cpp
            src/ccm_calibration_controller.hpp src/desktop_decoder.cpp src/export_writer.cpp src/dcp_pipeline.cpp src/obs_log.cpp)
        target_include_directories(calibration_metadata_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
        target_link_libraries(calibration_metadata_test PRIVATE softloaf_trichrome
            softloaf_trichrome_color trichrome_adobe_dng ${SOFTLOAF_LIBRAW_TARGET} TIFF::TIFF Qt6::Core Qt6::Gui Qt6::Qml)
        add_test(NAME calibration_metadata COMMAND calibration_metadata_test)
        set_tests_properties(calibration_metadata PROPERTIES TIMEOUT 180)
    endif()
    add_executable(trichrome_smoke tests/trichrome_smoke.cpp)
    target_link_libraries(trichrome_smoke PRIVATE softloaf_trichrome)
    add_test(NAME trichrome_smoke COMMAND trichrome_smoke)

    if(SOFTLOAF_TRICHROME_BUILD_APP)
        add_executable(rgb_light_protocol_test
            tests/rgb_light_protocol_test.cpp
            src/rgb_light_protocol.cpp)
        target_include_directories(rgb_light_protocol_test PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src)
        target_link_libraries(rgb_light_protocol_test PRIVATE Qt6::Core)
        add_test(NAME rgb_light_protocol COMMAND rgb_light_protocol_test)

        add_executable(rgb_light_controller_test
            tests/rgb_light_controller_test.cpp
            src/rgb_light_controller.cpp
            src/rgb_light_controller.hpp
            src/rgb_light_protocol.cpp
            src/rgb_light_protocol.hpp)
        target_include_directories(rgb_light_controller_test PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src)
        target_link_libraries(rgb_light_controller_test PRIVATE
            Qt6::Core Qt6::SerialPort)
        add_test(NAME rgb_light_controller COMMAND rgb_light_controller_test)
    endif()

    if(SOFTLOAF_TRICHROME_BUILD_APP)
        add_executable(trichrome_desktop_core_test
            tests/trichrome_desktop_core_test.cpp
            src/desktop_decoder.cpp
            src/export_writer.cpp
            src/dcp_pipeline.cpp
            src/hot_folder.cpp
            src/obs_log.cpp
            src/trichrome_cache.cpp)
        target_include_directories(trichrome_desktop_core_test PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src)
        target_link_libraries(trichrome_desktop_core_test PRIVATE
            trichrome_adobe_dng
            softloaf_trichrome
            softloaf_trichrome_color
            ${SOFTLOAF_LIBRAW_TARGET}
            TIFF::TIFF
            Qt6::Core
            Qt6::Gui)
        add_test(NAME trichrome_desktop_core COMMAND trichrome_desktop_core_test)

        add_executable(export_integration_test
            tests/export_integration_test.cpp
            src/export_writer.cpp src/dcp_pipeline.cpp src/obs_log.cpp)
        target_include_directories(export_integration_test PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src)
        target_link_libraries(export_integration_test PRIVATE
            softloaf_trichrome
            softloaf_trichrome_color
            TIFF::TIFF trichrome_adobe_dng
            Qt6::Core Qt6::Gui)
        add_test(NAME export_integration COMMAND export_integration_test)
        set_tests_properties(export_integration PROPERTIES TIMEOUT 180)

        add_executable(raw_fixture_regression_test
            tests/raw_fixture_regression_test.cpp
            src/desktop_decoder.cpp)
        target_include_directories(raw_fixture_regression_test PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src)
        target_compile_definitions(raw_fixture_regression_test PRIVATE
            SOFTLOAF_TRICHROME_RAW_FIXTURE_MANIFEST="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/raw_compat_manifest.tsv")
        target_link_libraries(raw_fixture_regression_test PRIVATE
            softloaf_trichrome
            ${SOFTLOAF_LIBRAW_TARGET}
            Qt6::Core)
        add_test(NAME raw_fixture_regression COMMAND raw_fixture_regression_test)
        set_tests_properties(raw_fixture_regression PROPERTIES
            SKIP_REGULAR_EXPRESSION "SKIP raw_fixture_regression:")

        add_executable(raw_orientation_test
            tests/raw_orientation_test.cpp
            src/desktop_decoder.cpp
            src/export_writer.cpp src/dcp_pipeline.cpp src/obs_log.cpp)
        target_include_directories(raw_orientation_test PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src)
        target_link_libraries(raw_orientation_test PRIVATE
            softloaf_trichrome softloaf_trichrome_color
            ${SOFTLOAF_LIBRAW_TARGET} TIFF::TIFF Qt6::Core Qt6::Gui trichrome_adobe_dng)
        add_test(NAME raw_orientation COMMAND raw_orientation_test)
        set_tests_properties(raw_orientation PROPERTIES TIMEOUT 180)
        if(APPLE)
            foreach(mode IN ITEMS ui mac optics lightguide lightcoach lightsim)
                add_test(NAME studio_${mode}
                    COMMAND softloaf_trichrome_app --studio-verify
                        "${CMAKE_CURRENT_BINARY_DIR}/studio-tests/${mode}" ${mode}
                        "${CMAKE_CURRENT_SOURCE_DIR}")
                set_tests_properties(studio_${mode} PROPERTIES
                    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software"
                    TIMEOUT 30)
            endforeach()
            # The simulated light session has its own 45-second deadline.
            set_tests_properties(studio_lightsim studio_lightcoach PROPERTIES TIMEOUT 60)
            set_property(TEST studio_lightguide APPEND PROPERTY ENVIRONMENT "QT_SCALE_FACTOR=2")
            find_package(Python3 QUIET COMPONENTS Interpreter)
            if(Python3_Interpreter_FOUND)
                add_test(NAME studio_tri_order
                    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/studio_tri_order.py"
                            $<TARGET_FILE:softloaf_trichrome_app>)
                set_tests_properties(studio_tri_order PROPERTIES
                    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software"
                    TIMEOUT 200)
                foreach(mode IN ITEMS white mix tri hot tether resume layout compact chartview titlebar filmnav profiles alerts geometry roll
                        flat flatmix flattri flatbatch selectedbatch rejectflat rejectmix rejectwhite)
                    add_test(NAME studio_synthetic_${mode}
                        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/studio_workflow.py"
                                $<TARGET_FILE:softloaf_trichrome_app> ${mode})
                    set_tests_properties(studio_synthetic_${mode} PROPERTIES
                        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software"
                        TIMEOUT 180)
                endforeach()
                set_property(TEST studio_synthetic_compact studio_synthetic_chartview studio_synthetic_filmnav
                    APPEND PROPERTY ENVIRONMENT "QT_SCALE_FACTOR=2")
            endif()
        endif()
    endif()
    # Several test programs call their checks through assert(), even for
    # fixture creation. Release builds must run those expressions, too.
    if(APPLE)
        get_property(test_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
        foreach(target IN LISTS test_targets)
            if(target MATCHES "_test$|^trichrome_smoke$")
                target_compile_options(${target} PRIVATE -UNDEBUG)
            endif()
        endforeach()
    endif()
endif()
