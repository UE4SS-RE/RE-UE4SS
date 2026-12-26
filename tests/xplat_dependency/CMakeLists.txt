cmake_minimum_required(VERSION 3.22)

set(TARGET test_xplat_dependency)
project(${TARGET})

add_executable(${TARGET} "src/main.cpp" "src/StringConversion.cpp" "src/SysError.cpp" "src/HelpersPlatform.cpp" "src/FileErrors.cpp")

target_compile_features(${TARGET} PUBLIC cxx_std_23)

target_include_directories(${TARGET} PUBLIC "include")

# First party static build -> START
target_compile_definitions(${TARGET} PRIVATE
        RC_HELPERS_BUILD_STATIC
        RC_ASM_HELPER_BUILD_STATIC
        RC_PDB_HELPER_BUILD_STATIC
        RC_FILE_BUILD_STATIC
        RC_DYNAMIC_OUTPUT_BUILD_STATIC
        RC_SINGLE_PASS_SIG_SCANNER_BUILD_STATIC
        RC_SINGLE_PASS_SIG_SCANNER_STATIC
        RC_UNREAL_BUILD_STATIC
        RC_INPUT_BUILD_STATIC
        RC_LUA_MADE_SIMPLE_BUILD_STATIC
        RC_FUNCTION_TIMER_BUILD_STATIC
        RC_PARSER_BASE_BUILD_STATIC
        RC_INI_PARSER_BUILD_STATIC
        RC_JSON_BUILD_STATIC
        RC_JSON_PARSER_BUILD_STATIC
        RC_LUA_WRAPPER_GENERATOR_BUILD_STATIC
)
# First party static build -> END

target_link_libraries(${TARGET} PUBLIC Helpers File DynamicOutput)
