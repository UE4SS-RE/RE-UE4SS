#include <algorithm>
#include <format>
#include <unordered_map>

#include <DynamicOutput/DynamicOutput.hpp>
#include <UVTD/ConfigUtil.hpp>
#include <UVTD/DwarfDumper.hpp>
#include <UVTD/Helpers.hpp>
#include <UVTD/VTableDumper.hpp>

namespace RC::UVTD
{
    namespace
    {
        constexpr uint32_t slot_size = 8;

        // The Itanium ABI gives a virtual destructor two slots.
        // They have their own names because neither can be called like the MSVC deleting destructor.
        constexpr File::StringViewType complete_destructor_name = STR("__completeDtor");
        constexpr File::StringViewType deleting_destructor_name = STR("__deletingDtor");

        auto trim(std::string_view text) -> std::string_view
        {
            while (!text.empty() && text.front() == ' ')
                text.remove_prefix(1);
            while (!text.empty() && text.back() == ' ')
                text.remove_suffix(1);
            return text;
        }

        auto remove_prefix(std::string_view& text, std::string_view prefix) -> bool
        {
            if (!text.starts_with(prefix)) return false;
            text = trim(text.substr(prefix.size()));
            return true;
        }

        auto remove_suffix(std::string_view& text, std::string_view suffix) -> bool
        {
            if (!text.ends_with(suffix)) return false;
            text = trim(text.substr(0, text.size() - suffix.size()));
            return true;
        }

        // Returns the position of the bracket that closes the one at the given position.
        auto find_closing(std::string_view text, size_t open) -> size_t
        {
            size_t depth = 0;
            for (size_t i = open; i < text.size(); ++i)
            {
                if (text[i] == '<' || text[i] == '(' || text[i] == '[')
                    ++depth;
                else if ((text[i] == '>' || text[i] == ')' || text[i] == ']') && --depth == 0)
                    return i;
            }
            return text.npos;
        }

        auto split_arguments(std::string_view text) -> std::vector<std::string_view>
        {
            std::vector<std::string_view> arguments{};
            size_t start = 0;
            size_t depth = 0;
            for (size_t i = 0; i < text.size(); ++i)
            {
                if (text[i] == '<' || text[i] == '(' || text[i] == '[')
                    ++depth;
                else if (text[i] == '>' || text[i] == ')' || text[i] == ']')
                    --depth;
                else if (text[i] == ',' && depth == 0)
                {
                    arguments.push_back(trim(text.substr(start, i - start)));
                    start = i + 1;
                }
            }
            if (!trim(text.substr(start)).empty()) arguments.push_back(trim(text.substr(start)));
            return arguments;
        }

        // Clang and MSVC spell the arguments inside a template name differently.
        // Rewrites the Clang spelling to the MSVC one, for example "const T *" to "T const *".
        auto to_msvc_spelling(std::string_view type) -> std::string;

        auto to_msvc_class_name(std::string_view name) -> std::string
        {
            const auto open = name.find('<');
            const auto close = open == name.npos ? name.npos : find_closing(name, open);
            if (close == name.npos) return std::string{name};

            std::string result{name.substr(0, open + 1)};
            bool is_first = true;
            for (const auto argument : split_arguments(name.substr(open + 1, close - open - 1)))
            {
                if (!is_first) result += ',';
                is_first = false;
                result += to_msvc_spelling(argument);
            }
            if (result.back() == '>') result += ' ';
            result += '>';
            return result + to_msvc_class_name(name.substr(close + 1));
        }

        auto to_msvc_function_arguments(std::string_view arguments) -> std::string
        {
            std::string result{"("};
            for (const auto argument : split_arguments(arguments))
            {
                if (result.size() > 1) result += ',';
                result += to_msvc_spelling(argument);
            }
            if (result.size() == 1) result += "void";
            return result + ")";
        }

