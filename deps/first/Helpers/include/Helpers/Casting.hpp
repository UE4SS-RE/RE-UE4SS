#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <type_traits>

#ifndef _WIN32
#include <sys/types.h>
#endif

namespace RC::Helper::Casting
{
    template <typename To, typename From>
    auto ptr_cast(From ptr, int32_t offset = 0) -> To
    {
        static_assert(std::is_pointer_v<To> && std::is_pointer_v<From>, "ptr_cast can only be used on pointer types");

        return std::bit_cast<To>(std::bit_cast<char*>(ptr) + offset);
    }

    // Adds an offset to a pointer and then dereferences it
    template <typename To, typename From>
    auto ptr_cast_deref(From ptr, int32_t offset = 0) -> To
    {
        static_assert(std::is_pointer_v<From>, "ptr_cast_deref can only cast from pointer types");

        return *std::bit_cast<To*>(std::bit_cast<char*>(ptr) + offset);
    }

    // Compatibility with older code from before 'ptr_cast' existed
    template <typename To, typename From>
    auto offset_deref(From ptr, int32_t offset)
    {
        return ptr_cast_deref<To>(ptr, offset);
    }

    // Identifies the process to read from
#ifdef _WIN32
    // This is a HANDLE, for example from GetCurrentProcess(). Windows.h isn't included here
    using ProcessHandle = void*;
#else
    // This is a process ID, for example from getpid()
    // Reading from another process needs permission to ptrace it
    using ProcessHandle = pid_t;
#endif

    namespace Internal
    {
        // Copies 'size' bytes from 'address' in the given process to 'buffer'
        // Returns false unless every byte was copied. The buffer may have been partly written in that case
        auto read_memory(ProcessHandle handle, const void* address, void* buffer, size_t size) -> bool;
    } // namespace Internal

    // Checks if a pointer-sized value can be read from 'src_ptr'
    // 'handle' points to a ProcessHandle
    // The memory can change after this returns. Use 'ptr_cast_deref_safe' to read a value
    auto check_readable(void* handle, void* src_ptr) -> bool;

    // Adds an offset to a "pointer" and then copies the value it's pointing to, without dereferencing it
    // Returns 0 if the whole value couldn't be read
    // TODO: Figure out some way to deal with the process_handle param... it's annoying to provide it for every call
    template <typename To, typename From, typename Handle>
    auto ptr_cast_deref_safe(From ptr, int32_t offset, Handle handle) -> To
    {
        static_assert(std::is_pointer_v<From>, "ptr_cast_deref_safe can only cast from pointer types");
        static_assert(std::is_trivially_copyable_v<To>, "ptr_cast_deref_safe can only read trivially copyable types");
        static_assert(std::is_same_v<Handle, ProcessHandle>, "ptr_cast_deref_safe needs a ProcessHandle");

        std::remove_cv_t<To> value = 0;
        if (!Internal::read_memory(handle, std::bit_cast<char*>(ptr) + offset, &value, sizeof(value)))
        {
            return 0;
        }
        return value;
    }

    // Compatibility with older code from before 'ptr_cast' existed
    template <typename To, typename From, typename Handle>
    static auto offset_deref_safe(From* base_ptr, int32_t offset, Handle handle) -> To
    {
        return ptr_cast_deref_safe<To>(base_ptr, offset, handle);
    }
} // namespace RC::Helper::Casting
