#ifdef _WIN32
    #include <windows.h>
#endif

#include <algorithm>
#include <ranges>
#include <regex>
#include <stdexcept>
#include <string>

#include <String/StringType.hpp>

#include "Helpers/SysError.hpp"
#include "Helpers/String.hpp"

#include <fmt/core.h>
#include <fmt/xchar.h>

namespace RC
{
    SysError::SysError(const int error_code, const std::error_category &category)
        : m_error_category(&category)
    {
        assign(static_cast<unsigned long>(error_code));
    }

    SysError::SysError(const unsigned long error_code, const std::error_category& category)
        : m_error_category(&category)
    {
        assign(error_code);
    }

    auto SysError::assign(unsigned long error_code) -> void
    {
        m_error_text.assign(fmt::format(STR("[0x{:x}] {}"), error_code, format_error(static_cast<int>(error_code))));
    }

#ifdef _WIN32
    SysError::SysError(const HRESULT hresult): m_error_category(&std::system_category())
    {
        assign(hresult);
    }

    auto SysError::assign(HRESULT hresult) -> void
    {
        // The system category looks up a complete HRESULT, whichever facility it belongs to.
        // Build the replacement first, so that a failure leaves this object unchanged.
        *this = SysError(static_cast<unsigned long>(hresult), std::system_category());
    }
#endif

    auto SysError::category() const -> StringType
    {
        return ensure_str(m_error_category->name());
    }

    auto SysError::format_error(const int error_code) const -> StringType
    {
        const std::error_category& error_category = *m_error_category;
        const std::error_code ec(error_code, error_category);
        std::string message = ec.message();
        std::wstring result;
        try
        {
            result = to_wstring(message);
        }
        catch (const std::range_error&)
        {
            // The message isn't valid UTF-8 and its encoding is unknown, so keep only the ASCII text.
            for (char& c : message)
            {
                if (static_cast<unsigned char>(c) >= 0x80)
                {
                    c = '?';
                }
            }
            result = to_wstring(message);
        }
        // remove new line(s) and tabs
        result = std::regex_replace(result, std::wregex(L"(\t|\r?\n)"), L" ");
        // right trim
        result.erase(std::ranges::find_if(std::ranges::reverse_view(result), [](const wchar_t c) -> bool {
            return !std::isspace<wchar_t>(c, std::locale::classic());
        }).base(), result.end());

        return ensure_str(result);
    }
}
