#include <exception>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

#include <File/File.hpp>
#include <Helpers/String.hpp>
#include <Helpers/SysError.hpp>

namespace
{
    int checks = 0;
    int failures = 0;

    // Passes only if the operation throws an error that contains the expected text.
    template <typename Operation>
    auto expect_error(std::string_view name, std::string_view expected, Operation operation) -> void
    {
        ++checks;
        try
        {
            operation();
            std::cerr << "FAIL " << name << " (nothing was thrown)\n";
        }
        catch (const std::runtime_error& error)
        {
            if (std::string_view{error.what()}.contains(expected))
            {
                return;
            }
            std::cerr << "FAIL " << name << " (" << error.what() << ")\n";
        }
        catch (const std::exception& error)
        {
            std::cerr << "FAIL " << name << " (unexpected exception: " << error.what() << ")\n";
        }
        ++failures;
    }
} // namespace

auto run_file_error_tests() -> bool
{
    const std::filesystem::path missing_file{"xplat_dependency_missing_file"};
    // 2 means that a file was not found on both Windows and Linux.
    const std::string not_found = RC::to_string(RC::SysError{2});

    expect_error("open a missing file", not_found, [&] {
        RC::File::open(missing_file);
    });
    expect_error("delete a missing file", not_found, [&] {
        RC::File::delete_file(missing_file);
    });

    std::cout << "File errors: " << checks << " checks, " << failures << " failures\n";
    return failures == 0;
}
