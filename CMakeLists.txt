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
    src/panel/filter_pages.cpp
    src/panel/audio_session.cpp
    src/panel/filter_settings.cpp
    src/panel/output_devices.cpp
)
set_target_properties(panel PROPERTIES AUTOMOC ON)
target_link_libraries(panel PRIVATE Qt6::Widgets Qt6::Network PkgConfig::PULSE PkgConfig::SOFA)

if(VOICE_FOUND)
    add_library(voice MODULE src/voice/voice_plugin.cpp)
    set_target_properties(voice PROPERTIES PREFIX "")
    target_link_libraries(voice PRIVATE PkgConfig::VOICE)
endif()
