#include <exception>
#include <filesystem>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>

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

    // Creates a new, empty directory that belongs to this test run, and removes it afterwards.
    class TemporaryDirectory
    {
      public:
        TemporaryDirectory()
        {
            const auto parent = std::filesystem::temp_directory_path();
            std::random_device random;
            do
            {
                m_path = parent / ("xplat_dependency_" + std::to_string(random()));
            } while (!std::filesystem::create_directory(m_path)); // Returns false if the directory already existed.
        }

        ~TemporaryDirectory()
        {
            // Only removes an empty directory, so it can't delete anything that the test didn't create.
            std::error_code error;
            std::filesystem::remove(m_path, error);
        }

        TemporaryDirectory(const TemporaryDirectory&) = delete;
        auto operator=(const TemporaryDirectory&) -> TemporaryDirectory& = delete;

        auto path() const -> const std::filesystem::path&
        {
            return m_path;
        }

      private:
        std::filesystem::path m_path;
    };
} // namespace

auto run_file_error_tests() -> bool
{
    const TemporaryDirectory directory;
    const auto missing_file = directory.path() / "missing_file";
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