        auto to_msvc_spelling(std::string_view type) -> std::string
        {
            static const std::unordered_map<std::string_view, std::string_view> builtin_names{
                    {"char16_t", "wchar_t"},
                    {"long", "__int64"},
                    {"long long", "__int64"},
                    {"unsigned long", "unsigned __int64"},
                    {"unsigned long long", "unsigned __int64"},
                    {"true", "1"},
                    {"false", "0"},
            };

            type = trim(type);
            if (type.empty()) return {};

            // Values, such as "8U" or "(ESPMode)1".
            if (type.front() == '(')
            {
                const auto close = find_closing(type, 0);
                if (close != type.npos && close + 1 < type.size())
                {
                    const auto value = trim(type.substr(close + 1));
                    if (value.front() == '-' || (value.front() >= '0' && value.front() <= '9')) return to_msvc_spelling(value);
                }
                return std::string{type};
            }
            if (type.front() == '-' || (type.front() >= '0' && type.front() <= '9'))
            {
                while (type.back() == 'U' || type.back() == 'L')
                    type.remove_suffix(1);
                return std::string{type};
            }

            bool is_const{};
            bool is_volatile{};
            while (true)
            {
                if (remove_prefix(type, "const "))
                    is_const = true;
                else if (remove_prefix(type, "volatile "))
                    is_volatile = true;
                else
                    break;
            }

            // The type itself ends at the first pointer, reference, array or function part.
            size_t end = 0;
            while (end < type.size() && std::string_view{"*&(["}.find(type[end]) == std::string_view::npos)
            {
                const auto close = type[end] == '<' ? find_closing(type, end) : end;
                if (close == type.npos) return std::string{type};
                end = close + 1;
            }

            auto base = trim(type.substr(0, end));
            if (remove_suffix(base, " const")) is_const = true;
            if (remove_suffix(base, " volatile")) is_volatile = true;

            const auto builtin = builtin_names.find(base);
            std::string result = builtin != builtin_names.end() ? std::string{builtin->second} : to_msvc_class_name(base);
            if (is_const) result += " const";
            if (is_volatile) result += " volatile";

            for (auto rest = trim(type.substr(end)); !rest.empty();)
            {
                if (remove_prefix(rest, "&&"))
                    result += " &&";
                else if (remove_prefix(rest, "*"))
                    result += " *";
                else if (remove_prefix(rest, "&"))
                    result += " &";
                else if (remove_prefix(rest, "const"))
                    result += result.ends_with(")") ? "const " : " const";
                else if (remove_prefix(rest, "volatile"))
                    result += " volatile";
                else if (rest.front() == '(')
                {
                    const auto close = find_closing(rest, 0);
                    if (close == rest.npos) return result + std::string{rest};
                    const auto group = trim(rest.substr(1, close - 1));
                    rest = trim(rest.substr(close + 1));

                    // A group before the arguments is a function pointer, such as "void (*)(int)".
                    const bool is_pointer_group = !rest.empty() && rest.front() == '(';
                    if (is_pointer_group)
                    {
                        result += std::format(" (__cdecl{}{})", group.front() == '*' ? "" : " ", group);
                        const auto arguments_close = find_closing(rest, 0);
                        if (arguments_close == rest.npos) return result + std::string{rest};
                        result += to_msvc_function_arguments(rest.substr(1, arguments_close - 1));
                        rest = trim(rest.substr(arguments_close + 1));
                    }
                    else
                    {
                        result += " __cdecl" + to_msvc_function_arguments(group);
                    }
                }
                else
                {
                    return result + std::string{rest};
                }
            }
            return result;
        }

        auto get_base_type_name(std::string_view name) -> File::StringType
        {
            static const std::unordered_map<std::string_view, File::StringViewType> names{
                    {"bool", STR("bool")},
                    {"char", STR("char")},
                    {"signed char", STR("char")},
                    {"unsigned char", STR("uint8")},
                    {"short", STR("int16")},
                    {"unsigned short", STR("uint16")},
                    {"int", STR("int32")},
                    {"unsigned int", STR("uint32")},
                    {"long", STR("int64")},
                    {"long int", STR("int64")},
                    {"long long", STR("int64")},
                    {"long long int", STR("int64")},
                    {"unsigned long", STR("uint64")},
                    {"long unsigned int", STR("uint64")},
                    {"unsigned long long", STR("uint64")},
                    {"long long unsigned int", STR("uint64")},
                    {"float", STR("float")},
                    {"double", STR("double")},
                    // TCHAR is char16_t on Linux and wchar_t on Windows.
                    {"char16_t", STR("wchar_t")},
            };
            const auto it = names.find(name);
            return it != names.end() ? File::StringType{it->second} : to_string_type(std::string{name}.c_str());
        }

