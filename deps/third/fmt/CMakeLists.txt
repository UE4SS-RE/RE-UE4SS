include(FetchContent)

set(FETCHCONTENT_QUIET OFF)

# Set fmt options
set(FMT_HEADER_ONLY OFF CACHE BOOL "Build fmt as a compiled library, not header-only")

FetchContent_Declare(
    fmt
    GIT_REPOSITORY https://github.com/fmtlib/fmt.git
    GIT_TAG 11.2.0
    GIT_SHALLOW TRUE
    GIT_PROGRESS ON
    PATCH_COMMAND ${CMAKE_COMMAND}
        -DPATCH_SCRIPT_DIR=${CMAKE_CURRENT_SOURCE_DIR}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/patch_fmt.cmake
)
FetchContent_MakeAvailable(fmt)

# Uses suppress_third_party_warnings() from cmake/modules/ThirdPartyWarnings.cmake
suppress_third_party_warnings(fmt)