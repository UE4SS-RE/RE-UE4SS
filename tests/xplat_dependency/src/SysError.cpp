#ifdef _WIN32
#define NOMINMAX
#include <Windows.h> // SysError.hpp needs HRESULT on Windows.
#endif

// Keep this ahead of the other project headers, so that the build fails if it stops including what it needs.
#include <Helpers/SysError.hpp>

#include <cerrno>
#include <exception>
#include <iostream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include <Helpers/String.hpp>

namespace
{
    int checks = 0;
    int failures = 0;

    template <typename Test>
    auto check(std::string_view name, Test test) -> void
    {
        ++checks;
        try
        {
            if (test())
            {
                return;
            }
            std::cerr << "FAIL " << name << '\n';
        }
        catch (const std::exception& error)
        {
            std::cerr << "FAIL " << name << " (" << error.what() << ")\n";
        }
        ++failures;
    }

    // Supplies fixed text, because each operating system words its own messages differently.
    class FixedCategory : public std::error_category
    {
      public:
        explicit FixedCategory(std::string message) : m_message(std::move(message))
        {
        }

        auto name() const noexcept -> const char* override
        {
            return "fixed";
        }

        auto message(int) const -> std::string override
        {
            return m_message;
        }

      private:
        std::string m_message;
    };
} // namespace

auto run_sys_error_tests() -> bool
{
    const FixedCategory plain{"plain message"};
    const FixedCategory other_whitespace{"line one\r\nline\ttwo \r\n"};
    const FixedCategory unicode{"caf\xc3\xa9 \xf0\x9f\x98\x80"};
    const FixedCategory empty{""};

    check("int error code", [&] {
        return RC::SysError{42, plain}.c_str() == RC::StringType{STR("[0x2a] plain message")};
    });
    check("unsigned long error code", [&] {
        return RC::SysError{42ul, plain}.c_str() == RC::StringType{STR("[0x2a] plain message")};
    });
    check("assign replaces the message", [&] {
        RC::SysError error{1, plain};
        error.assign(2ul);
        return error.c_str() == RC::StringType{STR("[0x2] plain message")};
    });
    check("line breaks, tabs and trailing whitespace", [&] {
        return RC::SysError{1, other_whitespace}.c_str() == RC::StringType{STR("[0x1] line one line two")};
    });
    check("Unicode message", [&] {
        return RC::SysError{1, unicode}.c_str() == RC::StringType{STR("[0x1] caf\u00e9 \U0001f600")};
    });
    check("empty message", [&] {
        return RC::SysError{1, empty}.c_str() == RC::StringType{STR("[0x1] ")};
    });
    check("category name", [&] {
        return RC::SysError{1, plain}.category() == STR("fixed");
    });

    check("POSIX error code", [] {
        const auto expected = "[0x2] " + std::generic_category().message(ENOENT);
        return RC::to_string(RC::SysError{ENOENT, std::generic_category()}.c_str()) == expected;
    });
    check("default category", [] {
        // 2 means that a file was not found on both Windows and Linux.
        const auto message = RC::to_string(RC::SysError{2}.c_str());
        return message.starts_with("[0x2] ") && message.size() > std::string_view{"[0x2] "}.size();
    });
    check("to_string accepts SysError", [&] {
        return RC::to_string(RC::SysError{42, plain}) == "[0x2a] plain message";
    });

    std::cout << "Helpers SysError: " << checks << " checks, " << failures << " failures\n";
    return failures == 0;
}