        auto get_unqualified_name(File::StringViewType name) -> File::StringViewType
        {
            const auto end = name.find(STR('<'));
            const auto separator = name.substr(0, end).rfind(STR("::"));
            return separator == name.npos ? name : name.substr(separator + 2);
        }

        auto describe_offset(const MemberVariable& variable) -> File::StringType
        {
            if (!variable.is_bitfield) return std::format(STR("0x{:X}"), variable.offset);
            return std::format(STR("0x{:X}:{}:{}:{}"), variable.offset, variable.bit_position, variable.bit_length, variable.size);
        }

        auto is_destructor_name(File::StringViewType name) -> bool
        {
            return name.starts_with(STR("__vecDelDtor")) || name == complete_destructor_name || name == deleting_destructor_name;
        }
    } // namespace

    DwarfDumper::DwarfDumper(const std::filesystem::path& path, const PDBNameInfo& name_info)
        : m_reader(path), m_name_info(name_info), m_is_425_plus(name_info.is_at_least(4, 25))
    {
    }

    auto DwarfDumper::generate_code(bool dump_vtable, bool dump_member_vars) -> void
    {
        std::unordered_map<File::StringType, SymbolNameInfo> names{};
        std::unordered_set<File::StringType> unqualified_names{};
        for (const auto& item : ConfigUtil::GetObjectItems())
        {
            names.emplace(item.name, SymbolNameInfo{item.valid_for_vtable, item.valid_for_member_vars});
        }
        // Comparing the last part of the name first avoids building the full name of every class in the file.
        for (const auto& [name, _] : names)
        {
            const auto unqualified = get_unqualified_name(name);
            unqualified_names.emplace(unqualified.substr(0, unqualified.find(STR('<'))));
        }
        for (const auto name : {STR("FSetHashBucket"), STR("TArray"), STR("FFixedUObjectArray"), STR("FChunkedFixedUObjectArray")})
        {
            unqualified_names.emplace(name);
        }

        struct Definition
        {
            DwarfDie die{};
            std::vector<uint32_t> sizes{};
        };
        std::map<File::StringType, Definition> definitions{};
        m_reader.for_each_class_definition([&](const DwarfDie& die, const std::string& scope) {
            const auto stem = die.name.substr(0, die.name.find('<'));
            if (!unqualified_names.contains(to_string_type(std::string{stem}.c_str()))) return;

            const auto name = to_string_type((to_msvc_class_name(scope) + to_msvc_class_name(die.name)).c_str());
            const auto size = static_cast<uint32_t>(*die.byte_size);
            auto& definition = definitions.try_emplace(name, Definition{die}).first->second;
            if (std::find(definition.sizes.begin(), definition.sizes.end(), size) == definition.sizes.end()) definition.sizes.push_back(size);
        });

        for (const auto& [name, definition] : definitions)
        {
            const auto process = [&](const File::StringType& final_name, bool is_wanted, auto&& callback) {
                const auto name_info = names.find(final_name);
                if (!is_wanted || name_info == names.end()) return;
                const auto class_name = change_prefix(final_name, m_is_425_plus);
                if (!class_name) return;
                callback(m_type_container.get_or_create_class_entry(*class_name, Symbols::clean_name(*class_name), name_info->second), name_info->second);
            };

            process(name, dump_vtable, [&](Class& class_entry, const SymbolNameInfo& info) {
                if (info.valid_for_vtable == ValidForVTable::Yes) process_vtable(definition.die, class_entry);
            });

            if (is_inactive_uobject_array_variant(name, m_name_info)) continue;
            process(get_member_layout_class_name(name), dump_member_vars, [&](Class& class_entry, const SymbolNameInfo& info) {
                if (info.valid_for_member_vars != ValidForMemberVars::Yes) return;
                if (definition.sizes.size() > 1)
                {
                    Output::send(STR("Warning: {} has {} different sizes in the debug info, using the first one\n"), name, definition.sizes.size());
                }
                class_entry.total_size = static_cast<uint32_t>(*definition.die.byte_size);
                if (class_entry.class_name != STR("FHashBucket")) process_members(definition.die, class_entry);
            });
        }
    }

