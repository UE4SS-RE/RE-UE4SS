#pragma once

#include <optional>

#include <UVTD/DwarfDumper.hpp>
#include <UVTD/PDBNameInfo.hpp>
#include <UVTD/TypeContainer.hpp>

namespace RC::UVTD
{
    class UnrealVirtualGenerator
    {
      private:
        PDBNameInfo pdb_info;
        TypeContainer type_container;
        std::optional<LinuxLayout> linux_layout;

      public:
        UnrealVirtualGenerator() = delete;

        explicit UnrealVirtualGenerator(const PDBNameInfo& pdb_info, TypeContainer container, std::optional<LinuxLayout> linux_layout = {})
            : pdb_info(pdb_info), type_container(std::move(container)), linux_layout(std::move(linux_layout))
        {
        }

      public:
        auto generate_files() -> void;

      public:
        static auto output_cleanup() -> void;
    };
} // namespace RC::UVTD