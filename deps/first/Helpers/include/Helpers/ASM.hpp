#pragma once

#include <array>
#include <cstdint>
#include <cstring>

namespace RC::Helper::ASM
{
    namespace Internal
    {
        // Instruction bytes and the pointers they refer to can be unaligned, so they must be copied
        template <typename T>
        inline auto read_unaligned(const uint8_t* address) -> T
        {
            T value;
            std::memcpy(&value, address, sizeof(value));
            return value;
        }

        // The ModR/M byte follows the opcode. RIP-relative operands have a mod field of 0 and an r/m field of 5
        inline auto is_rip_relative(uint8_t mod_rm) -> bool
        {
            return (mod_rm & 0xC7) == 0x05;
        }
    } // namespace Internal

    enum Instruction : int32_t
    {
        INSTR_LEA,
        INSTR_MOV,
        INSTR_CALL,
        INSTR_DIRECT_ADDR_CALL,
        INSTR_JMP,
        INSTR_INDIRECT_OFFSET_JMP,

        MAX_INSTRUCTIONS,
    };

    inline auto operator>(Instruction lhs, size_t rhs) -> bool
    {
        static_assert(sizeof(lhs) <= sizeof(rhs));
        return static_cast<size_t>(lhs) > rhs;
    }

    constexpr inline static int32_t rex_prefix = 0x48;

    struct OpCodeInfo
    {
        // Whether is_instr has successfully identified this opcode
        bool is_verified{};
        bool has_rex_prefix{};
    };

    inline static std::array<std::array<int32_t, 5>, MAX_INSTRUCTIONS> asm_instructions{{// LEA
                                                                                         {0x8D},

                                                                                         // MOV
                                                                                         {0x8B},

                                                                                         // CALL
                                                                                         {0xE8},

                                                                                         // INSTR_DIRECT_ADDR_CALL
                                                                                         {0xFF},

                                                                                         // JMP
                                                                                         {0xE9, 0xEB},

                                                                                         // INSTR_INDIRECT_OFFSET_JMP
                                                                                         {0xFF}}};

    inline auto is_instr(const uint8_t* instr_ptr, Instruction instr) -> OpCodeInfo
    {
        OpCodeInfo opi{};

        if (!instr_ptr)
        {
            return opi;
        }
        // Negative values become large positive ones
        if (static_cast<size_t>(instr) >= asm_instructions.size())
        {
            return opi;
        }

        for (int i : asm_instructions[static_cast<size_t>(instr)])
        {
            // Unused entries are zero
            if (i == 0)
            {
                break;
            }
            if (*instr_ptr == i || (*instr_ptr == rex_prefix && *(instr_ptr + 1) == i))
            {
                if (i == 0xFF)
                {
                    // Several instructions share this opcode. The reg field of the ModR/M byte is 2 for a call and 4 for a jump
                    const uint8_t mod_rm = *(instr_ptr + (*instr_ptr == rex_prefix ? 2 : 1));
                    const int expected_reg = instr == INSTR_DIRECT_ADDR_CALL ? 2 : 4;
                    if (((mod_rm >> 3) & 7) != expected_reg)
                    {
                        return opi;
                    }
                }

                opi.is_verified = true;
                if (*instr_ptr == rex_prefix)
                {
                    opi.has_rex_prefix = true;
                }
                return opi;
            }
        }

        return opi;
    }

    // Returns a pointer to the destination of a call instruction
    inline auto follow_call(uint8_t* instr_ptr) -> uint8_t*
    {
        if (auto opi = is_instr(instr_ptr, INSTR_CALL); opi.is_verified)
        {
            constexpr int8_t instr_size = 0x5;
            if (opi.has_rex_prefix)
            {
                ++instr_ptr;
            }

            uint8_t* next_instr = instr_ptr + instr_size;
            int32_t offset = Internal::read_unaligned<int32_t>(instr_ptr + 0x1);
            return next_instr + offset;
        }

        if (auto opi = is_instr(instr_ptr, INSTR_DIRECT_ADDR_CALL); opi.is_verified)
        {
            constexpr int8_t instr_size = 0x6;
            if (opi.has_rex_prefix)
            {
                ++instr_ptr;
            }

            if (!Internal::is_rip_relative(*(instr_ptr + 0x1)))
            {
                return nullptr;
            }

            uint8_t* next_instr = instr_ptr + instr_size;
            int32_t offset = Internal::read_unaligned<int32_t>(instr_ptr + 0x2);
            return Internal::read_unaligned<uint8_t*>(next_instr + offset);
        }
        else
        {
            return nullptr;
        }
    }

    inline auto follow_jmp(uint8_t* instr_ptr) -> uint8_t*
    {
        if (auto opi = is_instr(instr_ptr, INSTR_JMP); opi.is_verified)
        {
            constexpr int8_t instr_size = 0x5;
            if (opi.has_rex_prefix)
            {
                ++instr_ptr;
            }

            if (*instr_ptr == 0xEB)
            {
                // Short jump, with an 8-bit offset
                constexpr int8_t short_instr_size = 0x2;
                return instr_ptr + Internal::read_unaligned<int8_t>(instr_ptr + 0x1) + short_instr_size;
            }

            int32_t offset = Internal::read_unaligned<int32_t>(instr_ptr + 0x1);
            return instr_ptr + offset + instr_size;
        }

        if (auto opi = is_instr(instr_ptr, INSTR_INDIRECT_OFFSET_JMP); opi.is_verified)
        {
            // Example w/ REX:
            // 48 FF 25 41 BF 23 00

            constexpr int8_t instr_size = 0x6;
            if (opi.has_rex_prefix)
            {
                ++instr_ptr;
            }

            if (!Internal::is_rip_relative(*(instr_ptr + 0x1)))
            {
                return nullptr;
            }

            int32_t offset = Internal::read_unaligned<int32_t>(instr_ptr + 0x2);
            return Internal::read_unaligned<uint8_t*>(instr_ptr + offset + instr_size);
        }
        else
        {
            return nullptr;
        }
    }

    template <typename LoadedType>
    inline auto resolve_lea(uint8_t* instr_ptr) -> LoadedType
    {
        if (auto opi = is_instr(instr_ptr, INSTR_LEA); opi.is_verified)
        {
            constexpr int8_t instr_size = 0x6;
            if (opi.has_rex_prefix)
            {
                ++instr_ptr;
            }

            if (!Internal::is_rip_relative(*(instr_ptr + 0x1)))
            {
                return nullptr;
            }

            uint8_t* next_instr = instr_ptr + instr_size;
            int32_t offset = Internal::read_unaligned<int32_t>(instr_ptr + 0x2);

            return static_cast<LoadedType>(static_cast<void*>(next_instr + offset));
        }
        else
        {
            return nullptr;
        }
    }

    template <typename LoadedType>
    inline auto resolve_mov(uint8_t* instr_ptr) -> LoadedType
    {
        if (auto opi = is_instr(instr_ptr, INSTR_MOV); opi.is_verified)
        {
            // Size without the REX prefix
            constexpr int8_t instr_size = 0x6;
            if (opi.has_rex_prefix)
            {
                ++instr_ptr;
            }

            if (!Internal::is_rip_relative(*(instr_ptr + 0x1)))
            {
                return nullptr;
            }

            uint8_t* next_instr = instr_ptr + instr_size;
            int32_t offset = Internal::read_unaligned<int32_t>(instr_ptr + 0x2);

            return static_cast<LoadedType>(static_cast<void*>(next_instr + offset));
        }
        else
        {
            return nullptr;
        }
    }
} // namespace RC::Helper::ASM