    auto DwarfDumper::get_bases(const DwarfDie& class_die) -> std::vector<DwarfDie>
    {
        std::vector<DwarfDie> bases{};
        m_reader.for_each_child(class_die, [&](const DwarfDie& child) {
            if (child.tag != DwarfTag::Inheritance || child.is_virtual) return;
            if (const auto base = m_reader.strip_wrappers(child.type)) bases.push_back(m_reader.resolve_definition(*base));
        });
        return bases;
    }

    auto DwarfDumper::get_primary_base(const DwarfDie& class_die) -> std::optional<DwarfDie>
    {
        // The primary base is the first one that has a vtable.
        for (const auto& base : get_bases(class_die))
        {
            if (get_slot_count(base) > 0) return base;
        }
        return std::nullopt;
    }

    auto DwarfDumper::get_slot_count(const DwarfDie& class_die) -> uint32_t
    {
        if (const auto it = m_slot_counts.find(class_die.offset); it != m_slot_counts.end()) return it->second;

        if (class_die.is_declaration)
        {
            Output::send(STR("Warning: no definition for base class {}, its vtable size is unknown\n"), get_qualified_name(class_die));
        }

        const auto primary_base = get_primary_base(class_die);
        uint32_t count = primary_base ? get_slot_count(*primary_base) : 0;
        m_reader.for_each_child(class_die, [&](const DwarfDie& child) {
            if (child.tag != DwarfTag::Subprogram || !child.is_virtual || !child.vtable_slot || child.name.starts_with('~')) return;
            count = std::max(count, static_cast<uint32_t>(*child.vtable_slot) + 1);
        });
        if (const auto destructor_slot = get_destructor_slot(class_die)) count = std::max(count, *destructor_slot + 2);

        m_slot_counts.emplace(class_die.offset, count);
        return count;
    }

    auto DwarfDumper::get_destructor_slot(const DwarfDie& class_die) -> std::optional<uint32_t>
    {
        const auto primary_base = get_primary_base(class_die);
        if (primary_base)
        {
            if (const auto slot = get_destructor_slot(*primary_base)) return slot;
        }

        // Clang always writes slot 0 for a destructor, because it has two of them.
        // The real slots come right after the last new function that was declared before it.
        uint32_t next_slot = primary_base ? get_slot_count(*primary_base) : 0;
        std::optional<uint32_t> result{};
        m_reader.for_each_child(class_die, [&](const DwarfDie& child) {
            if (result || child.tag != DwarfTag::Subprogram || !child.is_virtual || !child.vtable_slot) return;
            if (child.name.starts_with('~'))
                result = next_slot;
            else
                next_slot = std::max(next_slot, static_cast<uint32_t>(*child.vtable_slot) + 1);
        });
        return result;
    }

    auto DwarfDumper::has_virtual_function(const DwarfDie& class_die, std::string_view name) -> bool
    {
        bool result{};
        m_reader.for_each_child(class_die, [&](const DwarfDie& child) {
            result |= child.tag == DwarfTag::Subprogram && child.is_virtual && child.name == name;
        });
        if (result) return true;
        const auto bases = get_bases(class_die);
        return std::any_of(bases.begin(), bases.end(), [&](const DwarfDie& base) {
            return has_virtual_function(base, name);
        });
    }

