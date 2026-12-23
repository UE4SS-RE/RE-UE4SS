#pragma once

#include <unordered_map>
#include <unordered_set>

#include <File/File.hpp>
#include <UVTD/Helpers.hpp>
#include <UVTD/Symbols.hpp>
#include <UVTD/TypeContainer.hpp>

namespace RC::UVTD
{
    class MemberVarsDumper
    {
      private:
        Symbols symbols;
        TypeContainer type_container;

      public:
        MemberVarsDumper() = delete;
        explicit MemberVarsDumper(Symbols symbols) : symbols(std::move(symbols))
        {
        }

      private:
        auto process_class(const PDB::TPIStream& tpi_stream,
                           const PDB::CodeView::TPI::Record* class_record,
                           const File::StringType& class_name,
                           const SymbolNameInfo& name_info) -> void;
        auto process_member(const PDB::TPIStream& tpi_stream, const PDB::CodeView::TPI::FieldList* field_record, Class& class_entry) -> void;

      private:
        auto dump_member_variable_layouts(std::unordered_map<File::StringType, SymbolNameInfo>& names) -> void;

      public:
        auto generate_code() -> void;
        auto generate_files() -> void;

        // With a baseline, the default setters only contain what differs from it. The ini template is always complete.
        // Returns the clean names of the classes that got a default setter file.
        static auto generate_files(const TypeContainer& type_container,
                                   const PDBNameInfo& pdb_info,
                                   TargetPlatform platform,
                                   const TypeContainer* baseline = nullptr) -> std::unordered_set<File::StringType>;

      public:
        auto get_type_container() const -> const TypeContainer&
        {
            return type_container;
        }

      public:
        static auto output_cleanup() -> void;
    };
} // namespace RC::UVTD