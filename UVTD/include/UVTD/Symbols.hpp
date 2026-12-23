#pragma once

#include <format>
#include <functional>
#include <map>
#include <unordered_map>
#include <vector>

#include <File/File.hpp>
#include <UVTD/PDBNameInfo.hpp>

#include <PDB_DBIStream.h>
#include <PDB_RawFile.h>
#include <PDB_TPIStream.h>

namespace RC::UVTD
{

    struct DumpSettings
    {
        bool should_dump_vtable{};
        bool should_dump_member_vars{};
        bool should_dump_sol_bindings{};
    };

    enum class ValidForVTable
    {
        No = 0,
        Yes = 1
    };
    enum class ValidForMemberVars
    {
        No = 0,
        Yes = 1
    };

    struct SymbolNameInfo
    {
        ValidForVTable valid_for_vtable{};
        ValidForMemberVars valid_for_member_vars{};

        explicit SymbolNameInfo(ValidForVTable valid_for_vtable, ValidForMemberVars valid_for_member_vars)
            : valid_for_vtable(valid_for_vtable), valid_for_member_vars(valid_for_member_vars)
        {
        }
    };

    // Stores type information for a specific UE version
    struct VersionedType
    {
        File::StringType type;
        uint32_t size{};
        int32_t major_version{};
        int32_t minor_version{};

        // Bitfield info for this version
        bool is_bitfield{false};
        uint8_t bit_position{0};
        uint8_t bit_length{0};
    };

    struct MemberVariable
    {
        File::StringType type;
        File::StringType name;
        int32_t offset;
        uint32_t type_index{};
        uint32_t size{};

        // Bitfield information (only valid when is_bitfield is true)
        bool is_bitfield{false};
        uint8_t bit_position{0};  // Bit offset within the storage unit
        uint8_t bit_length{0};    // Number of bits in this bitfield

        // Track types that differ across versions
        // Key is "Major_Minor" (e.g., "4_27", "5_01")
        // Only populated when type changes are detected during join
        std::map<File::StringType, VersionedType> types_by_version{};

        // Check if this member has version-specific type changes
        bool has_type_changes() const { return !types_by_version.empty(); }
    };

    struct FunctionParam
    {
        File::StringType type;

        auto to_string() const -> File::StringType
        {
            return std::format(STR("{}"), type);
        }
    };

    struct MethodQualifiers
    {
        bool is_const = false;
        bool is_volatile = false;
        bool is_lvalue_ref = false; // &
        bool is_rvalue_ref = false; // &&

        auto to_string() const -> File::StringType
        {
            File::StringType result;

            // CV-qualifiers
            if (is_const && is_volatile)
            {
                result = STR("const volatile");
            }
            else if (is_const)
            {
                result = STR("const");
            }
            else if (is_volatile)
            {
                result = STR("volatile");
            }

            // Ref-qualifiers
            if (is_lvalue_ref)
            {
                if (!result.empty()) result += STR(" ");
                result += STR("&");
            }
            else if (is_rvalue_ref)
            {
                if (!result.empty()) result += STR(" ");
                result += STR("&&");
            }

            return result;
        }
    };

    struct MethodSignature
    {
        File::StringType return_type;
        File::StringType name;
        std::vector<FunctionParam> params;
        MethodQualifiers qualifiers;

        auto to_string() const -> File::StringType
        {
            File::StringType params_string{};

            for (size_t i = 0; i < params.size(); i++)
            {
                bool should_add_comma = i < params.size() - 1;
                params_string.append(std::format(STR("{}{}"), params[i].to_string(), should_add_comma ? STR(", ") : STR("")));
            }

            File::StringType qual_string = qualifiers.to_string();
            if (!qual_string.empty())
            {
                qual_string = STR(" ") + qual_string;
            }

            return std::format(STR("{} {}({}){}"), return_type, name, params_string, qual_string);
        }
    };

    struct MethodBody
    {
        File::StringType name;
        // Plain (unmangled) base name. Emitted as an extra VTableLayoutMap entry when it is
        // unambiguous within the class, so old call sites and user inis keep working.
        File::StringType alias;
        MethodSignature signature;
        uint32_t offset;
        bool is_overload;
    };

    struct Class
    {
        File::StringType class_name;
        File::StringType class_name_clean;
        std::map<uint32_t, MethodBody> functions;
        std::vector<MemberVariable> variables;
        uint32_t total_size{};  // Track total class size
        uint32_t last_virtual_offset{};
        ValidForVTable valid_for_vtable{ValidForVTable::No};
        ValidForMemberVars valid_for_member_vars{ValidForMemberVars::No};
    };

