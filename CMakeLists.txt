cmake_minimum_required(VERSION 3.16)
project(AudioMatrix LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets Network DBus Concurrent)
find_package(ALSA REQUIRED)
find_package(OpenSSL REQUIRED COMPONENTS Crypto)
find_package(PkgConfig REQUIRED)
pkg_check_modules(SOFA REQUIRED IMPORTED_TARGET libmysofa)
pkg_check_modules(PIPEWIRE REQUIRED IMPORTED_TARGET libpipewire-0.3)
pkg_check_modules(PULSE REQUIRED IMPORTED_TARGET libpulse)
pkg_check_modules(XKB REQUIRED IMPORTED_TARGET xkbcommon)
pkg_check_modules(GIO REQUIRED IMPORTED_TARGET gio-2.0)
pkg_check_modules(EBUR REQUIRED IMPORTED_TARGET libebur128)
pkg_check_modules(FFTW REQUIRED IMPORTED_TARGET fftw3f)
pkg_check_modules(VOICE IMPORTED_TARGET lv2 rnnoise)

add_library(spatial_preview OBJECT src/panel/spatial_preview.cpp src/panel/output_devices.cpp)
target_link_libraries(spatial_preview PUBLIC Qt6::Core PkgConfig::PULSE)
# Use the same dry, spoken center reference on both sides of the scene comparison.
find_file(MATRIX_CENTER_SAMPLE Front_Center.wav PATH_SUFFIXES share/sounds/alsa)
find_program(FFMPEG ffmpeg)
if(NOT MATRIX_CENTER_SAMPLE OR NOT FFMPEG)
    message(FATAL_ERROR "The spatial listening test needs alsa-utils' Front_Center.wav and ffmpeg")
endif()
set(voice_pcm "${CMAKE_CURRENT_BINARY_DIR}/voice.pcm")
add_custom_command(OUTPUT "${voice_pcm}"
    COMMAND "${FFMPEG}" -nostdin -loglevel error -y -i "${MATRIX_CENTER_SAMPLE}"
            -af volume=5.5dB -t 2.5 -ar 48000 -ac 1 -f s16le "${voice_pcm}"
    DEPENDS "${MATRIX_CENTER_SAMPLE}" VERBATIM)
set_source_files_properties("${voice_pcm}" PROPERTIES QT_RESOURCE_ALIAS "voice.pcm")
qt_add_resources(spatial_preview spatial_audio PREFIX "/spatial" FILES "${voice_pcm}")

set(CONTROL_SOURCES src/panel/controls.cpp src/panel/control_shortcuts.cpp src/panel/control_devices.cpp)
set(CONTROL_LIBS Qt6::Network Qt6::DBus ALSA::ALSA PkgConfig::GIO PkgConfig::XKB)
set(METER_LIBS Qt6::Core PkgConfig::PULSE PkgConfig::EBUR PkgConfig::PIPEWIRE)

add_library(audio_session OBJECT src/panel/audio_session.cpp src/panel/mixer_spectrum.cpp
    src/panel/visual_audio.cpp src/panel/voice_links.cpp)
set_target_properties(audio_session PROPERTIES AUTOMOC ON)
target_link_libraries(audio_session PUBLIC Qt6::Core PkgConfig::PULSE PkgConfig::PIPEWIRE PkgConfig::FFTW)

add_library(music_cues STATIC src/panel/music_cues.cpp)
target_link_libraries(music_cues PUBLIC Qt6::Core PkgConfig::FFTW)
qt_add_resources(music_cues music_model PREFIX "/music" BASE src/panel FILES src/panel/music_cues.f32)

add_custom_target(matrix_version
    COMMAND "${CMAKE_COMMAND}" "-DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/matrix_version.h"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/tools/stamp_version.cmake"
    BYPRODUCTS "${CMAKE_CURRENT_BINARY_DIR}/matrix_version.h" VERBATIM)
add_library(matrix_updates STATIC src/panel/build_info.cpp src/panel/updates.cpp
    src/panel/update_settings.cpp src/panel/update_package.cpp src/panel/update_install.cpp)
