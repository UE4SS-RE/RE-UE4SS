#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <File/File.hpp>

namespace RC::UVTD
{
    // The DWARF tags that UVTD looks at.
    enum class DwarfTag : uint16_t
    {
        Null = 0x00,
        ArrayType = 0x01,
        ClassType = 0x02,
        EnumerationType = 0x04,
        FormalParameter = 0x05,
        Member = 0x0d,
        PointerType = 0x0f,
        ReferenceType = 0x10,
        StructureType = 0x13,
        SubroutineType = 0x15,
        Typedef = 0x16,
        UnionType = 0x17,
        UnspecifiedParameters = 0x18,
        Inheritance = 0x1c,
        PtrToMemberType = 0x1f,
        SubrangeType = 0x21,
        BaseType = 0x24,
        ConstType = 0x26,
        Subprogram = 0x2e,
        VolatileType = 0x35,
        RestrictType = 0x37,
        Namespace = 0x39,
        UnspecifiedType = 0x3b,
        RvalueReferenceType = 0x42,
        TemplateAlias = 0x43,
        AtomicType = 0x47,
    };

    // One debugging information entry, with only the attributes that UVTD needs.
    struct DwarfDie
    {
        uint64_t offset{};
        // Offset of the entry that follows this one, which is the first child when has_children is set.
        uint64_t next{};
        uint64_t sibling{};
        size_t unit{};
        DwarfTag tag{DwarfTag::Null};
        bool has_children{};

        std::string_view name{};
        uint64_t type{};
        uint64_t specification{};
        uint64_t containing_type{};

        std::optional<uint64_t> byte_size{};
        std::optional<uint64_t> bit_size{};
        std::optional<uint64_t> bit_offset{};
        std::optional<uint64_t> data_bit_offset{};
        std::optional<uint64_t> member_location{};
        std::optional<uint64_t> element_count{};
        std::optional<uint64_t> upper_bound{};
        std::optional<uint64_t> vtable_slot{};

        bool is_declaration{};
        bool is_external{};
        bool is_artificial{};
        bool is_virtual{};
        bool is_lvalue_ref_qualified{};
        bool is_rvalue_ref_qualified{};
        bool has_split_unit{};

        auto is_class() const -> bool
        {
            return tag == DwarfTag::ClassType || tag == DwarfTag::StructureType || tag == DwarfTag::UnionType;
        }

        auto is_definition() const -> bool
        {
            return !is_declaration && byte_size.has_value();
        }
    };

    // Reads types out of the DWARF sections of a linked 64-bit little endian ELF file.
    // Supports DWARF 2 to 5.
    class DwarfReader
    {
      public:
        using ClassCallback = std::function<void(const DwarfDie& die, const std::string& qualified_scope)>;

      private:
        struct Attribute
        {
            uint16_t name{};
            uint16_t form{};
            int64_t implicit_value{};
        };

        struct Abbreviation
        {
            DwarfTag tag{};
            bool has_children{};
            uint32_t first_attribute{};
            uint32_t attribute_count{};
        };

        struct AbbreviationTable
        {
            std::unordered_map<uint64_t, Abbreviation> entries{};
            std::vector<Attribute> attributes{};
        };

        struct Scope
        {
            uint64_t start{};
            uint64_t end{};
            size_t parent{};
            std::string_view name{};
            DwarfTag tag{};
        };

        struct Unit
        {
            uint64_t start{};
            uint64_t end{};
            uint64_t first_die{};
            uint16_t version{};
            uint8_t address_size{};
            uint8_t offset_size{};
            uint64_t str_offsets_base{};
            const AbbreviationTable* abbreviations{};
            bool scopes_built{};
            std::vector<Scope> scopes{};
        };

        struct Value
        {
            enum class Kind
            {
                None,
                Constant,
                Reference,
                String,
                Block,
            };
            Kind kind{Kind::None};
            uint64_t constant{};
            std::string_view string{};
            std::span<const uint8_t> block{};
        };

        class Cursor;

        static constexpr size_t no_scope = static_cast<size_t>(-1);

        std::filesystem::path m_path{};
        File::Handle m_file{};
        std::span<uint8_t> m_map{};

        std::span<const uint8_t> m_info{};
        std::span<const uint8_t> m_abbrev{};
        std::span<const uint8_t> m_str{};
        std::span<const uint8_t> m_line_str{};
        std::span<const uint8_t> m_str_offsets{};

        std::map<uint64_t, AbbreviationTable> m_abbreviation_tables{};
        std::vector<Unit> m_units{};

        // Class definitions by the hash of their qualified name.
        // Used to find the definition when a unit only has a declaration.
        std::unordered_map<uint64_t, uint64_t> m_definitions{};

      public:
        explicit DwarfReader(const std::filesystem::path& path);
        DwarfReader(const DwarfReader&) = delete;
        DwarfReader& operator=(const DwarfReader&) = delete;

      public:
        // Walks the whole file once and calls the callback for every named class definition.
        // Must run before resolve_definition, because it also builds the definition index.
        auto for_each_class_definition(const ClassCallback& callback) -> void;

        auto read_die(uint64_t offset) const -> DwarfDie;
        auto for_each_child(const DwarfDie& parent, const std::function<void(const DwarfDie&)>& callback) const -> void;

        // Returns the full definition of a declared class, or the entry itself if there is none.
        auto resolve_definition(const DwarfDie& die) -> DwarfDie;

        // Follows typedefs, cv-qualifiers and similar wrappers down to the real type.
        // Returns nothing for void.
        auto strip_wrappers(uint64_t type_offset) const -> std::optional<DwarfDie>;

        auto get_type_size(uint64_t type_offset) -> uint32_t;

        // The names of the namespaces and classes around an entry, outermost first.
        auto get_enclosing_names(const DwarfDie& die) -> std::vector<std::string_view>;

      private:
        auto load_sections() -> void;
        auto load_units() -> void;
        auto get_abbreviations(uint64_t offset) -> const AbbreviationTable*;
        auto find_unit(uint64_t offset) const -> size_t;
        auto read_die(size_t unit_index, uint64_t offset) const -> DwarfDie;
        auto read_value(const Unit& unit, Cursor& cursor, uint16_t form, int64_t implicit_value) const -> Value;
        auto read_string(std::span<const uint8_t> section, uint64_t offset) const -> std::string_view;
        auto read_indexed_string(const Unit& unit, uint64_t index) const -> std::string_view;
        auto build_scopes(Unit& unit, size_t unit_index) -> void;
        [[noreturn]] auto fail(const std::string& message) const -> void;
    };
} // namespace RC::UVTD
