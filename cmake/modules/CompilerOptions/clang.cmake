# We only want -gcodeview on Windows to generate .PDB files.
# On Linux, this is not relevant, but may cause problems so let's omit this option.
# UObject compares 'this' to nullptr, which MSVC keeps but Clang removes by default.
set(DEFAULT_COMPILER_FLAGS "-g;-fcolor-diagnostics;-Wno-unknown-pragmas;-Wno-unused-parameter;-fms-extensions;-Wignored-attributes;-fno-delete-null-pointer-checks")
if (CMAKE_HOST_WIN32)
    list(APPEND DEFAULT_COMPILER_FLAGS "-gcodeview")
endif ()
set(DEFAULT_COMPILER_FLAGS "${DEFAULT_COMPILER_FLAGS}" PARENT_SCOPE)

set(LINKER_FLAGS "-g")
set(DEFAULT_SHARED_LINKER_FLAGS "${LINKER_FLAGS}" PARENT_SCOPE)
set(DEFAULT_EXE_LINKER_FLAGS "${LINKER_FLAGS}" PARENT_SCOPE)

set(Shipping_FLAGS "-g" PARENT_SCOPE) # Add debug symbols to release

# Compiler-specific definitions
# Currently no Clang-specific definitions needed
# Note: When cross-compiling to Windows with xwin, the required definitions
# are set in the toolchain files (xwin-clang-toolchain.cmake, etc.)
# add_compile_definitions(
#     # Add Clang-specific definitions here if needed
# )