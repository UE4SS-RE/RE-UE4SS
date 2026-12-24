#pragma once

#include <filesystem>
#include <optional>
#include <unordered_map>
#include <unordered_set>

#include <File/File.hpp>
#include <UVTD/DwarfReader.hpp>
#include <UVTD/PDBNameInfo.hpp>
#include <UVTD/Symbols.hpp>
#include <UVTD/TypeContainer.hpp>

namespace RC::UVTD
{
    // What the Linux build of one engine version needs from the generated files.
    struct LinuxLayout
    {
        TypeContainer type_container{};
        // Clean names of the classes with a member file, which only exists when something differs from Windows.
        std::unordered_set<File::StringType> member_files{};
    };

    // Fills the same model as VTableDumper and MemberVarsDumper, but from the DWARF of a Linux build.
    // Types are spelled the way the PDB code spells them, so both platforms end up with the same map keys.
    class DwarfDumper
    {
      private:
        DwarfReader m_reader;
        PDBNameInfo m_name_info;
        bool m_is_425_plus{};
        TypeContainer m_type_container{};

        std::unordered_map<uint64_t, uint32_t> m_slot_counts{};

        // Functions that only got a slot because they override a function from a secondary base.
        // MSVC gives these no slot in the primary vtable.
        std::unordered_map<File::StringType, std::unordered_set<File::StringType>> m_secondary_overrides{};

      public:
        DwarfDumper(const std::filesystem::path& path, const PDBNameInfo& name_info);

      public:
        auto generate_code(bool dump_vtable, bool dump_member_vars) -> void;

        // Logs every difference from the Windows layout, and warns about the ones that the ABI does not explain.
        auto compare_with_windows(const TypeContainer& windows) const -> void;

        auto get_type_container() const -> const TypeContainer&
        {
            return m_type_container;
        }

      private:
        auto process_vtable(const DwarfDie& class_die, Class& class_entry) -> void;
        auto process_members(const DwarfDie& class_die, Class& class_entry, uint32_t base_offset = 0) -> void;

        auto get_bases(const DwarfDie& class_die) -> std::vector<DwarfDie>;
        auto get_primary_base(const DwarfDie& class_die) -> std::optional<DwarfDie>;
        auto get_slot_count(const DwarfDie& class_die) -> uint32_t;
        auto get_destructor_slot(const DwarfDie& class_die) -> std::optional<uint32_t>;
        auto has_virtual_function(const DwarfDie& class_die, std::string_view name) -> bool;
        auto overrides_secondary_base(const DwarfDie& class_die, std::string_view name) -> bool;

        auto get_method_signature(const DwarfDie& method_die) -> MethodSignature;
        auto get_type_name(uint64_t type_offset, bool check_valid = false) -> File::StringType;
        auto get_function_type_name(const DwarfDie& function_die, bool check_valid, File::StringViewType member_of = {}) -> File::StringType;
        auto get_qualified_name(const DwarfDie& die) -> File::StringType;
    };
} // namespace RC::UVTD