    class Symbols
    {
    public:
        struct EnumEntry
        {
            File::StringType name;
            File::StringType name_clean;
            std::map<File::StringType, MemberVariable> variables;
        };

        enum class ClassInheritanceModel
        {
            Single,
            Multiple,
            Virtual
        };

      public:
        std::filesystem::path pdb_file_path;
        File::Handle pdb_file_handle;
        std::span<uint8_t> pdb_file_map;

        PDB::RawFile pdb_file;
        PDB::DBIStream dbi_stream;
        bool is_425_plus;

    private:
        PDB::CodeView::DBI::CPUType m_machine_type{PDB::CodeView::DBI::CPUType::X64};
        PDBNameInfo m_pdb_name_info{};

    public:
        std::unordered_map<File::StringType, EnumEntry> enum_entries;
        std::unordered_map<File::StringType, Class> class_entries;
        // Cache keys are raw TPI type indices, which are only meaningful within a single PDB.
        // type_size_cache_source tracks which PDB the caches belong to so they can be invalidated
        // when a different PDB is opened; entries must never survive across PDBs.
        static inline std::unordered_map<uint32_t, uint32_t> type_size_cache;
        static inline std::filesystem::path type_size_cache_source;

        // Clears every cache keyed by PDB-local data (type sizes, complete-type name index)
        auto static clear_per_pdb_caches() -> void;


        Symbols() = delete;

        explicit Symbols(std::filesystem::path pdb_file_path);

        Symbols(const Symbols& other);

        Symbols& operator=(const Symbols& other);

      public:
        auto get_or_create_enum_entry(const File::StringType& symbol_name, const File::StringType& symbol_name_clean) -> EnumEntry&;

        auto generate_method_signature(const PDB::TPIStream& tpi_stream, const PDB::CodeView::TPI::Record* function_record, File::StringType method_name)
                -> MethodSignature;

      public:
        auto static get_type_name(const PDB::TPIStream& tpi_stream, uint32_t record_index, bool check_valid = false, bool is_64bit = true) -> File::StringType;

        // Rewrites UE container spellings into their public template form.
        auto static normalize_container_type_name(File::StringType name) -> File::StringType;

        // Bitfield info extraction
        struct BitfieldInfo
        {
            bool is_bitfield{false};
            uint8_t bit_position{0};
            uint8_t bit_length{0};
        };
        auto static get_bitfield_info(const PDB::TPIStream& tpi_stream, uint32_t record_index) -> BitfieldInfo;
        auto static read_numeric(const uint8_t*& data) -> uint64_t;
        auto static get_numeric_leaf_size(const uint8_t* data) -> uint32_t;
        auto static get_field_record_size(const PDB::CodeView::TPI::FieldList* field) -> uint32_t;
        // Walks every sub-record of an LF_FIELDLIST at true record boundaries,
        // skipping alignment padding and following LF_INDEX continuation lists
        auto static for_each_field(const PDB::TPIStream& tpi_stream,
                                   const PDB::CodeView::TPI::Record* field_list_record,
                                   const std::function<void(const PDB::CodeView::TPI::FieldList*)>& callback) -> void;
        auto static get_type_size_impl(const PDB::TPIStream& tpi_stream, uint32_t record_index, bool is_64bit = true) -> uint32_t;
        auto static get_type_size(const PDB::TPIStream& tpi_stream, uint32_t record_index, bool is_64bit = true) -> uint32_t;
        auto static get_method_name(const PDB::CodeView::TPI::FieldList* method_record) -> File::StringType;
        auto static get_class_inheritance_model(const PDB::TPIStream& tpi_stream, uint32_t class_type_index) -> ClassInheritanceModel;
        // Existing method for backward compatibility
        auto static get_leaf_name(const char* data, PDB::CodeView::TPI::TypeRecordKind kind) -> File::StringType;

        // New overload that takes class name for context-aware name mapping
        auto static get_leaf_name(const File::StringType& class_name, const char* data, PDB::CodeView::TPI::TypeRecordKind kind) -> File::StringType;

        auto static clean_name(File::StringType name) -> File::StringType;

        auto static is_virtual(PDB::CodeView::TPI::MemberAttributes attributes) -> bool;
        auto is_x64() const -> bool;
        auto is_x86() const -> bool;

        // PDB name info accessor
        auto get_pdb_name_info() const -> const PDBNameInfo& { return m_pdb_name_info; }

      private:
        auto setup_symbol_loader() -> void;
    };
} // namespace RC::UVTD