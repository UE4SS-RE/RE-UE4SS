cmake_minimum_required(VERSION 3.22)

# Enable IDE organization with folders
set_property(GLOBAL PROPERTY USE_FOLDERS ON)

if(UE4SS_LINUX_TESTS_ONLY)
    add_subdirectory("third/fmt")
    add_subdirectory("first/String")
    add_subdirectory("first/Helpers")
    add_subdirectory("first/File")
    add_subdirectory("first/DynamicOutput")
    return()
endif()

# Add third-party dependencies
add_subdirectory("third")

# Add first-party dependencies
add_subdirectory("first")
