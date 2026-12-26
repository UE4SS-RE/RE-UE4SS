#include <cstdlib>
#include <iostream>

#include <DynamicOutput/DynamicOutput.hpp>
#include <Helpers/Time.hpp> // If you want logs to be timestamped, you need this + change or remove the formatters in main.

using namespace RC;

#define TEST_BEGIN_PROCESSING() int total_result = EXIT_SUCCESS
#define TEST_END_PROCESSING() return total_result
#define RUN_TEST(Name)                                                                                                                                         \
    do                                                                                                                                                         \
    {                                                                                                                                                          \
        if (Name())                                                                                                                                            \
        {                                                                                                                                                      \
            std::cout << "Test succeeded: " << #Name << "\n";                                                                                                  \
        }                                                                                                                                                      \
        else                                                                                                                                                   \
        {                                                                                                                                                      \
            total_result = EXIT_FAILURE;                                                                                                                       \
            std::cerr << "Test FAILED: " << #Name << "\n";                                                                                                     \
        }                                                                                                                                                      \
    } while (0)

auto run_string_conversion_tests() -> bool;
auto run_sys_error_tests() -> bool;
auto run_helpers_platform_tests() -> bool;
auto run_file_error_tests() -> bool;

static auto run_tests() -> int
{
    TEST_BEGIN_PROCESSING();
    RUN_TEST(run_string_conversion_tests);
    RUN_TEST(run_sys_error_tests);
    RUN_TEST(run_helpers_platform_tests);
    RUN_TEST(run_file_error_tests);
    TEST_END_PROCESSING();
}

int main()
{
    Output::set_default_devices<Output::DebugConsoleDevice, Output::NewFileDevice>();
    Output::set_default_log_level<LogLevel::Normal>();

    auto& device = Output::get_device<Output::DebugConsoleDevice>();
    auto& file_device = Output::get_device<Output::FileDevice>();
    file_device.set_file_name_and_path(STR("xplat_dependency.log")); // Relative to the executable location.

    // Gets rid of the default formatter that outputs a timestamp.
    // The timestamp may complicate test output.
    // To get the timestamp back, don't call set_formatter.
    // If you want the timestamp as time without date, change the formatter to return fmt::format(STR("[{}] {}"), get_now_as_string(STR("{:%X}")), string)
    device.set_formatter([](File::StringViewType string) -> File::StringType {
        return fmt::format(STR("{}"), string);
    });
    file_device.set_formatter([](File::StringViewType string) -> File::StringType {
        return fmt::format(STR("{}"), string);
    });

    Output::send<LogLevel::Verbose>(STR("Hello World\n"));

    return run_tests();
}