    auto DwarfDumper::overrides_secondary_base(const DwarfDie& class_die, std::string_view name) -> bool
    {
        const auto primary_base = get_primary_base(class_die);
        for (const auto& base : get_bases(class_die))
        {
            // The primary base can have secondary bases of its own.
            const bool is_primary = primary_base && base.offset == primary_base->offset;
            if (is_primary ? overrides_secondary_base(base, name) : has_virtual_function(base, name)) return true;
        }
        return false;
    }

    auto DwarfDumper::process_vtable(const DwarfDie& class_die, Class& class_entry) -> void
    {
        const auto primary_base = get_primary_base(class_die);
        const uint32_t base_slots = primary_base ? get_slot_count(*primary_base) : 0;

        std::unordered_map<std::string_view, uint32_t> overload_counts{};
        m_reader.for_each_child(class_die, [&](const DwarfDie& child) {
            if (child.tag == DwarfTag::Subprogram) overload_counts[child.name]++;
        });

        const auto add_function = [&](uint32_t slot, MethodBody function) {
            function.offset = slot * slot_size;
            class_entry.functions[function.offset] = std::move(function);
        };
        const auto add_destructor = [&](uint32_t slot, File::StringViewType name) {
            MethodBody function{};
            function.name = name;
            function.signature = MethodSignature{.return_type = STR("void"), .name = File::StringType{name}};
            add_function(slot, std::move(function));
        };

        // The ini files are read by line order, and every derived class starts with one line for the inherited destructor.
        const auto inherited_destructor_slot = primary_base ? get_destructor_slot(*primary_base) : std::nullopt;
        if (inherited_destructor_slot) add_destructor(*inherited_destructor_slot, complete_destructor_name);

        m_reader.for_each_child(class_die, [&](const DwarfDie& child) {
            if (child.tag != DwarfTag::Subprogram || !child.is_virtual || !child.vtable_slot) return;

            if (child.name.starts_with('~'))
            {
                if (inherited_destructor_slot) return;
                const auto destructor_slot = *get_destructor_slot(class_die);
                add_destructor(destructor_slot, complete_destructor_name);
                add_destructor(destructor_slot + 1, deleting_destructor_name);
                return;
            }

            // Overrides reuse the slot of the primary base, so only functions past its end are new.
            const auto slot = static_cast<uint32_t>(*child.vtable_slot);
            if (slot < base_slots) return;

            MethodBody function{};
            function.signature = get_method_signature(child);
            const auto plain_name = Symbols::clean_name(function.signature.name);
            const auto mangled_name = plain_name + generate_mangled_suffix(function.signature);
            function.is_overload = overload_counts[child.name] > 1;
            function.name = function.is_overload ? mangled_name : plain_name;
            function.alias = function.is_overload ? plain_name : mangled_name;

            if (overrides_secondary_base(class_die, child.name)) m_secondary_overrides[class_entry.class_name].insert(mangled_name);

            add_function(slot, std::move(function));
        });

        // Compilers leave out implicit functions, so an implicit destructor can leave a hole.
        const auto slot_count = get_slot_count(class_die);
        for (uint32_t slot = base_slots; slot < slot_count; ++slot)
        {
            if (class_entry.functions.contains(slot * slot_size)) continue;
            Output::send(STR("Warning: {} has no debug info for vtable slot {} (0x{:X})\n"), class_entry.class_name, slot, slot * slot_size);
        }
    }

