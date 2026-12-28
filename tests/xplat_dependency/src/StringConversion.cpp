#include <algorithm>
#include <cstdint>
#include <exception>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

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

    // A normal return (even a partial string) fails. Other exceptions reach check().
    template <typename Convert>
    auto expect_range_error(std::string_view name, Convert convert) -> void
    {
        check(name, [&] {
            try
            {
                convert();
                return false;
            }
            catch (const std::range_error&)
            {
                return true;
            }
        });
    }
} // namespace

auto run_string_conversion_tests() -> bool
{
    using namespace std::string_literals;
    using namespace std::string_view_literals;

    // Use independent expected representations. Two broken conversions can cancel each other out.
    // A, e-acute, euro, sun, grinning face, Cyrillic shcha, simplified Chinese bird,
    // traditional Chinese love and Japanese kanji for field.
    const auto bytes = "A\xc3\xa9\xe2\x82\xac\xe6\x97\xa5\xf0\x9f\x98\x80"
                       "\xd1\x89\xe9\xb8\x9f\xe6\x84\x9b\xe7\x95\x91"s;
    const auto utf16 = u"A\u00e9\u20ac\u65e5\U0001f600\u0449\u9e1f\u611b\u7551"s;
    const auto wide = L"A\u00e9\u20ac\u65e5\U0001f600\u0449\u9e1f\u611b\u7551"s;
    const RC::StringType native = STR("A\u00e9\u20ac\u65e5\U0001f600\u0449\u9e1f\u611b\u7551");

    check("UTF-8 to UTF-16 string", [&] {
        return RC::to_u16string(bytes) == utf16;
    });
    check("UTF-8 to UTF-16 view", [&] {
        return RC::to_u16string(std::string_view{bytes}) == utf16;
    });
    check("UTF-8 to wide string", [&] {
        return RC::to_wstring(bytes) == wide;
    });
    check("UTF-8 to wide pointer", [&] {
        return RC::to_wstring(bytes.c_str()) == wide;
    });
    check("UTF-8 to wide view", [&] {
        return RC::to_wstring(std::string_view{bytes}) == wide;
    });
    check("UTF-16 to wide string", [&] {
        return RC::to_wstring(utf16) == wide;
    });
    check("UTF-16 to wide view", [&] {
        return RC::to_wstring(std::u16string_view{utf16}) == wide;
    });
    check("wide to UTF-16 string", [&] {
        return RC::to_u16string(wide) == utf16;
    });
    check("wide to UTF-16 view", [&] {
        return RC::to_u16string(std::wstring_view{wide}) == utf16;
    });
    check("wide to UTF-8 string", [&] {
        return RC::to_string(wide) == bytes;
    });
    check("wide to UTF-8 pointer", [&] {
        return RC::to_string(wide.c_str()) == bytes;
    });
    check("wide to UTF-8 view", [&] {
        return RC::to_string(std::wstring_view{wide}) == bytes;
    });
    check("UTF-16 to UTF-8 string", [&] {
        return RC::to_string(utf16) == bytes;
    });
    check("UTF-16 to UTF-8 pointer", [&] {
        return RC::to_string(utf16.c_str()) == bytes;
    });
    check("UTF-16 to UTF-8 view", [&] {
        return RC::to_string(std::u16string_view{utf16}) == bytes;
    });
    check("ensure_str", [&] {
        return RC::ensure_str(bytes) == native;
    });
    check("ensure_str_const", [&] {
        return RC::ensure_str_const(bytes) == native;
    });
    check("to_utf8_string", [&] {
        return RC::to_utf8_string(native) == bytes;
    });

    check("empty UTF-8", [] {
        return RC::to_u16string(""sv).empty() && RC::to_wstring(""sv).empty();
    });

    // Each view includes the embedded null and stops before the final z.
    check("bounded UTF-8 view", [] {
        return RC::to_u16string("a\0bz"sv.substr(0, 3)) == u"a\0b"sv;
    });
    check("bounded wide view", [] {
        return RC::to_string(L"a\0bz"sv.substr(0, 3)) == "a\0b"sv;
    });
    check("bounded UTF-16 view", [] {
        return RC::to_wstring(u"a\0bz"sv.substr(0, 3)) == L"a\0b"sv;
    });

    check("lowercase narrow", [] {
        return RC::to_lower_case("AbC 1"s) == "abc 1"sv && RC::to_lower_case("AbC 1"sv) == "abc 1"sv;
    });
    check("lowercase wide", [] {
        return RC::to_lower_case(L"AbC 1"s) == L"abc 1"sv && RC::to_lower_case(L"AbC 1"sv) == L"abc 1"sv;
    });
    check("lowercase UTF-16 string", [] {
        return RC::to_lower_case(u"AbC 1"s) == u"abc 1"sv;
    });
    check("lowercase UTF-16 view", [] {
        return RC::to_lower_case(u"AbC 1"sv) == u"abc 1"sv;
    });
    check("lowercase empty UTF-16", [] {
        return RC::to_lower_case(u""s).empty() && RC::to_lower_case(u""sv).empty();
    });
    // The locale decides whether capital E-acute and Shcha change, so expect the same result as for a wide string.
    check("lowercase non-ASCII UTF-16", [] {
        return RC::to_lower_case(u"A\u00c9\u0429\u65e5"s) == RC::to_u16string(RC::to_lower_case(L"A\u00c9\u0429\u65e5"s));
    });
    // Grinning face, then Deseret capital long I. The second has a lowercase form, but only as a whole surrogate pair.
    check("lowercase keeps surrogate pairs", [] {
        return RC::to_lower_case(u"A\U0001f600\U00010400Z"s) == u"a\U0001f600\U00010400z"sv;
    });

    // A delimiter ends a token, so a trailing one doesn't start another, empty token.
    using Tokens = std::vector<std::u16string>;
    check("split", [] {
        return RC::explode_by_occurrence(u"a,bc,d"s, ',') == Tokens{u"a", u"bc", u"d"};
    });
    check("split narrow", [] {
        return RC::explode_by_occurrence(",a,"s, ',') == std::vector<std::string>{"", "a"};
    });
    check("split without a delimiter", [] {
        return RC::explode_by_occurrence(u"abc"s, ',') == Tokens{u"abc"};
    });
    check("split empty string", [] {
        return RC::explode_by_occurrence(u""s, ',').empty();
    });
    check("split leading delimiter", [] {
        return RC::explode_by_occurrence(u",a"s, ',') == Tokens{u"", u"a"};
    });
    check("split trailing delimiter", [] {
        return RC::explode_by_occurrence(u"a,b,"s, ',') == Tokens{u"a", u"b"};
    });
    check("split repeated delimiters", [] {
        return RC::explode_by_occurrence(u"a,,b"s, ',') == Tokens{u"a", u"", u"b"};
    });
    check("split repeated leading delimiters", [] {
        return RC::explode_by_occurrence(u",,a"s, ',') == Tokens{u"", u"", u"a"};
    });
    check("split repeated trailing delimiters", [] {
        return RC::explode_by_occurrence(u"a,,"s, ',') == Tokens{u"a", u""};
    });
    check("split only a delimiter", [] {
        return RC::explode_by_occurrence(u","s, ',') == Tokens{u""};
    });
    check("split embedded null", [] {
        return RC::explode_by_occurrence(u"a\0b,c"s, ',') == Tokens{u"a\0b"s, u"c"};
    });

    // The delimiter's type selects one of two overloads.
    const auto check_numbered = [](const std::string& name, const std::u16string& input, std::int32_t occurrence, std::u16string_view expected) {
        check("numbered split, char delimiter: " + name, [&] {
            return RC::explode_by_occurrence(input, ',', occurrence) == expected;
        });
        check("numbered split, matching delimiter: " + name, [&] {
            return RC::explode_by_occurrence(input, u',', occurrence) == expected;
        });
    };
    check_numbered("first", u"a,b,c", 1, u"a");
    check_numbered("second", u"a,b,c", 2, u"a,b");
    check_numbered("missing", u"a,b,c", 3, u"");
    check_numbered("zero", u"a,b,c", 0, u"");
    check_numbered("no delimiter", u"abc", 1, u"");
    check_numbered("empty string", u"", 1, u"");
    check_numbered("only a delimiter", u",", 1, u"");
    check_numbered("leading delimiter, first", u",a,b", 1, u"");
    check_numbered("leading delimiter, second", u",a,b", 2, u",a");
    check_numbered("trailing delimiter", u"a,b,", 2, u"a,b");
    check_numbered("repeated delimiters", u"a,,b", 2, u"a,");
    check_numbered("embedded null", u"a\0b,c"s, 1, u"a\0b"sv);

    expect_range_error("bad continuation", [] {
        RC::to_u16string("a\xc2!"sv);
    });
    expect_range_error("incomplete UTF-8 to UTF-16", [] {
        RC::to_u16string("a\xf0\x9f\x98"sv);
    });
    expect_range_error("incomplete UTF-8 to wide string", [] {
        RC::to_wstring("a\xe2\x82"s);
    });
    expect_range_error("incomplete UTF-8 to wide view", [] {
        RC::to_wstring("a\xe2\x82"sv);
    });
    expect_range_error("overlong UTF-8", [] {
        RC::to_wstring("\xc0\x80"sv);
    });
    expect_range_error("UTF-8 encoded surrogate", [] {
        RC::to_wstring("\xed\xa0\x80"sv);
    });
    expect_range_error("UTF-8 above U+10FFFF", [] {
        RC::to_u16string("\xf4\x90\x80\x80"sv);
    });
    expect_range_error("lone high surrogate to UTF-8", [] {
        RC::to_string(u"a\xd800"sv);
    });
    expect_range_error("lone low surrogate to UTF-8", [] {
        RC::to_string(u"\xdc00"sv);
    });
    expect_range_error("broken surrogate pair to wide", [] {
        RC::to_wstring(u"\xd800!"sv);
    });
    expect_range_error("wide lone surrogate to UTF-8", [] {
        RC::to_string(L"a\xd800"sv);
    });
    expect_range_error("wide lone surrogate to UTF-16", [] {
        RC::to_u16string(L"a\xd800"sv);
    });

    if constexpr (sizeof(wchar_t) == 4)
    {
        const std::wstring invalid(1, static_cast<wchar_t>(0x110000));
        expect_range_error("UTF-32 above U+10FFFF to UTF-8", [&] {
            RC::to_string(invalid);
        });
        expect_range_error("UTF-32 above U+10FFFF to UTF-16", [&] {
            RC::to_u16string(invalid);
        });
    }

    std::cout << "Helpers string conversions: " << checks << " checks, " << failures << " failures\n";
    return failures == 0;
}
