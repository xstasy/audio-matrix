cmake_minimum_required(VERSION 3.16)
project(AudioMatrix LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets Network)
find_package(PkgConfig REQUIRED)
pkg_check_modules(SOFA REQUIRED IMPORTED_TARGET libmysofa)
pkg_check_modules(PULSE REQUIRED IMPORTED_TARGET libpulse)
pkg_check_modules(VOICE IMPORTED_TARGET lv2 rnnoise)

add_executable(panel
    src/panel/main.cpp
    src/panel/mixer_widget.cpp
    src/panel/channel_strip.cpp
    src/panel/filter_pages.cpp
    src/panel/audio_session.cpp
    src/panel/filter_settings.cpp
    src/panel/output_devices.cpp
)
set_target_properties(panel PROPERTIES AUTOMOC ON)
target_link_libraries(panel PRIVATE Qt6::Widgets Qt6::Network PkgConfig::PULSE PkgConfig::SOFA)

# Keep the build directly launchable. The Python helpers resolve their own
# real paths to locate the live matrix.conf, so link them instead of copying.
foreach(helper routing outputs.py)
    if(NOT EXISTS "${CMAKE_CURRENT_BINARY_DIR}/${helper}")
        file(CREATE_LINK "${CMAKE_CURRENT_SOURCE_DIR}/${helper}"
                         "${CMAKE_CURRENT_BINARY_DIR}/${helper}" SYMBOLIC)
    endif()
endforeach()

if(VOICE_FOUND)
    add_library(voice MODULE src/voice/voice_plugin.cpp)
    set_target_properties(voice PROPERTIES PREFIX "")
    target_link_libraries(voice PRIVATE PkgConfig::VOICE)
endif()

option(BUILD_TESTING "Build panel tests" OFF)
if(BUILD_TESTING)
    enable_testing()
    find_package(Qt6 REQUIRED COMPONENTS Test)
    add_executable(channel_strip_test tests/channel_strip.cpp src/panel/channel_strip.cpp)
    set_target_properties(channel_strip_test PROPERTIES AUTOMOC ON)
    target_include_directories(channel_strip_test PRIVATE src/panel)
    target_link_libraries(channel_strip_test PRIVATE Qt6::Widgets Qt6::Test PkgConfig::PULSE)
    add_test(NAME channel_strip COMMAND channel_strip_test)
    add_executable(crossfader_test
        tests/crossfader.cpp
        src/panel/mixer_widget.cpp
        src/panel/channel_strip.cpp
        src/panel/audio_session.cpp
        src/panel/filter_settings.cpp
        src/panel/output_devices.cpp
    )
    set_target_properties(crossfader_test PROPERTIES AUTOMOC ON)
    target_include_directories(crossfader_test PRIVATE src/panel)
    target_link_libraries(crossfader_test PRIVATE Qt6::Widgets Qt6::Test PkgConfig::PULSE)
    add_test(NAME crossfader COMMAND crossfader_test)
    add_executable(equalizer_test tests/equalizer.cpp src/panel/filter_settings.cpp)
    set_target_properties(equalizer_test PROPERTIES AUTOMOC ON)
    target_include_directories(equalizer_test PRIVATE src/panel)
    target_link_libraries(equalizer_test PRIVATE Qt6::Widgets Qt6::Test PkgConfig::SOFA)
    add_test(NAME equalizer COMMAND equalizer_test)
    set_tests_properties(channel_strip crossfader equalizer PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 15)
endif()

# KDE Wayland can composite the peak highlights above SDR white. Keep the
# regular QWidget renderer available without any of the optional dependencies.
option(MATRIX_HDR "Enable HDR mixer lights on KDE Wayland" ON)
if(MATRIX_HDR AND Qt6_VERSION VERSION_GREATER_EQUAL 6.10 AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(Qt6GuiPrivate QUIET)
    find_package(KF6Screen QUIET)
    pkg_check_modules(WAYLAND QUIET IMPORTED_TARGET wayland-client)
    pkg_get_variable(PROTOCOLS wayland-protocols pkgdatadir)
    find_program(WAYLAND_SCANNER wayland-scanner)
    if(TARGET KF6::Screen AND TARGET Qt6::GuiPrivate AND WAYLAND_FOUND AND WAYLAND_SCANNER
       AND EXISTS "${PROTOCOLS}/staging/color-management/color-management-v1.xml"
       AND EXISTS "${PROTOCOLS}/staging/single-pixel-buffer/single-pixel-buffer-v1.xml"
       AND QT_FEATURE_wayland)
        enable_language(C)
        foreach(protocol staging/color-management/color-management-v1
                         staging/single-pixel-buffer/single-pixel-buffer-v1 stable/viewporter/viewporter)
            get_filename_component(name ${protocol} NAME)
            set(xml "${PROTOCOLS}/${protocol}.xml")
            add_custom_command(OUTPUT ${name}.h ${name}.c
                COMMAND ${WAYLAND_SCANNER} client-header ${xml} ${name}.h
                COMMAND ${WAYLAND_SCANNER} private-code ${xml} ${name}.c
                DEPENDS ${xml} VERBATIM)
            target_sources(panel PRIVATE ${name}.h ${name}.c)
        endforeach()
        target_compile_definitions(panel PRIVATE MATRIX_HDR)
        target_compile_features(panel PRIVATE cxx_std_20)
        target_sources(panel PRIVATE src/panel/hdr_peaks.cpp)
        target_include_directories(panel PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
        target_link_libraries(panel PRIVATE Qt6::GuiPrivate KF6::Screen PkgConfig::WAYLAND)
    endif()
endif()