    auto DwarfDumper::process_members(const DwarfDie& class_die, Class& class_entry, uint32_t base_offset) -> void
    {
        m_reader.for_each_child(class_die, [&](const DwarfDie& child) {
            // Static members are declarations, and the vtable pointer is artificial.
            if (child.tag != DwarfTag::Member || child.is_declaration || child.is_external || child.is_artificial) return;

            const auto member_offset = base_offset + static_cast<uint32_t>(child.member_location.value_or(0));
            if (child.name.empty())
            {
                // A PDB lists the members of anonymous unions and structs directly in the outer class.
                const auto type = m_reader.strip_wrappers(child.type);
                if (type && type->is_class()) process_members(*type, class_entry, member_offset);
                return;
            }

            const auto type_name = change_prefix(get_type_name(child.type), m_is_425_plus);
            if (!type_name || ConfigUtil::ShouldFilterType(*type_name, TypeFilterCategory::CompleteExclusion)) return;

            MemberVariable variable{};
            variable.type = *type_name;
            variable.name = to_string_type(std::string{child.name}.c_str());
            variable.offset = member_offset;
            variable.size = m_reader.get_type_size(child.type);

            if (child.bit_size && variable.size > 0)
            {
                // A PDB describes a bitfield by the storage unit that holds it and the position inside that unit.
                const auto storage_bits = variable.size * 8;
                uint64_t first_bit{};
                if (child.data_bit_offset)
                {
                    first_bit = base_offset * 8ull + *child.data_bit_offset;
                }
                else
                {
                    // DWARF 2 and 3 count from the most significant bit of the storage unit.
                    const auto old_storage_bits = child.byte_size.value_or(variable.size) * 8;
                    first_bit = member_offset * 8ull + old_storage_bits - child.bit_offset.value_or(0) - *child.bit_size;
                }
                variable.is_bitfield = true;
                variable.offset = static_cast<int32_t>(first_bit / storage_bits * variable.size);
                variable.bit_position = static_cast<uint8_t>(first_bit % storage_bits);
                variable.bit_length = static_cast<uint8_t>(*child.bit_size);
                if (variable.bit_position + variable.bit_length > storage_bits)
                {
                    Output::send(STR("Warning: bitfield {}::{} crosses its storage unit\n"), class_entry.class_name, variable.name);
                }
            }

            class_entry.variables.push_back(std::move(variable));
        });
    }

    auto DwarfDumper::get_method_signature(const DwarfDie& method_die) -> MethodSignature
    {
        MethodSignature signature{};
        signature.name = to_string_type(std::string{method_die.name}.c_str());
        signature.return_type = get_type_name(method_die.type);
        signature.qualifiers.is_lvalue_ref = method_die.is_lvalue_ref_qualified;
        signature.qualifiers.is_rvalue_ref = method_die.is_rvalue_ref_qualified;

        bool is_first = true;
        m_reader.for_each_child(method_die, [&](const DwarfDie& child) {
            if (child.tag == DwarfTag::UnspecifiedParameters)
            {
                signature.params.push_back(FunctionParam{.type = STR("<NO TYPE>")});
                return;
            }
            if (child.tag != DwarfTag::FormalParameter) return;

            // The first parameter is "this", and its type carries the qualifiers of the function.
            if (std::exchange(is_first, false) && child.is_artificial)
            {
                auto type = m_reader.strip_wrappers(child.type);
                auto pointee = type ? type->type : 0;
                while (pointee)
                {
                    const auto die = m_reader.read_die(pointee);
                    if (die.tag == DwarfTag::ConstType)
                        signature.qualifiers.is_const = true;
                    else if (die.tag == DwarfTag::VolatileType)
                        signature.qualifiers.is_volatile = true;
                    else
                        break;
                    pointee = die.type;
                }
                return;
            }
            signature.params.push_back(FunctionParam{.type = get_type_name(child.type)});
        });
        return signature;
    }

    auto DwarfDumper::get_qualified_name(const DwarfDie& die) -> File::StringType
    {
        std::string name{};
        for (const auto& scope : m_reader.get_enclosing_names(die))
        {
            name += to_msvc_class_name(scope) + "::";
        }
        name += die.name.empty() ? "<unnamed-type>" : to_msvc_class_name(die.name);
        return to_string_type(name.c_str());
    }

    auto DwarfDumper::get_function_type_name(const DwarfDie& function_die, bool check_valid, File::StringViewType member_of) -> File::StringType
    {
        File::StringType arguments{};
        m_reader.for_each_child(function_die, [&](const DwarfDie& child) {
            if (child.is_artificial) return;
            if (child.tag != DwarfTag::FormalParameter && child.tag != DwarfTag::UnspecifiedParameters) return;
            if (!arguments.empty()) arguments += STR(", ");
            arguments += child.tag == DwarfTag::FormalParameter ? get_type_name(child.type, true) : STR("<NO TYPE>");
        });
        const auto return_type = get_type_name(function_die.type, true);
        if (!member_of.empty()) return std::format(STR("{} ({}::*)({})"), return_type, member_of, arguments);
        return std::format(STR("std::function<{}({})>"), return_type, arguments);
    }

