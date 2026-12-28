#include <Helpers/Casting.hpp>

#ifdef _WIN32
#define WINDOWS
#define NOMINMAX
#include "Windows.h"
#endif

namespace RC::Helper::Casting
{

#ifdef WINDOWS
    static_assert(std::is_same_v<ProcessHandle, HANDLE>);

    auto Internal::read_memory(ProcessHandle handle, const void* address, void* buffer, size_t size) -> bool
    {
        SIZE_T bytes_read{};
        return ReadProcessMemory(handle, address, buffer, size, &bytes_read) && bytes_read == size;
    }

    auto check_readable(void* handle, void* src_ptr) -> bool
    {
        uintptr_t is_valid_ptr_buffer;
        return Internal::read_memory(*static_cast<ProcessHandle*>(handle), src_ptr, &is_valid_ptr_buffer, sizeof(is_valid_ptr_buffer));
    }
#endif

} // namespace RC::Helper::Casting
