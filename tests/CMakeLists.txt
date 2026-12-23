cmake_minimum_required(VERSION 3.22)

# Enable IDE organization with folders
set_property(GLOBAL PROPERTY USE_FOLDERS ON)

# See README.md for documentation on each test.
add_subdirectory("xplat_dependency")

set_target_properties(${TARGET} PROPERTIES FOLDER "Tests")
