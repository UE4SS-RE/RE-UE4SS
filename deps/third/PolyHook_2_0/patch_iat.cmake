# FetchContent stashes local changes before updating. Reapplying our old IAT
# patch conflicts with PolyHook's upstream fix, so undo it before the update.
function(ue4ss_unpatch_polyhook_iat)
    # Only migrate a checkout that FetchContent manages and can update.
    if(FETCHCONTENT_FULLY_DISCONNECTED OR FETCHCONTENT_SOURCE_DIR_POLYHOOK2)
        return()
    endif()

    set(dep_base_path "${FETCHCONTENT_BASE_DIR}/polyhook2-src")
    set(source_file "${dep_base_path}/sources/IatHook.cpp")
    if(NOT EXISTS "${dep_base_path}/.git" OR NOT EXISTS "${source_file}")
        return()
    endif()

    file(READ "${source_file}" source)

    set(original [=[		// Original holds the API Names
        auto pOriginalThunk = (PIMAGE_THUNK_DATA)
			RVA2VA(uintptr_t, moduleBase, pImports[i].OriginalFirstThunk);

		// FirstThunk is overwritten by loader with API addresses, we change this
        auto pThunk = (PIMAGE_THUNK_DATA)
			RVA2VA(uintptr_t, moduleBase, pImports[i].FirstThunk);

		if (!pOriginalThunk) {
			Log::log("IAT's without valid original thunk are un-supported", ErrorLevel::SEV);
			return nullptr;
		}]=])

    set(replacement [=[		// A zero RVA becomes moduleBase, not nullptr. A bound IAT alone has no API names.
		if (pImports[i].OriginalFirstThunk == 0 || pImports[i].FirstThunk == 0) {
			Log::log("Skipping IAT descriptor without an original lookup or address table", ErrorLevel::SEV);
			continue;
		}

		// Original holds the API Names
        auto pOriginalThunk = (PIMAGE_THUNK_DATA)
			RVA2VA(uintptr_t, moduleBase, pImports[i].OriginalFirstThunk);

		// FirstThunk is overwritten by loader with API addresses, we change this
        auto pThunk = (PIMAGE_THUNK_DATA)
			RVA2VA(uintptr_t, moduleBase, pImports[i].FirstThunk);]=])

    string(FIND "${source}" "${replacement}" patched_position)
    if(patched_position EQUAL -1)
        return()
    endif()

    string(REPLACE "${replacement}" "${original}" source "${source}")

    # Only restore the file if reversing our patch exactly matches the index.
    # Let Git handle line endings: file(WRITE) can leave a CRLF-only diff on Windows.
    find_package(Git REQUIRED)
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" show :sources/IatHook.cpp
        WORKING_DIRECTORY "${dep_base_path}"
        OUTPUT_VARIABLE indexed_source
        RESULT_VARIABLE result
    )
    if(NOT result EQUAL 0 OR NOT source STREQUAL indexed_source)
        return()
    endif()
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" restore --worktree -- sources/IatHook.cpp
        WORKING_DIRECTORY "${dep_base_path}"
        COMMAND_ERROR_IS_FATAL ANY
    )
    message(STATUS "Removed the previous UE4SS PolyHook IAT patch")
endfunction()
