target_sources(panel PRIVATE src/panel/participant_page.cpp)

if(BUILD_TESTING)
    add_executable(participant_page_test tests/participant_page.cpp src/panel/participant_page.cpp)
    target_include_directories(participant_page_test PRIVATE src/panel)
    target_link_libraries(participant_page_test PRIVATE Qt6::Widgets Qt6::Network Qt6::Test)
    add_test(NAME participant_page COMMAND participant_page_test -platform offscreen)
endif()
