#define NOMINMAX

#include <format>
#include <numeric>
#include <stdexcept>
#include <thread>
#include <unordered_set>

#include <DynamicOutput/DynamicOutput.hpp>
#include <Helpers/String.hpp>
#include <Input/Handler.hpp>
#include <UVTD/Config.hpp>
#include <UVTD/ConfigUtil.hpp>
#include <UVTD/DwarfDumper.hpp>
#include <UVTD/ExceptionHandling.hpp>
#include <UVTD/Helpers.hpp>
#include <UVTD/PDBNameInfo.hpp>
#include <UVTD/MemberVarsDumper.hpp>
#include <UVTD/MemberVarsWrapperGenerator.hpp>
#include <UVTD/SolBindingsGenerator.hpp>
#include <UVTD/UVTD.hpp>
#include <UVTD/UnrealVirtualGenerator.hpp>
#include <UVTD/VTableDumper.hpp>

#include <Psapi.h>
#include <Windows.h>
#include <dbghelp.h>

#include <String/StringType.hpp>

namespace RC::UVTD
{
    bool processing_events{false};

    // Dumps the Linux build of an engine version, if one is configured.
    // Returns nothing when there is none or when it can't be read.
    static auto dump_linux_layout(const DumpSettings& dump_settings, const PDBNameInfo& pdb_info, const TypeContainer& windows_container)
            -> std::optional<LinuxLayout>
    {
        const auto& files = ConfigUtil::GetDwarfFilesToDump();
        const auto file = std::find_if(files.begin(), files.end(), [&](const std::filesystem::path& path) {
            return path.stem().wstring() == pdb_info.full_name;
        });
        if (file == files.end()) return std::nullopt;

        std::optional<LinuxLayout> layout{};
        TRY([&] {
            Output::send(STR("Dumping Linux layouts from '{}'\n"), file->wstring());

            DwarfDumper dumper{*file, pdb_info};
            dumper.generate_code(dump_settings.should_dump_vtable, dump_settings.should_dump_member_vars);
            dumper.compare_with_windows(windows_container);

            LinuxLayout result{.type_container = dumper.get_type_container()};
            if (dump_settings.should_dump_vtable)
            {
                VTableDumper::generate_files(result.type_container, pdb_info, TargetPlatform::Linux);
            }
            if (dump_settings.should_dump_member_vars)
            {
                result.member_files = MemberVarsDumper::generate_files(result.type_container, pdb_info, TargetPlatform::Linux, &windows_container);
            }
            layout = std::move(result);
        });
        return layout;
    }

    // The Linux layouts are generated together with the PDB of the same version, so a file without one is never read.
    static auto warn_about_unused_dwarf_files() -> void
    {
        for (const auto& file : ConfigUtil::GetDwarfFilesToDump())
        {
            const auto name = file.stem().wstring();
            const auto info = PDBNameInfo::parse(name);
            if (!info)
            {
                Output::send(STR("Warning: could not parse the version of '{}', skipping it\n"), file.wstring());
                continue;
            }
            if (info->suffix_count > 0)
            {
                Output::send(STR("Warning: Linux layouts with a suffix are not supported, skipping '{}'\n"), file.wstring());
                continue;
            }
            const auto& pdbs = ConfigUtil::GetPDBsToDump();
            const bool has_pdb = std::any_of(pdbs.begin(), pdbs.end(), [&](const std::filesystem::path& pdb) {
                return pdb.stem().wstring() == name;
            });
            if (!has_pdb) Output::send(STR("Warning: there is no {} PDB to compare '{}' with, skipping it\n"), name, file.wstring());
        }
    }

    auto main(DumpSettings dump_settings) -> void
    {
        UnrealVirtualGenerator::output_cleanup();

        if (dump_settings.should_dump_vtable) VTableDumper::output_cleanup();
        if (dump_settings.should_dump_member_vars) MemberVarsDumper::output_cleanup();
        if (dump_settings.should_dump_sol_bindings) SolBindingsGenerator::output_cleanup();
        if (dump_settings.should_dump_member_vars) MemberVarsWrapperGenerator::output_cleanup();

        TypeContainer shared_container{};

        // Use ConfigUtil instead of hardcoded list
        const auto& pdbs_to_dump = ConfigUtil::GetPDBsToDump();
        if (pdbs_to_dump.empty()) 
        {
            Output::send(STR("No PDBs configured to dump. Please check your pdbs_to_dump.json configuration.\n"));
            return;
        }

        warn_about_unused_dwarf_files();

        for (const std::filesystem::path& pdb : pdbs_to_dump)
        {
            TRY([&] {
                {
                    TypeContainer run_container{};

                    // Parse PDB name early so we can use it for version tracking
                    File::StringType pdb_stem = pdb.filename().stem().wstring();
                    auto pdb_info = PDBNameInfo::parse(pdb_stem);

                    if (dump_settings.should_dump_vtable)
                    {
                        Symbols symbols{pdb};

                        VTableDumper dumper{std::move(symbols)};
                        dumper.generate_code();
                        dumper.generate_files();

                        run_container.join(dumper.get_type_container());
                    }

                    if (dump_settings.should_dump_member_vars)
                    {
                        Symbols symbols{pdb};

                        MemberVarsDumper dumper{std::move(symbols)};
                        dumper.generate_code();
                        dumper.generate_files();

                        run_container.join(dumper.get_type_container());
                    }

                    if (dump_settings.should_dump_sol_bindings)
                    {
                        Symbols symbols{pdb};

                        SolBindingsGenerator generator{std::move(symbols)};
                        generator.generate_code();
                        generator.generate_files();
                    }

                    // Generate virtual files if PDB name was parsed
                    if (pdb_info.has_value())
                    {
                        std::optional<LinuxLayout> linux_layout{};
                        if (pdb_info->suffix_count == 0 && (dump_settings.should_dump_vtable || dump_settings.should_dump_member_vars))
                        {
                            linux_layout = dump_linux_layout(dump_settings, *pdb_info, run_container);
                        }

                        UnrealVirtualGenerator virtual_generator(*pdb_info, run_container, std::move(linux_layout));
                        virtual_generator.generate_files();

                        // Set the source PDB info on run_container before joining
                        run_container.set_source_pdb_info(*pdb_info);

                        // Use version-aware join to detect type changes
                        shared_container.join(run_container, *pdb_info);
                    }
                    else
                    {
                        Output::send(STR("Warning: Could not parse PDB name '{}' - skipping virtual generator\n"), pdb_stem);
                        // Fall back to non-version-aware join
                        shared_container.join(run_container);
                    }

                    Output::send(STR("Code generated.\n"));
                }
            });
        }

        if (dump_settings.should_dump_member_vars)
        {
            MemberVarsWrapperGenerator wrapper_generator{std::move(shared_container)};
            wrapper_generator.generate_files();

            Output::send(STR("Code generated.\n"));
        }

        Output::send(STR("All done.\n"));
    }
} // namespace RC::UVTD