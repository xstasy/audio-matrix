# Re-evaluate on each build, including after a commit with no CMake changes.
execute_process(COMMAND git describe --tags --always --dirty
    WORKING_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}/.."
    OUTPUT_VARIABLE version OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(NOT version MATCHES "^[0-9A-Za-z.+_-]+$")
    set(version "development")
endif()
set(header "#define MATRIX_SOURCE_VERSION \"${version}\"\n")
if(EXISTS "${OUTPUT}")
    file(READ "${OUTPUT}" previous)
endif()
if(NOT header STREQUAL previous)
    file(WRITE "${OUTPUT}" "${header}")
endif()