    // Produces the same names as Symbols::get_type_name.
    auto DwarfDumper::get_type_name(uint64_t type_offset, bool check_valid) -> File::StringType
    {
        if (!type_offset) return STR("void");

        const auto die = m_reader.read_die(type_offset);
        const auto is_pointer = [&](const std::optional<DwarfDie>& type) {
            return type && (type->tag == DwarfTag::PointerType || type->tag == DwarfTag::PtrToMemberType);
        };

        switch (die.tag)
        {
        case DwarfTag::BaseType:
            return get_base_type_name(die.name);
        case DwarfTag::UnspecifiedType:
            return STR("std::nullptr_t");
        case DwarfTag::Typedef:
        case DwarfTag::TemplateAlias:
        case DwarfTag::RestrictType:
        case DwarfTag::AtomicType:
            return get_type_name(die.type, check_valid);
        case DwarfTag::ConstType:
        case DwarfTag::VolatileType: {
            const auto qualifier = die.tag == DwarfTag::ConstType ? STR("const") : STR("volatile");
            const auto name = get_type_name(die.type, check_valid);
            if (is_pointer(m_reader.strip_wrappers(die.type))) return std::format(STR("{} {}"), name, qualifier);
            // The order is always "const volatile".
            if (die.tag == DwarfTag::VolatileType && name.starts_with(STR("const "))) return STR("const volatile ") + name.substr(6);
            return std::format(STR("{} {}"), qualifier, name);
        }
        case DwarfTag::PointerType:
            return get_type_name(die.type, check_valid) + STR("*");
        case DwarfTag::ReferenceType:
        case DwarfTag::RvalueReferenceType: {
            // Types that are not in the valid list turn into void, which can't be referenced.
            const auto name = get_type_name(die.type, check_valid);
            if (name == STR("void") || name == STR("const void")) return name + STR("*");
            return name + (die.tag == DwarfTag::ReferenceType ? STR("&") : STR("&&"));
        }
        case DwarfTag::PtrToMemberType: {
            const auto target = m_reader.strip_wrappers(die.type);
            if (!target || target->tag != DwarfTag::SubroutineType) return STR("void*");
            return get_function_type_name(*target, check_valid, get_type_name(die.containing_type));
        }
        case DwarfTag::SubroutineType:
            return get_function_type_name(die, check_valid);
        case DwarfTag::ArrayType: {
            std::vector<uint64_t> counts{};
            m_reader.for_each_child(die, [&](const DwarfDie& child) {
                if (child.tag != DwarfTag::SubrangeType) return;
                counts.push_back(child.element_count ? *child.element_count : child.upper_bound ? *child.upper_bound + 1 : 0);
            });
            auto name = get_type_name(die.type, check_valid);
            for (auto it = counts.rbegin(); it != counts.rend(); ++it)
            {
                name += *it ? std::format(STR("[{}]"), *it) : STR("[]");
            }
            return name;
        }
        case DwarfTag::EnumerationType:
            return get_qualified_name(die);
        case DwarfTag::ClassType:
        case DwarfTag::StructureType:
        case DwarfTag::UnionType: {
            const auto name = Symbols::normalize_container_type_name(get_qualified_name(die));
            if (check_valid && !ConfigUtil::GetValidUDTNames().contains(name)) return STR("void");
            return name;
        }
        default:
            Output::send(STR("Warning: unhandled DWARF tag 0x{:X} at 0x{:X}\n"), static_cast<uint32_t>(die.tag), die.offset);
            return STR("<UNKNOWN TYPE>");
        }
    }

