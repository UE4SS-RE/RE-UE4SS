#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <initializer_list>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#define NOMINMAX
#include <Windows.h>
#elifdef __linux__
#include <elf.h>
#include <sys/mman.h>
#include <unistd.h>
#endif

#include <Helpers/ASM.hpp>
#include <Helpers/Casting.hpp>
#include <Helpers/Format.hpp>
#include <Helpers/Integer.hpp>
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

    // Two pages of memory. The first can be read and written. The second can't be accessed at all.
    class GuardedPages
    {
      public:
        GuardedPages()
        {
#ifdef _WIN32
            SYSTEM_INFO system_info{};
            GetSystemInfo(&system_info);
            m_page_size = system_info.dwPageSize;

            DWORD old_protection{};
            m_memory = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, m_page_size * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
            if (!m_memory || !VirtualProtect(inaccessible(), m_page_size, PAGE_NOACCESS, &old_protection))
            {
                throw std::runtime_error{"could not set up the guarded pages"};
            }
#else
            m_page_size = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));

            void* memory = mmap(nullptr, m_page_size * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            if (memory == MAP_FAILED)
            {
                throw std::runtime_error{"could not allocate the guarded pages"};
            }
            m_memory = static_cast<std::uint8_t*>(memory);
            if (mprotect(inaccessible(), m_page_size, PROT_NONE) != 0)
            {
                throw std::runtime_error{"could not protect the guarded pages"};
            }
#endif
        }

        ~GuardedPages()
        {
#ifdef _WIN32
            VirtualFree(m_memory, 0, MEM_RELEASE);
#else
            munmap(m_memory, m_page_size * 2);
#endif
        }

        GuardedPages(const GuardedPages&) = delete;
        auto operator=(const GuardedPages&) -> GuardedPages& = delete;

        // The end of the readable page, and the start of the inaccessible one.
        auto inaccessible() const -> std::uint8_t*
        {
            return m_memory + m_page_size;
        }

      private:
        std::uint8_t* m_memory{};
        std::size_t m_page_size{};
    };

    auto current_process() -> RC::Helper::Casting::ProcessHandle
    {
#ifdef _WIN32
        return GetCurrentProcess();
#else
        return getpid();
#endif
    }

    // Larger than a pointer. A failed read is built from 0, which sets 'read_failed'.
    // That makes a failed read different from a successful read of zeroes.
    struct LargeValue
    {
        std::int64_t value;
        std::int64_t read_failed;

        LargeValue(int) : value(0), read_failed(1)
        {
        }
        LargeValue(std::int64_t in_value, std::int64_t in_read_failed) : value(in_value), read_failed(in_read_failed)
        {
        }
        auto operator==(const LargeValue&) const -> bool = default;
    };

    // Runs the same read through both checked templates.
    template <typename To>
    auto check_checked_read(const std::string& name, const std::uint8_t* address, std::int32_t offset, To expected) -> void
    {
        check("ptr_cast_deref_safe: " + name, [&] {
            return RC::Helper::Casting::ptr_cast_deref_safe<To>(address, offset, current_process()) == expected;
        });
        check("offset_deref_safe: " + name, [&] {
            return RC::Helper::Casting::offset_deref_safe<To>(address, offset, current_process()) == expected;
        });
    }

    auto run_checked_read_tests() -> void
    {
        const GuardedPages pages{};
        auto* const page_end = pages.inaccessible();

        const std::int32_t integers[]{11, 22, 0x12345678};
        std::memcpy(page_end - sizeof(integers), integers, sizeof(integers));
        check_checked_read<std::int32_t>("4 bytes at the end of a page", page_end - 4, 0, 0x12345678);
        check_checked_read<std::int32_t>("positive offset", page_end - 12, 4, 22);
        check_checked_read<std::int32_t>("negative offset", page_end - 4, -8, 11);
        check_checked_read<std::int32_t>("inaccessible memory", page_end, 0, 0);
        check_checked_read<std::int64_t>("8 bytes, only 4 readable", page_end - 4, 0, 0);

        const std::int64_t large_integer = 0x1122334455667788;
        std::memcpy(page_end - sizeof(large_integer), &large_integer, sizeof(large_integer));
        check_checked_read<std::int64_t>("8 bytes at the end of a page", page_end - 8, 0, large_integer);

        check("check_readable: readable memory", [&] {
            auto handle = current_process();
            return RC::Helper::Casting::check_readable(&handle, page_end - 8);
        });
        check("check_readable: inaccessible memory", [&] {
            auto handle = current_process();
            return !RC::Helper::Casting::check_readable(&handle, page_end);
        });

        std::memset(page_end - sizeof(LargeValue), 0, sizeof(LargeValue));
        check_checked_read<LargeValue>("legitimate zeroes", page_end - 16, 0, {0, 0});
        check_checked_read<LargeValue>("16 bytes, only 8 readable", page_end - 8, 0, {0, 1});
    }

    template <typename To, typename From>
    auto check_integer_accepted(const std::string& name, From from, To expected) -> void
    {
        check("Integer::to accepts " + name, [&] {
            return RC::Helper::Integer::to<To>(from) == expected;
        });
    }

    template <typename To, typename From>
    auto check_integer_rejected(const std::string& name, From from) -> void
    {
        check("Integer::to rejects " + name, [&] {
            try
            {
                RC::Helper::Integer::to<To>(from);
                return false;
            }
            catch (const std::runtime_error& error)
            {
                return std::string_view{error.what()} ==
                       "Tried converting integer to another integral type but it was too big or too small for the resulting type";
            }
        });
    }

    auto run_integer_tests() -> void
    {
        constexpr auto int64_min = std::numeric_limits<std::int64_t>::min();
        constexpr auto int64_max = std::numeric_limits<std::int64_t>::max();
        constexpr auto uint64_max = std::numeric_limits<std::uint64_t>::max();

        check_integer_rejected<std::uint64_t>("-1 as uint64_t", std::int64_t{-1});
        check_integer_rejected<std::uint64_t>("32-bit -1 as uint64_t", std::int32_t{-1});
        check_integer_rejected<std::uint64_t>("the lowest int64_t as uint64_t", int64_min);
        // These are 64-bit types on Linux. On Windows, unsigned long has 32 bits.
        check_integer_rejected<unsigned long>("-1 as unsigned long", -1L);
        check_integer_rejected<unsigned long long>("-1 as unsigned long long", -1LL);
        check_integer_rejected<std::uint32_t>("-1 as uint32_t", std::int32_t{-1});
        check_integer_rejected<std::uint8_t>("-1 as uint8_t", std::int32_t{-1});
        check_integer_rejected<std::uint8_t>("256 as uint8_t", std::int32_t{256});
        check_integer_rejected<std::int8_t>("128 as int8_t", std::int32_t{128});
        check_integer_rejected<std::int8_t>("-129 as int8_t", std::int32_t{-129});
        check_integer_rejected<std::int8_t>("unsigned 128 as int8_t", std::uint32_t{128});
        check_integer_rejected<std::int64_t>("the highest uint64_t as int64_t", uint64_max);
        check_integer_rejected<bool>("2 as bool", 2);
        check_integer_rejected<char16_t>("-1 as char16_t", -1);

        check_integer_accepted<std::uint64_t>("zero as uint64_t", std::int64_t{0}, 0);
        check_integer_accepted<std::uint64_t>("the highest int64_t as uint64_t", int64_max, 0x7fffffffffffffff);
        check_integer_accepted<std::uint64_t>("the highest uint64_t", uint64_max, 0xffffffffffffffff);
        check_integer_accepted<unsigned long>("42 as unsigned long", 42L, 42);
        check_integer_accepted<std::int64_t>("the lowest int64_t", int64_min, int64_min);
        check_integer_accepted<std::int64_t>("the highest int64_t from uint64_t", std::uint64_t{0x7fffffffffffffff}, int64_max);
        check_integer_accepted<std::uint8_t>("255 as uint8_t", std::int32_t{255}, 255);
        check_integer_accepted<std::int8_t>("-128 as int8_t", std::int64_t{-128}, -128);
        check_integer_accepted<bool>("1 as bool", 1, true);
        check_integer_accepted<int>("true as int", true, 1);
        check_integer_accepted<char16_t>("a char as char16_t", 'A', u'A');
    }

    // The buffer holds 1000 characters, including the terminator.
    auto run_format_length_tests() -> void
    {
        const std::string hint = "An error occurred but the message was too long for the buffer.";
        const std::wstring wide_hint = L"An error occurred but the message was too long for the buffer.";

        for (const std::size_t length : {999, 1000, 1001})
        {
            const std::string text(length, 'a');
            const std::wstring wide_text(length, L'a');
            const bool fits = length < 1000;

            // The two characters of %c become one, so the output is shorter than the format.
            const auto format = text.substr(2) + "%c";
            const auto wide_format = wide_text.substr(2) + L"%c";
            check("narrow format with length " + std::to_string(length), [&] {
                return RC::fmt(format.c_str(), 'a') == (fits ? text.substr(1) : hint);
            });
            check("wide format with length " + std::to_string(length), [&] {
                return RC::fmt(wide_format.c_str(), L'a') == (fits ? wide_text.substr(1) : wide_hint);
            });
            // Output that doesn't fit is discarded.
            check("narrow output with length " + std::to_string(length), [&] {
                return RC::fmt("%s", text.c_str()) == (fits ? text : "");
            });
            check("wide output with length " + std::to_string(length), [&] {
                return RC::fmt(L"%ls", wide_text.c_str()) == (fits ? wide_text : L"");
            });
        }
    }

    using InstructionBytes = std::initializer_list<std::uint8_t>;
    using InstructionDecoder = std::uint8_t* (*)(std::uint8_t*);

    // Holds an instruction with enough space on both sides for its destination.
    class InstructionFixture
    {
      public:
        explicit InstructionFixture(InstructionBytes instruction)
        {
            m_bytes.fill(0xCC);
            // If an unsupported operand were read as a displacement, these zeroes keep the result inside the array.
            std::fill_n(at(0), 8, std::uint8_t{0});
            std::copy(instruction.begin(), instruction.end(), at(0));
        }

        // The offset is from the first byte of the instruction, including any prefix.
        auto at(std::ptrdiff_t offset) -> std::uint8_t*
        {
            return m_bytes.data() + 256 + offset;
        }

      private:
        // The instruction is aligned, which leaves its displacement unaligned.
        alignas(8) std::array<std::uint8_t, 512> m_bytes{};
    };

    auto check_destination(const std::string& name, InstructionDecoder decode, InstructionBytes instruction, std::ptrdiff_t expected_offset) -> void
    {
        InstructionFixture fixture{instruction};
        check(name, [&] {
            return decode(fixture.at(0)) == fixture.at(expected_offset);
        });
    }

    // For instructions that read their destination from a pointer in memory. None of the pointers are aligned.
    auto check_indirect_destination(const std::string& name, InstructionDecoder decode, InstructionBytes instruction, std::ptrdiff_t pointer_offset) -> void
    {
        InstructionFixture fixture{instruction};
        std::uint8_t* const destination = fixture.at(100);
        std::memcpy(fixture.at(pointer_offset), &destination, sizeof(destination));
        check(name, [&] {
            return decode(fixture.at(0)) == destination;
        });
    }

    auto check_not_decoded(const std::string& name, InstructionDecoder decode, InstructionBytes instruction) -> void
    {
        InstructionFixture fixture{instruction};
        check(name, [&] {
            return decode(fixture.at(0)) == nullptr;
        });
    }

    auto run_instruction_tests() -> void
    {
        using namespace RC::Helper::ASM;

        constexpr InstructionDecoder lea = resolve_lea<std::uint8_t*>;
        constexpr InstructionDecoder mov = resolve_mov<std::uint8_t*>;

        check("unused opcodes don't match", [] {
            const std::uint8_t zeroes[]{0x00, 0x00};
            const std::uint8_t prefixed_zero[]{0x48, 0x00};
            for (int32_t i = 0; i < MAX_INSTRUCTIONS; ++i)
            {
                const auto instruction = static_cast<Instruction>(i);
                if (is_instr(zeroes, instruction).is_verified || is_instr(prefixed_zero, instruction).is_verified)
                {
                    return false;
                }
            }
            return true;
        });
        check("invalid instruction indices don't match", [] {
            const std::uint8_t call[]{0xE8, 0x00, 0x00, 0x00, 0x00};
            return !is_instr(call, MAX_INSTRUCTIONS).is_verified && !is_instr(call, static_cast<Instruction>(MAX_INSTRUCTIONS + 1)).is_verified &&
                   !is_instr(call, static_cast<Instruction>(-1)).is_verified;
        });
        check("prefix is reported", [] {
            const std::uint8_t plain[]{0x8B, 0x05};
            const std::uint8_t prefixed[]{0x48, 0x8B, 0x05};
            const auto plain_info = is_instr(plain, INSTR_MOV);
            const auto prefixed_info = is_instr(prefixed, INSTR_MOV);
            return plain_info.is_verified && !plain_info.has_rex_prefix && prefixed_info.is_verified && prefixed_info.has_rex_prefix;
        });
        check("indirect call and jump are told apart", [] {
            const std::uint8_t call[]{0xFF, 0x15};
            const std::uint8_t jump[]{0xFF, 0x25};
            return is_instr(call, INSTR_DIRECT_ADDR_CALL).is_verified && !is_instr(call, INSTR_INDIRECT_OFFSET_JMP).is_verified &&
                   is_instr(jump, INSTR_INDIRECT_OFFSET_JMP).is_verified && !is_instr(jump, INSTR_DIRECT_ADDR_CALL).is_verified;
        });

        check_destination("call forward", follow_call, {0xE8, 0x04, 0x00, 0x00, 0x00}, 9);
        check_destination("call backward", follow_call, {0xE8, 0xF6, 0xFF, 0xFF, 0xFF}, -5);
        check_destination("call next instruction", follow_call, {0xE8, 0x00, 0x00, 0x00, 0x00}, 5);
        check_destination("call with prefix", follow_call, {0x48, 0xE8, 0x04, 0x00, 0x00, 0x00}, 10);

        check_destination("near jump forward", follow_jmp, {0xE9, 0x04, 0x00, 0x00, 0x00}, 9);
        check_destination("near jump backward", follow_jmp, {0xE9, 0xF6, 0xFF, 0xFF, 0xFF}, -5);
        check_destination("near jump to next instruction", follow_jmp, {0xE9, 0x00, 0x00, 0x00, 0x00}, 5);
        check_destination("near jump with prefix", follow_jmp, {0x48, 0xE9, 0x04, 0x00, 0x00, 0x00}, 10);

        check_destination("short jump forward", follow_jmp, {0xEB, 0x7F}, 129);
        check_destination("short jump backward", follow_jmp, {0xEB, 0x80}, -126);
        check_destination("short jump to next instruction", follow_jmp, {0xEB, 0x00}, 2);
        check_destination("short jump with prefix", follow_jmp, {0x48, 0xEB, 0x04}, 7);
        check("short jump at the end of its storage", [] {
            // This jumps to itself. Address Sanitizer reports any read past the second byte.
            std::vector<std::uint8_t> code{0xEB, 0xFE};
            return follow_jmp(code.data()) == code.data();
        });

        check_indirect_destination("indirect call forward", follow_call, {0xFF, 0x15, 0x05, 0x00, 0x00, 0x00}, 11);
        check_indirect_destination("indirect call backward", follow_call, {0xFF, 0x15, 0xE0, 0xFF, 0xFF, 0xFF}, -26);
        check_indirect_destination("indirect call with prefix", follow_call, {0x48, 0xFF, 0x15, 0x05, 0x00, 0x00, 0x00}, 12);
        check_indirect_destination("indirect jump forward", follow_jmp, {0xFF, 0x25, 0x05, 0x00, 0x00, 0x00}, 11);
        check_indirect_destination("indirect jump backward", follow_jmp, {0xFF, 0x25, 0xE0, 0xFF, 0xFF, 0xFF}, -26);
        check_indirect_destination("indirect jump with prefix", follow_jmp, {0x48, 0xFF, 0x25, 0x05, 0x00, 0x00, 0x00}, 12);

        check_not_decoded("follow_call: zero", follow_call, {0x00});
        check_not_decoded("follow_call: prefix and zero", follow_call, {0x48, 0x00});
        check_not_decoded("follow_call: near jump", follow_call, {0xE9});
        check_not_decoded("follow_call: jmp [rip]", follow_call, {0xFF, 0x25});
        check_not_decoded("follow_call: inc [rip]", follow_call, {0xFF, 0x05});
        check_not_decoded("follow_call: far call [rip]", follow_call, {0xFF, 0x1D});
        check_not_decoded("follow_call: push [rip]", follow_call, {0xFF, 0x35});
        check_not_decoded("follow_call: call rax", follow_call, {0xFF, 0xD0});
        check_not_decoded("follow_call: call rbp", follow_call, {0xFF, 0xD5});
        check_not_decoded("follow_call: call [rax]", follow_call, {0xFF, 0x10});
        check_not_decoded("follow_call: call [rbp + 8]", follow_call, {0xFF, 0x55, 0x08});
        check_not_decoded("follow_call: call [rbp + 32-bit 8]", follow_call, {0xFF, 0x95, 0x08, 0x00, 0x00, 0x00});
        check_not_decoded("follow_call: call [absolute 0]", follow_call, {0xFF, 0x14, 0x25, 0x00, 0x00, 0x00, 0x00});

        check_not_decoded("follow_jmp: zero", follow_jmp, {0x00});
        check_not_decoded("follow_jmp: prefix and zero", follow_jmp, {0x48, 0x00});
        check_not_decoded("follow_jmp: call", follow_jmp, {0xE8});
        check_not_decoded("follow_jmp: call [rip]", follow_jmp, {0xFF, 0x15});
        check_not_decoded("follow_jmp: far jmp [rip]", follow_jmp, {0xFF, 0x2D});
        check_not_decoded("follow_jmp: push [rip]", follow_jmp, {0xFF, 0x35});
        check_not_decoded("follow_jmp: jmp rax", follow_jmp, {0xFF, 0xE0});
        check_not_decoded("follow_jmp: jmp rbp", follow_jmp, {0xFF, 0xE5});
        check_not_decoded("follow_jmp: jmp [rax]", follow_jmp, {0xFF, 0x20});
        check_not_decoded("follow_jmp: jmp [rbp + 8]", follow_jmp, {0xFF, 0x65, 0x08});
        check_not_decoded("follow_jmp: jmp [rbp + 32-bit 8]", follow_jmp, {0xFF, 0xA5, 0x08, 0x00, 0x00, 0x00});
        check_not_decoded("follow_jmp: jmp [absolute 0]", follow_jmp, {0xFF, 0x24, 0x25, 0x00, 0x00, 0x00, 0x00});

        check_destination("lea eax, [rip + 5]", lea, {0x8D, 0x05, 0x05, 0x00, 0x00, 0x00}, 11);
        check_destination("lea rdi, [rip - 32]", lea, {0x48, 0x8D, 0x3D, 0xE0, 0xFF, 0xFF, 0xFF}, -25);
        check_not_decoded("resolve_lea: zero", lea, {0x00});
        check_not_decoded("resolve_lea: prefix and zero", lea, {0x48, 0x00});
        check_not_decoded("resolve_lea: [rax]", lea, {0x48, 0x8D, 0x00});
        check_not_decoded("resolve_lea: [rbp + 8]", lea, {0x48, 0x8D, 0x45, 0x08});
        check_not_decoded("resolve_lea: [rbp + 32-bit 8]", lea, {0x48, 0x8D, 0x85, 0x08, 0x00, 0x00, 0x00});
        check_not_decoded("resolve_lea: [rsp + 8]", lea, {0x48, 0x8D, 0x44, 0x24, 0x08});

        check_destination("mov eax, [rip + 5]", mov, {0x8B, 0x05, 0x05, 0x00, 0x00, 0x00}, 11);
        check_destination("mov rdi, [rip - 32]", mov, {0x48, 0x8B, 0x3D, 0xE0, 0xFF, 0xFF, 0xFF}, -25);
        check_not_decoded("resolve_mov: zero", mov, {0x00});
        check_not_decoded("resolve_mov: prefix and zero", mov, {0x48, 0x00});
        check_not_decoded("resolve_mov: rbp", mov, {0x48, 0x8B, 0xC5});
        check_not_decoded("resolve_mov: [rax]", mov, {0x48, 0x8B, 0x00});
        check_not_decoded("resolve_mov: [rbp + 8]", mov, {0x48, 0x8B, 0x45, 0x08});
        check_not_decoded("resolve_mov: [rbp + 32-bit 8]", mov, {0x48, 0x8B, 0x85, 0x08, 0x00, 0x00, 0x00});
        check_not_decoded("resolve_mov: [absolute 0]", mov, {0x48, 0x8B, 0x04, 0x25, 0x00, 0x00, 0x00, 0x00});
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
    run_format_length_tests();

    int value = 42;

    check("ptr_cast", [&] {
        return RC::Helper::Casting::ptr_cast<int*>(&value) == &value;
    });
    check("ptr_cast_deref", [&] {
        return RC::Helper::Casting::ptr_cast_deref<int>(&value) == 42;
    });
    run_checked_read_tests();
    run_integer_tests();
    run_instruction_tests();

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
