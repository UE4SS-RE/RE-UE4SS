#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <string_view>

#ifdef __linux__
#include <elf.h>
#endif

#include <Helpers/Casting.hpp>
#include <Helpers/Format.hpp>
#include <Helpers/UETargetModules.hpp>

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
} // namespace

auto run_helpers_platform_tests() -> bool
{
    check("narrow fmt", [] {
        return RC::fmt("%s %d", "value", 42) == "value 42";
    });
    check("wide fmt", [] {
        // %ls means a wide string on every platform. The meaning of a plain %s differs.
        return RC::fmt(L"%ls %d", L"value", 42) == L"value 42";
    });

    int value = 42;

    check("ptr_cast", [&] {
        return RC::Helper::Casting::ptr_cast<int*>(&value) == &value;
    });
    check("ptr_cast_deref", [&] {
        return RC::Helper::Casting::ptr_cast_deref<int>(&value) == 42;
    });

    check("ScanTargetToString", [] {
        return RC::ScanTargetToString(RC::ScanTarget::MainExe) == "MainExe";
    });

#ifdef __linux__
    // These check that the values can be stored and read back. Finding the real modules is the caller's job.
    RC::ScanTargetArray modules{};
    auto& main_module = modules[RC::ScanTarget::MainExe];

    check("module base and size", [&] {
        main_module.lpBaseOfDll = &value;
        main_module.SizeOfImage = sizeof(value);
        const auto& stored = modules[RC::ScanTarget::MainExe];
        return stored.lpBaseOfDll == &value && stored.SizeOfImage == sizeof(value);
    });
    check("module readable segments", [&] {
        auto* segment_start = reinterpret_cast<std::uint8_t*>(&value);
        main_module.readable_segments.emplace_back(segment_start, sizeof(value), PF_R);
        const auto& [stored_start, stored_size, stored_flags] = modules[RC::ScanTarget::MainExe].readable_segments.front();
        return stored_start == segment_start && stored_size == sizeof(value) && stored_flags == PF_R;
    });
#endif

    std::cout << "Helpers platform support: " << checks << " checks, " << failures << " failures\n";
    return failures == 0;
}
