find_package(X11 REQUIRED)
find_package(Threads REQUIRED)
pkg_check_modules(LILV REQUIRED IMPORTED_TARGET lilv-0)
add_library(participant_dsp STATIC
    src/voice/participant_dsp.cpp
    src/voice/participant_deep.cpp
    src/voice/effect_host.cpp
    src/voice/effect_catalog.cpp)
set_target_properties(participant_dsp PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(participant_dsp PUBLIC src/voice)
target_link_libraries(participant_dsp PUBLIC Qt6::Core PkgConfig::LILV PkgConfig::VOICE
    Threads::Threads ${CMAKE_DL_LIBS} vocal_cues)
add_executable(audio-matrix-effects src/voice/effect_tool.cpp)
target_link_libraries(audio-matrix-effects PRIVATE participant_dsp X11::X11)
add_dependencies(panel audio-matrix-effects)

if(BUILD_TESTING)
    set(fixture_dir "${CMAKE_CURRENT_BINARY_DIR}/participant-test-plugins/fixture.lv2")
    add_library(participant_effect MODULE tests/participant_effect.cpp)
    target_include_directories(participant_effect PRIVATE src/voice)
    target_link_libraries(participant_effect PRIVATE PkgConfig::VOICE)
    set_target_properties(participant_effect PROPERTIES PREFIX "" OUTPUT_NAME "fixture"
        LIBRARY_OUTPUT_DIRECTORY "${fixture_dir}")
    configure_file(tests/participant_effect.ttl "${fixture_dir}/manifest.ttl" COPYONLY)
    add_library(participant_deep MODULE tests/participant_deep.cpp)
    target_include_directories(participant_deep PRIVATE src/voice)
    add_executable(participant_dsp_test tests/participant_dsp.cpp)
    target_link_libraries(participant_dsp_test PRIVATE participant_dsp)
    add_dependencies(participant_dsp_test participant_effect participant_deep audio-matrix-effects)
    add_test(NAME participant_dsp COMMAND participant_dsp_test "${fixture_dir}" $<TARGET_FILE:audio-matrix-effects>
             $<TARGET_FILE:participant_deep>)
endif()