set_target_properties(matrix_updates PROPERTIES AUTOMOC ON)
add_dependencies(matrix_updates matrix_version)
target_include_directories(matrix_updates PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(matrix_updates PUBLIC Qt6::Network Qt6::Widgets PRIVATE OpenSSL::Crypto)

add_executable(panel
    src/panel/visual_server.cpp
    ${CONTROL_SOURCES}
    src/panel/meters.cpp
    src/panel/meter_engine.cpp
    src/panel/main.cpp
    src/panel/visualizer.cpp
    src/panel/headset_monitor.cpp
    src/panel/routing_page.cpp
    src/panel/stream_effect.cpp
    src/panel/layout_editor.cpp
    src/panel/nodes_graph.cpp
    src/panel/nodes_canvas.cpp
    src/panel/nodes_paint.cpp
    src/panel/nodes_summary.cpp
    src/panel/nodes_view.cpp
    src/panel/nodes_page.cpp
    src/panel/mixer_widget.cpp
    src/panel/channel_strip.cpp
    src/panel/filter_pages.cpp
    src/panel/microphone_page.cpp
    src/panel/filter_settings.cpp
)
set_target_properties(panel PROPERTIES AUTOMOC ON)
target_link_libraries(panel PRIVATE matrix_updates music_cues Qt6::Widgets ${CONTROL_LIBS} ${METER_LIBS} audio_session spatial_preview PkgConfig::SOFA)
qt_add_resources(panel application_icon PREFIX "/" BASE tools/appimage FILES tools/appimage/audio-matrix.svg)

add_library(audio_matrix_routing OBJECT
    src/helpers/common.cpp
    src/helpers/devices.cpp
    src/helpers/defaults.cpp
    src/helpers/format_graph.cpp
    src/helpers/formats.cpp
    src/helpers/rate_node.cpp
    src/helpers/nodes.cpp
    src/helpers/nodes_engine.cpp
)
target_include_directories(audio_matrix_routing PUBLIC src/helpers)
target_link_libraries(audio_matrix_routing PUBLIC Qt6::Core PkgConfig::PIPEWIRE)

add_executable(audio-matrix-helper
    src/helpers/main.cpp
    src/helpers/headset.cpp
    src/helpers/maxwell_activity.cpp
    src/helpers/arctis.cpp
    src/helpers/discord_a2.cpp
    src/helpers/a1_recovery.cpp
    src/helpers/recovery.cpp
    src/helpers/service_graph.cpp
    src/helpers/live_graph.cpp
    src/helpers/mic_insert.cpp
    src/helpers/setup.cpp
    src/helpers/desktop.cpp
)
set_target_properties(audio-matrix-helper PROPERTIES AUTOMOC ON)
target_link_libraries(audio-matrix-helper PRIVATE audio_matrix_routing Qt6::Network Qt6::DBus)
qt_add_resources(audio-matrix-helper discord_a2 PREFIX "/" FILES
    routing/audio-matrix-discord.service
    routing/90-discord-a2.conf
    routing/discord-a2.lua
)
add_dependencies(panel audio-matrix-helper)

# The source build's helper resolves this link to the writable configuration.
if(NOT EXISTS "${CMAKE_CURRENT_BINARY_DIR}/matrix.conf")
    file(CREATE_LINK "${CMAKE_CURRENT_SOURCE_DIR}/matrix.conf"
                     "${CMAKE_CURRENT_BINARY_DIR}/matrix.conf" SYMBOLIC)
endif()

if(VOICE_FOUND)
    add_library(voice MODULE src/voice/voice_plugin.cpp)
    add_dependencies(panel voice)
    set_target_properties(voice PROPERTIES PREFIX "")
    target_link_libraries(voice PRIVATE PkgConfig::VOICE ${CMAKE_DL_LIBS})
endif()

option(BUILD_TESTING "Build Audio Matrix tests" OFF)
include(src/voice/vocal_cues.cmake)
if(BUILD_TESTING)
    enable_testing()
    add_test(NAME sign_update COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/sign_update.sh"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/sign_update.sh")
    find_package(Git QUIET)
    if(Git_FOUND)
        add_test(NAME prepare_release COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/prepare_release.sh"
            "${CMAKE_CURRENT_SOURCE_DIR}")
    endif()
    find_package(Qt6 REQUIRED COMPONENTS Test)
    add_executable(update_transfer_test tests/update_transfer.cpp)
    target_include_directories(update_transfer_test PRIVATE src/panel)
    target_link_libraries(update_transfer_test PRIVATE matrix_updates)
    add_test(NAME update_transfer COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/update_transfer.py"
        $<TARGET_FILE:update_transfer_test>)
    set_tests_properties(update_transfer PROPERTIES TIMEOUT 90 SKIP_RETURN_CODE 77)
    add_executable(updates_test tests/updates.cpp)
    set_target_properties(updates_test PROPERTIES AUTOMOC ON)
    target_include_directories(updates_test PRIVATE src/panel)
    target_link_libraries(updates_test PRIVATE matrix_updates Qt6::Test)
    add_test(NAME updates COMMAND updates_test)
    set_tests_properties(updates PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 20)
    add_executable(arctis_test tests/arctis.cpp src/helpers/arctis.cpp)
    target_include_directories(arctis_test PRIVATE src/helpers)
    target_link_libraries(arctis_test PRIVATE Qt6::Core)
    add_test(NAME arctis COMMAND arctis_test)
    add_executable(maxwell_activity_test tests/maxwell_activity.cpp src/helpers/maxwell_activity.cpp)
    set_target_properties(maxwell_activity_test PROPERTIES AUTOMOC ON)
    target_include_directories(maxwell_activity_test PRIVATE src/helpers)
    target_link_libraries(maxwell_activity_test PRIVATE Qt6::Test)
    add_test(NAME maxwell_activity COMMAND maxwell_activity_test)
    add_executable(headset_test tests/headset.cpp src/panel/headset_monitor.cpp)
    set_target_properties(headset_test PROPERTIES AUTOMOC ON)
    target_include_directories(headset_test PRIVATE src/panel)
    target_link_libraries(headset_test PRIVATE Qt6::Widgets Qt6::Test)
    qt_add_resources(headset_test tray_test_icon PREFIX "/" BASE tools/appimage FILES tools/appimage/audio-matrix.svg)
    add_test(NAME headset COMMAND headset_test)
    set_tests_properties(headset PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 20)
    add_executable(application_rules_test tests/application_rules.cpp)
    target_include_directories(application_rules_test PRIVATE src/panel)
    target_link_libraries(application_rules_test PRIVATE Qt6::Core PkgConfig::PULSE)
    add_test(NAME application_rules COMMAND application_rules_test)
    add_test(NAME discord_a2 COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/discord_a2.sh")
    set_tests_properties(discord_a2 PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77)
    add_test(NAME fluxer_a2 COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/fluxer_a2.sh")
    set_tests_properties(fluxer_a2 PROPERTIES TIMEOUT 40 SKIP_RETURN_CODE 77)
    add_test(NAME discord_recovery COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/discord_recovery.sh"
        $<TARGET_FILE:audio-matrix-helper>)
    set_tests_properties(discord_recovery PROPERTIES TIMEOUT 45 SKIP_RETURN_CODE 77)
    add_executable(a1_recovery_test tests/a1_recovery.cpp src/helpers/a1_recovery.cpp)
    set_target_properties(a1_recovery_test PROPERTIES AUTOMOC ON)
    target_link_libraries(a1_recovery_test PRIVATE audio_matrix_routing Qt6::Test)
    add_test(NAME a1_recovery COMMAND a1_recovery_test)
    set_tests_properties(a1_recovery PROPERTIES TIMEOUT 30)
    foreach(test routing_rules routing_controls patchbay_integration)
        add_executable(${test}_test tests/${test}.cpp)
        set_target_properties(${test}_test PROPERTIES AUTOMOC ON)
        target_link_libraries(${test}_test PRIVATE Qt6::Core Qt6::Test)
        add_dependencies(${test}_test audio-matrix-helper)
        add_test(NAME ${test} COMMAND ${test}_test)
        set_tests_properties(${test} PROPERTIES
            ENVIRONMENT "AUDIO_MATRIX_NATIVE_HELPER=$<TARGET_FILE:audio-matrix-helper>"
            TIMEOUT 45)
    endforeach()
    target_link_libraries(routing_rules_test PRIVATE audio_matrix_routing)
    add_executable(playback_formats_test tests/playback_formats.cpp)
    target_link_libraries(playback_formats_test PRIVATE audio_matrix_routing)
    add_test(NAME playback_formats COMMAND playback_formats_test)

    add_executable(nodes_test tests/nodes.cpp src/panel/nodes_graph.cpp
        src/panel/nodes_canvas.cpp src/panel/nodes_paint.cpp src/panel/nodes_summary.cpp
        src/panel/nodes_view.cpp)
    set_target_properties(nodes_test PROPERTIES AUTOMOC ON)
    target_include_directories(nodes_test PRIVATE src/panel)
    target_link_libraries(nodes_test PRIVATE Qt6::Widgets Qt6::Test audio_session)
    add_test(NAME nodes COMMAND nodes_test)
    set_tests_properties(nodes PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 15)
    add_executable(channel_strip_test tests/channel_strip.cpp src/panel/channel_strip.cpp)
    set_target_properties(channel_strip_test PROPERTIES AUTOMOC ON)
    target_include_directories(channel_strip_test PRIVATE src/panel)
    target_link_libraries(channel_strip_test PRIVATE Qt6::Widgets Qt6::Test PkgConfig::PULSE)
    add_test(NAME channel_strip COMMAND channel_strip_test)
    add_executable(peaks_test tests/peaks.cpp)
    target_link_libraries(peaks_test PRIVATE PkgConfig::PULSE)
    add_test(NAME peaks COMMAND peaks_test)
    add_executable(mixer_spectrum_test tests/mixer_spectrum.cpp)
    target_include_directories(mixer_spectrum_test PRIVATE src/panel)
    target_link_libraries(mixer_spectrum_test PRIVATE audio_session)
    add_test(NAME mixer_spectrum COMMAND mixer_spectrum_test)
    add_executable(visual_server_test tests/visual_server.cpp src/panel/visual_server.cpp)
    target_include_directories(visual_server_test PRIVATE src/panel)
    target_link_libraries(visual_server_test PRIVATE music_cues audio_session Qt6::Network Qt6::Test)
    add_test(NAME visual_server COMMAND visual_server_test)
    add_executable(visual_audio_test tests/visual_audio.cpp)
    target_include_directories(visual_audio_test PRIVATE src/panel)
    target_link_libraries(visual_audio_test PRIVATE audio_session)
    add_test(NAME visual_audio COMMAND visual_audio_test)
    add_executable(visual_audio_integration_test tests/visual_audio_integration.cpp)
    target_include_directories(visual_audio_integration_test PRIVATE src/panel)
    target_link_libraries(visual_audio_integration_test PRIVATE audio_session)
    add_test(NAME visual_audio_integration COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/meter_integration.sh"
        $<TARGET_FILE:visual_audio_integration_test>)
    set_tests_properties(visual_audio_integration PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77)
    add_executable(meter_performance_test tests/meter_performance.cpp)
    set_target_properties(meter_performance_test PROPERTIES AUTOMOC ON)
    target_include_directories(meter_performance_test PRIVATE src/panel)
    target_link_libraries(meter_performance_test PRIVATE Qt6::Widgets Qt6::Test)
    add_test(NAME meter_performance COMMAND meter_performance_test)
    set_tests_properties(meter_performance PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 15)
    find_program(NODE node)
    if(NODE)
        add_test(NAME opendeck COMMAND "${NODE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/opendeck.mjs")
    endif()
    find_package(Python3 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME streamcontroller COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/streamcontroller.py")
    endif()
    add_executable(controls_test tests/controls.cpp ${CONTROL_SOURCES})
    set_target_properties(controls_test PROPERTIES AUTOMOC ON)
    target_include_directories(controls_test PRIVATE src/panel)
    target_link_libraries(controls_test PRIVATE Qt6::Widgets Qt6::Test ${CONTROL_LIBS})
    add_test(NAME controls COMMAND controls_test)
    set_tests_properties(controls PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 20)
    add_test(NAME plasma_shortcuts COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/plasma_shortcuts.sh"
             $<TARGET_FILE:panel> "${CMAKE_CURRENT_SOURCE_DIR}/matrix.conf")
    set_tests_properties(plasma_shortcuts PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 35)
    add_executable(meters_test tests/meters.cpp src/panel/meter_engine.cpp)
    target_include_directories(meters_test PRIVATE src/panel)
    target_link_libraries(meters_test PRIVATE ${METER_LIBS})
    add_test(NAME meters COMMAND meters_test)
    add_executable(meter_integration_test tests/meter_integration.cpp src/panel/meter_engine.cpp)
    target_include_directories(meter_integration_test PRIVATE src/panel)
    target_link_libraries(meter_integration_test PRIVATE ${METER_LIBS})
    add_test(NAME meter_integration COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/meter_integration.sh"
        $<TARGET_FILE:meter_integration_test>)
    set_tests_properties(meter_integration PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77)
    add_executable(mixer_spectrum_integration_test tests/mixer_spectrum_integration.cpp)
    target_include_directories(mixer_spectrum_integration_test PRIVATE src/panel)
    target_link_libraries(mixer_spectrum_integration_test PRIVATE audio_session)
    add_test(NAME mixer_spectrum_integration COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/meter_integration.sh"
        $<TARGET_FILE:mixer_spectrum_integration_test>)
    set_tests_properties(mixer_spectrum_integration PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77)
    add_executable(crossfader_test
        ${CONTROL_SOURCES}
        tests/crossfader.cpp
        src/panel/headset_monitor.cpp
        src/panel/layout_editor.cpp
        src/panel/mixer_widget.cpp
        src/panel/channel_strip.cpp
        src/panel/filter_settings.cpp
        src/panel/output_devices.cpp
    )
    set_target_properties(crossfader_test PROPERTIES AUTOMOC ON)
    target_include_directories(crossfader_test PRIVATE src/panel)
    target_link_libraries(crossfader_test PRIVATE matrix_updates Qt6::Widgets Qt6::Test audio_session ${CONTROL_LIBS})
    add_test(NAME crossfader COMMAND crossfader_test)
    add_executable(equalizer_test tests/equalizer.cpp src/panel/filter_settings.cpp
        src/panel/microphone_page.cpp)
    set_target_properties(equalizer_test PROPERTIES AUTOMOC ON)
    target_include_directories(equalizer_test PRIVATE src/panel)
    target_link_libraries(equalizer_test PRIVATE cue_dialog)
    target_link_libraries(equalizer_test PRIVATE Qt6::Widgets Qt6::Test Qt6::Network audio_session spatial_preview PkgConfig::SOFA)
    add_test(NAME equalizer COMMAND equalizer_test)
    set_tests_properties(channel_strip crossfader equalizer PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 15)
    foreach(test spatial spatial_controls spatial_preview)
        add_executable(${test}_test tests/${test}.cpp src/panel/filter_settings.cpp)
        set_target_properties(${test}_test PROPERTIES AUTOMOC ON)
        target_include_directories(${test}_test PRIVATE src/panel)
        target_link_libraries(${test}_test PRIVATE Qt6::Widgets Qt6::Test spatial_preview PkgConfig::SOFA)
        add_test(NAME ${test} COMMAND ${test}_test)
        set_tests_properties(${test} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30)
    endforeach()
    if(TARGET voice)
        add_dependencies(visual_audio_integration_test voice spatial_preview)
        add_test(NAME visual_audio_mic COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/muted_speech.sh"
            $<TARGET_FILE:visual_audio_integration_test> $<TARGET_FILE:voice> "${voice_pcm}")
        set_tests_properties(visual_audio_mic PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77)
        add_executable(muted_speech_test tests/muted_speech.cpp)
        set_target_properties(muted_speech_test PROPERTIES AUTOMOC ON)
        target_include_directories(muted_speech_test PRIVATE src/panel)
        target_link_libraries(muted_speech_test PRIVATE audio_session)
        add_dependencies(muted_speech_test voice spatial_preview)
        add_test(NAME muted_speech COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/muted_speech.sh"
            $<TARGET_FILE:muted_speech_test> $<TARGET_FILE:voice> "${voice_pcm}")
        set_tests_properties(muted_speech PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77)
        add_test(NAME headset_mic COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/muted_speech.sh"
            $<TARGET_FILE:panel> $<TARGET_FILE:voice> "${voice_pcm}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/headset_mic.sh")
        set_tests_properties(headset_mic PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77)
        add_executable(stream_effect_test tests/stream_effect.cpp src/panel/stream_effect.cpp)
        target_include_directories(stream_effect_test PRIVATE src/panel)
        target_link_libraries(stream_effect_test PRIVATE Qt6::Core PkgConfig::PIPEWIRE)
        add_dependencies(stream_effect_test voice)
        add_test(NAME stream_effect COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/stream_effect.sh" $<TARGET_FILE:stream_effect_test>)
        set_tests_properties(stream_effect PROPERTIES TIMEOUT 40 SKIP_RETURN_CODE 77)
        add_test(NAME panel_background COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/panel_background.sh" $<TARGET_FILE:panel>)
        set_tests_properties(panel_background PROPERTIES TIMEOUT 45 SKIP_RETURN_CODE 77)
        add_test(NAME live_graph COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/live_graph.sh"
            $<TARGET_FILE:audio-matrix-helper> $<TARGET_FILE:voice>)
        set_tests_properties(live_graph PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77)
        add_executable(mic_output_level_test tests/mic_output_level.cpp)
        target_link_libraries(mic_output_level_test PRIVATE PkgConfig::PIPEWIRE)
        add_test(NAME mic_insert COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/live_graph.sh"
            $<TARGET_FILE:audio-matrix-helper> $<TARGET_FILE:voice> mic-insert $<TARGET_FILE:mic_output_level_test>)
        set_tests_properties(mic_insert PROPERTIES TIMEOUT 35 SKIP_RETURN_CODE 77)
        add_dependencies(patchbay_integration_test voice)
        add_executable(voice_test tests/voice.cpp)
        target_link_libraries(voice_test PRIVATE Qt6::Core PkgConfig::VOICE)
        add_dependencies(voice_test voice spatial_preview)
        add_test(NAME voice COMMAND voice_test $<TARGET_FILE:voice> "${voice_pcm}")
        add_executable(spatial_lv2_test tests/spatial_lv2.cpp)
        target_include_directories(spatial_lv2_test PRIVATE src/panel)
        target_link_libraries(spatial_lv2_test PRIVATE Qt6::Core PkgConfig::SOFA PkgConfig::VOICE)
        add_dependencies(spatial_lv2_test voice)
        add_test(NAME spatial_lv2 COMMAND spatial_lv2_test $<TARGET_FILE:voice>)
    endif()
endif()

add_subdirectory(src/panel/visuals)
add_library(visual_media OBJECT src/panel/mpris.cpp src/panel/visual_players.cpp src/panel/visual_dpad.cpp
    src/panel/visual_art.cpp src/panel/visual_track.cpp src/panel/visual_monitors.cpp)
set_target_properties(visual_media PROPERTIES AUTOMOC ON)
target_include_directories(visual_media PUBLIC src/panel)
target_link_libraries(visual_media PUBLIC Qt6::Widgets Qt6::DBus Qt6::Network Qt6::Concurrent audio_session)
pkg_check_modules(WAYLAND QUIET IMPORTED_TARGET wayland-client)
if(WAYLAND_FOUND AND WAYLAND_VERSION VERSION_GREATER_EQUAL 1.20)
    target_compile_definitions(visual_media PRIVATE MATRIX_WAYLAND_OUTPUTS)
    target_link_libraries(visual_media PRIVATE PkgConfig::WAYLAND)
endif()
target_link_libraries(panel PRIVATE visual_engine visual_media)
if(BUILD_TESTING)
    foreach(test mpris visual_players visual_art visual_players_integration visual_dpad)
        add_executable(${test}_test tests/${test}.cpp)
        set_target_properties(${test}_test PROPERTIES AUTOMOC ON)
        target_link_libraries(${test}_test PRIVATE visual_media audio_session Qt6::Test)
    endforeach()
    add_test(NAME mpris COMMAND dbus-run-session -- $<TARGET_FILE:mpris_test>)
    add_test(NAME visual_players COMMAND visual_players_test)
    add_test(NAME visual_dpad COMMAND visual_dpad_test)
    add_test(NAME visual_players_integration COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/meter_integration.sh"
        $<TARGET_FILE:visual_players_integration_test>)
    set_tests_properties(visual_players_integration PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77)
    add_test(NAME visual_art COMMAND visual_art_test)
    add_executable(visualizer_test tests/visualizer.cpp src/panel/visualizer.cpp)
    target_link_libraries(visualizer_test PRIVATE visual_engine visual_media audio_session Qt6::Test)
    add_test(NAME visual_windows COMMAND visualizer_test)
    set_tests_properties(visual_windows PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 45)
endif()

# KDE Wayland can composite the peak highlights above SDR white. Keep the
# regular QWidget renderer available without any of the optional dependencies.
option(MATRIX_HDR "Enable HDR mixer lights on KDE Wayland" ON)
if(MATRIX_HDR AND Qt6_VERSION VERSION_GREATER_EQUAL 6.10 AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(Qt6GuiPrivate QUIET)
    find_package(KF6Screen QUIET)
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

include(src/voice/participant_effects.cmake)
pkg_check_modules(SPEEXDSP REQUIRED IMPORTED_TARGET speexdsp)
add_library(chat_host STATIC src/helpers/chat_host.cpp)
target_link_libraries(chat_host PUBLIC participant_dsp PRIVATE PkgConfig::SPEEXDSP)
target_link_libraries(audio-matrix-helper PRIVATE chat_host)
add_library(participant-filter MODULE src/voice/participant_filter.cpp)
set_target_properties(participant-filter PROPERTIES PREFIX "")
add_executable(audio-matrix-participant src/helpers/participant_service.cpp)
target_link_libraries(audio-matrix-participant PRIVATE participant_dsp Qt6::Core Qt6::Network PkgConfig::PIPEWIRE)
add_dependencies(audio-matrix-participant participant-filter)
add_dependencies(panel audio-matrix-participant)
include(src/panel/participant_controls.cmake)
if(BUILD_TESTING AND TARGET voice)
    add_executable(chat_effects_test tests/chat_effects.cpp src/panel/filter_settings.cpp)
    target_link_libraries(chat_effects_test PRIVATE chat_host cue_dialog Qt6::Test Qt6::Widgets)
    add_dependencies(chat_effects_test audio-matrix-participant participant_deep voice)
    add_test(NAME chat_effects COMMAND chat_effects_test $<TARGET_FILE:voice> $<TARGET_FILE:participant_deep>)
    set_tests_properties(chat_effects PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 20)
endif()
if(BUILD_TESTING)
    add_test(NAME participant_service COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/tests/participant_service.sh
             $<TARGET_FILE:audio-matrix-participant>)
    set_tests_properties(participant_service PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
endif()
