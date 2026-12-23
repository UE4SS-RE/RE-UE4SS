#pragma once

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>

namespace RC::String::detail
{
    // Offsets count input code units from zero: bytes for UTF-8, words for UTF-16 and UTF-32.
    [[noreturn]] inline auto conversion_error(const char* reason, std::size_t offset) -> void
    {
        throw std::range_error{std::string{reason} + " at offset " + std::to_string(offset)};
    }

    template <typename CharT>
    auto decode_utf8(std::basic_string_view<CharT> input, std::size_t& index) -> char32_t
    {
        const auto start = index;
        char32_t scalar = static_cast<std::uint8_t>(input[index++]);
        if (scalar < 0x80) return scalar;

        // The first continuation byte has tighter bounds for four leading bytes.
        // These exclude overlong encodings, surrogates and values above U+10FFFF.
        std::uint8_t lower = 0x80;
        std::uint8_t upper = 0xBF;
        unsigned remaining;
        if (scalar >= 0xC2 && scalar <= 0xDF)
        {
            scalar &= 0x1F;
            remaining = 1;
        }
        else if (scalar >= 0xE0 && scalar <= 0xEF)
        {
            if (scalar == 0xE0) lower = 0xA0;
            if (scalar == 0xED) upper = 0x9F;
            scalar &= 0x0F;
            remaining = 2;
        }
        else if (scalar >= 0xF0 && scalar <= 0xF4)
        {
            if (scalar == 0xF0) lower = 0x90;
            if (scalar == 0xF4) upper = 0x8F;
            scalar &= 0x07;
            remaining = 3;
        }
        else
        {
            conversion_error("Invalid UTF-8 leading byte", start);
        }

        while (remaining > 0)
        {
            if (index == input.size()) conversion_error("Incomplete UTF-8 sequence", start);
            const auto byte = static_cast<std::uint8_t>(input[index]);
            if (byte < lower || byte > upper) conversion_error("Invalid UTF-8 continuation byte", index);

            scalar = (scalar << 6) | (byte & 0x3F);
            ++index;
            --remaining;
            lower = 0x80;
            upper = 0xBF;
        }
        return scalar;
    }

    template <typename CharT>
    auto decode_utf16(std::basic_string_view<CharT> input, std::size_t& index) -> char32_t
    {
        const auto start = index;
        const auto first = static_cast<char32_t>(input[index++]);
        if (first < 0xD800 || first > 0xDFFF) return first;
        if (first >= 0xDC00) conversion_error("Unpaired UTF-16 low surrogate", start);
        if (index == input.size()) conversion_error("Incomplete UTF-16 surrogate pair", start);

        const auto second = static_cast<char32_t>(input[index]);
        if (second < 0xDC00 || second > 0xDFFF) conversion_error("Expected UTF-16 low surrogate", index);
        ++index;
        return 0x10000 + ((first - 0xD800) << 10) + (second - 0xDC00);
    }

    template <typename CharT>
    auto decode(std::basic_string_view<CharT> input, std::size_t& index) -> char32_t
    {
        if constexpr (sizeof(CharT) == 1)
        {
            return decode_utf8(input, index);
        }
        else if constexpr (sizeof(CharT) == 2)
        {
            return decode_utf16(input, index);
        }
        else
        {
            static_assert(sizeof(CharT) == 4);
            const auto scalar = static_cast<char32_t>(input[index]);
            if (scalar > 0x10FFFF || (scalar >= 0xD800 && scalar <= 0xDFFF)) conversion_error("Invalid UTF-32 scalar value", index);
            ++index;
            return scalar;
        }
    }

    inline auto append_utf8(std::string& output, char32_t scalar) -> void
    {
        if (scalar < 0x80)
        {
            output.push_back(static_cast<char>(scalar));
        }
        else if (scalar < 0x800)
        {
            output.push_back(static_cast<char>(0xC0 | (scalar >> 6)));
            output.push_back(static_cast<char>(0x80 | (scalar & 0x3F)));
        }
        else if (scalar < 0x10000)
        {
            output.push_back(static_cast<char>(0xE0 | (scalar >> 12)));
            output.push_back(static_cast<char>(0x80 | ((scalar >> 6) & 0x3F)));
            output.push_back(static_cast<char>(0x80 | (scalar & 0x3F)));
        }
        else
        {
            output.push_back(static_cast<char>(0xF0 | (scalar >> 18)));
            output.push_back(static_cast<char>(0x80 | ((scalar >> 12) & 0x3F)));
            output.push_back(static_cast<char>(0x80 | ((scalar >> 6) & 0x3F)));
            output.push_back(static_cast<char>(0x80 | (scalar & 0x3F)));
        }
    }

    // Decode one scalar at a time. wchar_t carries UTF-16 on Windows and UTF-32 on Linux.
    template <typename Out, typename In>
    auto transcode(std::basic_string_view<In> input) -> std::basic_string<Out>
    {
        std::basic_string<Out> output;
        output.reserve(input.size());
        for (std::size_t index = 0; index < input.size();)
        {
            const auto scalar = decode(input, index);
            if constexpr (sizeof(Out) == 1)
            {
                append_utf8(output, scalar);
            }
            else if constexpr (sizeof(Out) == 2)
            {
                if (scalar < 0x10000)
                {
                    output.push_back(static_cast<Out>(scalar));
                }
                else
                {
                    const auto pair = scalar - 0x10000;
                    output.push_back(static_cast<Out>(0xD800 + (pair >> 10)));
                    output.push_back(static_cast<Out>(0xDC00 + (pair & 0x3FF)));
                }
            }
            else
            {
                static_assert(sizeof(Out) == 4);
                output.push_back(static_cast<Out>(scalar));
            }
        }
        return output;
    }
} // namespace RC::String::detail