    auto DwarfDumper::compare_with_windows(const TypeContainer& windows) const -> void
    {
        Output::send(STR("Comparing the Linux layout of {} with Windows\n"), m_name_info.full_name);

        const auto get_mangled_name = [](const MethodBody& function) -> const File::StringType& {
            return function.is_overload ? function.name : function.alias;
        };

        for (const auto& [class_key, windows_class] : windows.get_class_entries())
        {
            const auto& class_name = windows_class.class_name;
            const auto linux_it = m_type_container.get_class_entries().find(class_key);
            if (linux_it == m_type_container.get_class_entries().end())
            {
                Output::send(STR("Warning: {} is missing from the Linux debug info\n"), class_name);
                continue;
            }
            const auto& linux_class = linux_it->second;

            // Both compilers keep the declaration order, except that MSVC groups overloads and reverses them.
            std::unordered_set<File::StringType> windows_functions{};
            std::vector<File::StringType> windows_order{};
            for (const auto& [_, function] : windows_class.functions)
            {
                if (is_destructor_name(function.name)) continue;
                windows_functions.insert(get_mangled_name(function));
                if (!function.is_overload) windows_order.push_back(function.name);
            }

            std::unordered_set<File::StringType> linux_functions{};
            std::vector<File::StringType> linux_order{};
            const auto secondary_overrides = m_secondary_overrides.find(class_name);
            for (const auto& [offset, function] : linux_class.functions)
            {
                if (is_destructor_name(function.name)) continue;
                const auto& mangled_name = get_mangled_name(function);
                linux_functions.insert(mangled_name);
                if (windows_functions.contains(mangled_name))
                {
                    if (!function.is_overload) linux_order.push_back(function.name);
                    continue;
                }
                if (secondary_overrides != m_secondary_overrides.end() && secondary_overrides->second.contains(mangled_name))
                {
                    Output::send(STR("  {}::{} has a Linux-only slot at 0x{:X} because it overrides a secondary base\n"), class_name, mangled_name, offset);
                    continue;
                }
                Output::send(STR("Warning: {}::{} at 0x{:X} only exists on Linux\n"), class_name, mangled_name, offset);
            }
            for (const auto& [offset, function] : windows_class.functions)
            {
                if (is_destructor_name(function.name) || linux_functions.contains(get_mangled_name(function))) continue;
                Output::send(STR("Warning: {}::{} at 0x{:X} only exists on Windows\n"), class_name, get_mangled_name(function), offset);
                std::erase(windows_order, function.name);
            }
            if (windows_order != linux_order)
            {
                Output::send(STR("Warning: the virtual functions of {} are in a different order on Linux\n"), class_name);
            }

            for (const auto& windows_variable : windows_class.variables)
            {
                const auto it = std::find_if(linux_class.variables.begin(), linux_class.variables.end(), [&](const MemberVariable& variable) {
                    return variable.name == windows_variable.name;
                });
                if (it == linux_class.variables.end())
                {
                    Output::send(STR("Warning: {}::{} only exists on Windows\n"), class_name, windows_variable.name);
                    continue;
                }
                if (!has_same_layout(windows_variable, *it))
                {
                    Output::send(STR("  {}::{} is at {} on Linux and {} on Windows\n"), class_name, it->name, describe_offset(*it), describe_offset(windows_variable));
                }
                if (windows_variable.size != it->size)
                {
                    Output::send(STR("  {}::{} ({}) has size 0x{:X} on Linux and 0x{:X} on Windows\n"),
                                 class_name,
                                 it->name,
                                 it->type,
                                 it->size,
                                 windows_variable.size);
                }
            }
            for (const auto& linux_variable : linux_class.variables)
            {
                const bool is_known = std::any_of(windows_class.variables.begin(), windows_class.variables.end(), [&](const MemberVariable& variable) {
                    return variable.name == linux_variable.name;
                });
                if (!is_known) Output::send(STR("Warning: {}::{} only exists on Linux\n"), class_name, linux_variable.name);
            }
            if (linux_class.total_size != windows_class.total_size)
            {
                Output::send(STR("  {} has size 0x{:X} on Linux and 0x{:X} on Windows\n"), class_name, linux_class.total_size, windows_class.total_size);
            }
        }
    }
} // namespace RC::UVTD
