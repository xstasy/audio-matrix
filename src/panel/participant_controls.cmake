target_sources(panel PRIVATE src/panel/participant_page.cpp)

if(BUILD_TESTING)
    add_executable(participant_page_test tests/participant_page.cpp src/panel/participant_page.cpp
                   src/panel/filter_settings.cpp)
    target_include_directories(participant_page_test PRIVATE src/panel)
    target_link_libraries(participant_page_test PRIVATE Qt6::Widgets Qt6::Network Qt6::Test
                          audio_session spatial_preview PkgConfig::SOFA cue_dialog)
    add_test(NAME participant_page COMMAND participant_page_test -platform offscreen)

    add_executable(participant_monitor_test tests/participant_monitor.cpp)
    target_include_directories(participant_monitor_test PRIVATE src/panel)
    target_link_libraries(participant_monitor_test PRIVATE audio_session)
    add_test(NAME participant_monitor COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/meter_integration.sh"
             $<TARGET_FILE:participant_monitor_test>)
    set_tests_properties(participant_monitor PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77)
endif()
