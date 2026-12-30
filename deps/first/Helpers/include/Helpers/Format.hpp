#pragma once

#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>

#include <String/StringType.hpp>

namespace RC
{
    template <typename... Args>
    auto static fmt(const char* fmt, Args... args) -> std::string
    {
        constexpr size_t out_string_length = 1000;
        char out_string[out_string_length];

        size_t msg_len = strlen(fmt);

        // Attempt to give a hint if the buffer is too small
        if (msg_len >= out_string_length)
        {
            fmt = "An error occurred but the message was too long for the buffer.";
            msg_len = strlen(fmt);
        }

        // If the buffer is too small for the hint message then I guess we do nothing
        // The default message will be used which can't be too small since it's calculated at compile-time
        if (msg_len < out_string_length)
        {
            const auto result = std::snprintf(out_string, out_string_length, fmt, args...);
            // Match sprintf_s behaviour by treating truncation as an error
            if (result < 0 || static_cast<size_t>(result) >= out_string_length)
            {
                out_string[0] = '\0';
            }
        }

        return out_string;
    }

    template <typename... Args>
    auto static fmt(const wchar_t* fmt, Args... args) -> std::wstring
    {
        constexpr size_t out_string_length = 1000;
        wchar_t out_string[out_string_length];

        size_t msg_len = wcslen(fmt);

        // Attempt to give a hint if the buffer is too small
        if (msg_len >= out_string_length)
        {
            fmt = L"An error occurred but the message was too long for the buffer.";
            msg_len = wcslen(fmt);
        }

        // If the buffer is too small for the hint message then I guess we do nothing
        // The default message will be used which can't be too small since it's calculated at compile-time
        if (msg_len < out_string_length)
        {
            if (std::swprintf(out_string, out_string_length, fmt, args...) < 0)
            {
                out_string[0] = L'\0';
            }
        }

        return out_string;
    }
} // namespace RC
