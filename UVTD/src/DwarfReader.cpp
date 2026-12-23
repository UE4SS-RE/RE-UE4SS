#include <algorithm>
#include <cstring>
#include <format>
#include <stdexcept>

#include <UVTD/DwarfReader.hpp>

namespace RC::UVTD
{
    namespace
    {
        namespace Attr
        {
            enum : uint16_t
            {
                Sibling = 0x01,
                Name = 0x03,
                ByteSize = 0x0b,
                BitOffset = 0x0c,
                BitSize = 0x0d,
                ContainingType = 0x1d,
                UpperBound = 0x2f,
                Artificial = 0x34,
                Count = 0x37,
                DataMemberLocation = 0x38,
                Declaration = 0x3c,
                External = 0x3f,
                Specification = 0x47,
                Type = 0x49,
                Virtuality = 0x4c,
                VtableElemLocation = 0x4d,
                DataBitOffset = 0x6b,
                StrOffsetsBase = 0x72,
                DwoName = 0x76,
                Reference = 0x77,
                RvalueReference = 0x78,
                GnuDwoName = 0x2130,
            };
        } // namespace Attr

        namespace Form
        {
            enum : uint16_t
            {
                Addr = 0x01,
                Block2 = 0x03,
                Block4 = 0x04,
                Data2 = 0x05,
                Data4 = 0x06,
                Data8 = 0x07,
                String = 0x08,
                Block = 0x09,
                Block1 = 0x0a,
                Data1 = 0x0b,
                Flag = 0x0c,
                Sdata = 0x0d,
                Strp = 0x0e,
                Udata = 0x0f,
                RefAddr = 0x10,
                Ref1 = 0x11,
                Ref2 = 0x12,
                Ref4 = 0x13,
                Ref8 = 0x14,
                RefUdata = 0x15,
                Indirect = 0x16,
                SecOffset = 0x17,
                Exprloc = 0x18,
                FlagPresent = 0x19,
                Strx = 0x1a,
                Addrx = 0x1b,
                RefSup4 = 0x1c,
                StrpSup = 0x1d,
                Data16 = 0x1e,
                LineStrp = 0x1f,
                RefSig8 = 0x20,
                ImplicitConst = 0x21,
                Loclistx = 0x22,
                Rnglistx = 0x23,
                RefSup8 = 0x24,
                Strx1 = 0x25,
                Strx2 = 0x26,
                Strx3 = 0x27,
                Strx4 = 0x28,
                Addrx1 = 0x29,
                Addrx2 = 0x2a,
                Addrx3 = 0x2b,
                Addrx4 = 0x2c,
                GnuAddrIndex = 0x1f01,
                GnuStrIndex = 0x1f02,
                GnuRefAlt = 0x1f20,
                GnuStrpAlt = 0x1f21,
            };
        } // namespace Form

        constexpr uint64_t hash_seed = 0xcbf29ce484222325;

        auto hash_append(uint64_t hash, std::string_view text) -> uint64_t
        {
            for (const char character : text)
            {
                hash ^= static_cast<uint8_t>(character);
                hash *= 0x100000001b3;
            }
            return hash;
        }

        auto hash_scope(uint64_t parent_hash, std::string_view name) -> uint64_t
        {
            return hash_append(hash_append(parent_hash, name), "::");
        }

        auto is_scope_tag(DwarfTag tag) -> bool
        {
            return tag == DwarfTag::Namespace || tag == DwarfTag::ClassType || tag == DwarfTag::StructureType || tag == DwarfTag::UnionType;
        }
    } // namespace

    // Reads little endian values and checks every read against the end of the data.
    class DwarfReader::Cursor
    {
      private:
        std::span<const uint8_t> m_data{};
        uint64_t m_position{};

      public:
        Cursor(std::span<const uint8_t> data, uint64_t position) : m_data(data), m_position(position)
        {
            if (position > data.size()) throw std::runtime_error{"DWARF offset is outside its section"};
        }

        auto position() const -> uint64_t
        {
            return m_position;
        }

        auto at_end() const -> bool
        {
            return m_position >= m_data.size();
        }

        auto bytes(uint64_t count) -> std::span<const uint8_t>
        {
            if (count > m_data.size() - m_position) throw std::runtime_error{"DWARF data ends unexpectedly"};
            auto result = m_data.subspan(m_position, count);
            m_position += count;
            return result;
        }

        auto unsigned_value(uint64_t size) -> uint64_t
        {
            uint64_t result{};
            auto data = bytes(size);
            for (size_t i = 0; i < data.size(); ++i)
            {
                result |= static_cast<uint64_t>(data[i]) << (i * 8);
            }
            return result;
        }

        auto uleb() -> uint64_t
        {
            uint64_t result{};
            uint32_t shift{};
            while (true)
            {
                const uint8_t byte = bytes(1)[0];
                if (shift < 64) result |= static_cast<uint64_t>(byte & 0x7f) << shift;
                shift += 7;
                if (!(byte & 0x80)) return result;
            }
        }

        auto sleb() -> int64_t
        {
            uint64_t result{};
            uint32_t shift{};
            while (true)
            {
                const uint8_t byte = bytes(1)[0];
                if (shift < 64) result |= static_cast<uint64_t>(byte & 0x7f) << shift;
                shift += 7;
                if (!(byte & 0x80))
                {
                    if (shift < 64 && (byte & 0x40)) result |= ~uint64_t{0} << shift;
                    return static_cast<int64_t>(result);
                }
            }
        }

        auto c_string() -> std::string_view
        {
            const auto* begin = reinterpret_cast<const char*>(m_data.data() + m_position);
            const auto* end = static_cast<const char*>(std::memchr(begin, 0, m_data.size() - m_position));
            if (!end) throw std::runtime_error{"DWARF string has no terminator"};
            m_position += static_cast<uint64_t>(end - begin) + 1;
            return {begin, static_cast<size_t>(end - begin)};
        }
    };

    auto DwarfReader::fail(const std::string& message) const -> void
    {
        throw std::runtime_error{std::format("'{}': {}", m_path.string(), message)};
    }

    DwarfReader::DwarfReader(const std::filesystem::path& path) : m_path(path)
    {
        if (!std::filesystem::exists(path)) fail("file not found");

        m_file = File::open(path);
        m_map = m_file.memory_map();

        load_sections();
        load_units();
    }

    auto DwarfReader::load_sections() -> void
    {
        const std::span<const uint8_t> file{m_map.data(), m_map.size()};

        if (file.size() < 64 || std::memcmp(file.data(),
                                            "\x7f"
                                            "ELF",
                                            4) != 0)
            fail("not an ELF file");
        if (file[4] != 2 || file[5] != 1) fail("only 64-bit little endian ELF files are supported");

        Cursor header{file, 16};
        const auto type = header.unsigned_value(2);
        // Relocatable objects need relocations applied before their DWARF can be read.
        if (type == 1) fail("object files are not supported, use a linked binary or its .debug file");

        const auto section_table = Cursor{file, 40}.unsigned_value(8);
        Cursor counts{file, 58};
        const auto entry_size = counts.unsigned_value(2);
        uint64_t section_count = counts.unsigned_value(2);
        uint64_t name_section = counts.unsigned_value(2);

        struct Section
        {
            uint32_t name{};
            uint32_t type{};
            uint64_t flags{};
            uint64_t offset{};
            uint64_t size{};
            uint32_t link{};
        };
        const auto read_section = [&](uint64_t index) {
            Cursor cursor{file, section_table + index * entry_size};
            Section section{};
            section.name = static_cast<uint32_t>(cursor.unsigned_value(4));
            section.type = static_cast<uint32_t>(cursor.unsigned_value(4));
            section.flags = cursor.unsigned_value(8);
            cursor.unsigned_value(8);
            section.offset = cursor.unsigned_value(8);
            section.size = cursor.unsigned_value(8);
            section.link = static_cast<uint32_t>(cursor.unsigned_value(4));
            return section;
        };

        if (section_table == 0 || entry_size < 64) fail("the ELF file has no section table");

        // Files with many sections keep the real counts in the first section header.
        if (section_count == 0) section_count = read_section(0).size;
        if (name_section == 0xffff) name_section = read_section(0).link;

        const auto names = read_section(name_section);
        for (uint64_t i = 0; i < section_count; ++i)
        {
            const auto section = read_section(i);
            const auto name = Cursor{file, names.offset + section.name}.c_string();

            std::span<const uint8_t>* target{};
            if (name == ".debug_info")
                target = &m_info;
            else if (name == ".debug_abbrev")
                target = &m_abbrev;
            else if (name == ".debug_str")
                target = &m_str;
            else if (name == ".debug_line_str")
                target = &m_line_str;
            else if (name == ".debug_str_offsets")
                target = &m_str_offsets;
            if (!target) continue;

            constexpr uint32_t type_nobits = 8;
            constexpr uint64_t flag_compressed = 0x800;
            if (section.type == type_nobits) continue;
            if (section.flags & flag_compressed) fail(std::format("{} is compressed, decompress it first", name));
            *target = Cursor{file, section.offset}.bytes(section.size);
        }

        if (m_info.empty() || m_abbrev.empty()) fail("no DWARF debug info, use the matching .debug file");
    }

    auto DwarfReader::get_abbreviations(uint64_t offset) -> const AbbreviationTable*
    {
        if (auto it = m_abbreviation_tables.find(offset); it != m_abbreviation_tables.end()) return &it->second;

        auto& table = m_abbreviation_tables[offset];
        Cursor cursor{m_abbrev, offset};
        while (const auto code = cursor.uleb())
        {
            Abbreviation abbreviation{};
            abbreviation.tag = static_cast<DwarfTag>(cursor.uleb());
            abbreviation.has_children = cursor.unsigned_value(1) != 0;
            abbreviation.first_attribute = static_cast<uint32_t>(table.attributes.size());
            while (true)
            {
                Attribute attribute{};
                attribute.name = static_cast<uint16_t>(cursor.uleb());
                attribute.form = static_cast<uint16_t>(cursor.uleb());
                if (attribute.form == Form::ImplicitConst) attribute.implicit_value = cursor.sleb();
                if (attribute.name == 0 && attribute.form == 0) break;
                table.attributes.push_back(attribute);
            }
            abbreviation.attribute_count = static_cast<uint32_t>(table.attributes.size()) - abbreviation.first_attribute;
            table.entries.emplace(code, abbreviation);
        }
        return &table;
    }

    auto DwarfReader::load_units() -> void
    {
        Cursor cursor{m_info, 0};
        while (!cursor.at_end())
        {
            Unit unit{};
            unit.start = cursor.position();
            unit.offset_size = 4;
            uint64_t length = cursor.unsigned_value(4);
            if (length == 0xffffffff)
            {
                unit.offset_size = 8;
                length = cursor.unsigned_value(8);
            }
            unit.end = cursor.position() + length;
            if (unit.end > m_info.size()) fail("a DWARF unit runs past the end of .debug_info");

            unit.version = static_cast<uint16_t>(cursor.unsigned_value(2));
            if (unit.version < 2 || unit.version > 5) fail(std::format("DWARF version {} is not supported", unit.version));

            uint64_t abbreviation_offset{};
            if (unit.version >= 5)
            {
                const auto unit_type = cursor.unsigned_value(1);
                unit.address_size = static_cast<uint8_t>(cursor.unsigned_value(1));
                abbreviation_offset = cursor.unsigned_value(unit.offset_size);
                // Skeleton and split units have an id, type units have a signature and an offset.
                if (unit_type == 4 || unit_type == 5) cursor.bytes(8);
                if (unit_type == 2 || unit_type == 6) cursor.bytes(8 + unit.offset_size);
            }
            else
            {
                abbreviation_offset = cursor.unsigned_value(unit.offset_size);
                unit.address_size = static_cast<uint8_t>(cursor.unsigned_value(1));
            }
            unit.first_die = cursor.position();
            unit.abbreviations = get_abbreviations(abbreviation_offset);
            // The string offsets table starts with a header, which this base skips when none is given.
            unit.str_offsets_base = unit.offset_size == 8 ? 16 : 8;

            // The root entry can use indexed strings, so its base has to be known before anything is read.
            if (unit.first_die < unit.end)
            {
                Cursor root{m_info, unit.first_die};
                if (const auto it = unit.abbreviations->entries.find(root.uleb()); it != unit.abbreviations->entries.end())
                {
                    for (uint32_t i = 0; i < it->second.attribute_count; ++i)
                    {
                        const auto& attribute = unit.abbreviations->attributes[it->second.first_attribute + i];
                        if (attribute.name == Attr::StrOffsetsBase)
                        {
                            unit.str_offsets_base = root.unsigned_value(unit.offset_size);
                            break;
                        }
                        // Strings are skipped here because the base is not known yet.
                        switch (attribute.form)
                        {
                        case Form::Strx:
                            root.uleb();
                            break;
                        case Form::Strx1:
                        case Form::Strx2:
                        case Form::Strx3:
                        case Form::Strx4:
                            root.bytes(attribute.form - Form::Strx1 + 1);
                            break;
                        default:
                            read_value(unit, root, attribute.form, attribute.implicit_value);
                            break;
                        }
                    }
                }
            }

            cursor = Cursor{m_info, unit.end};
            m_units.push_back(std::move(unit));
        }
    }

    auto DwarfReader::find_unit(uint64_t offset) const -> size_t
    {
        auto it = std::upper_bound(m_units.begin(), m_units.end(), offset, [](uint64_t value, const Unit& unit) {
            return value < unit.start;
        });
        if (it == m_units.begin() || offset >= std::prev(it)->end) fail(std::format("DWARF offset 0x{:X} is not inside a unit", offset));
        return static_cast<size_t>(std::distance(m_units.begin(), std::prev(it)));
    }

    auto DwarfReader::read_string(std::span<const uint8_t> section, uint64_t offset) const -> std::string_view
    {
        return Cursor{section, offset}.c_string();
    }

    auto DwarfReader::read_indexed_string(const Unit& unit, uint64_t index) const -> std::string_view
    {
        const auto offset = Cursor{m_str_offsets, unit.str_offsets_base + index * unit.offset_size}.unsigned_value(unit.offset_size);
        return read_string(m_str, offset);
    }

    auto DwarfReader::read_value(const Unit& unit, Cursor& cursor, uint16_t form, int64_t implicit_value) const -> Value
    {
        const auto constant = [](uint64_t value) {
            return Value{.kind = Value::Kind::Constant, .constant = value};
        };
        const auto reference = [](uint64_t value) {
            return Value{.kind = Value::Kind::Reference, .constant = value};
        };
        const auto string = [](std::string_view value) {
            return Value{.kind = Value::Kind::String, .string = value};
        };
        const auto block = [&](uint64_t size) {
            return Value{.kind = Value::Kind::Block, .block = cursor.bytes(size)};
        };

        switch (form)
        {
        case Form::Addr:
            return constant(cursor.unsigned_value(unit.address_size));
        case Form::Data1:
        case Form::Flag:
        case Form::Addrx1:
            return constant(cursor.unsigned_value(1));
        case Form::Data2:
        case Form::Addrx2:
            return constant(cursor.unsigned_value(2));
        case Form::Addrx3:
            return constant(cursor.unsigned_value(3));
        case Form::Data4:
        case Form::Addrx4:
            return constant(cursor.unsigned_value(4));
        case Form::Data8:
            return constant(cursor.unsigned_value(8));
        case Form::Data16:
            return block(16);
        case Form::Sdata:
            return constant(static_cast<uint64_t>(cursor.sleb()));
        case Form::Udata:
        case Form::Addrx:
        case Form::Loclistx:
        case Form::Rnglistx:
        case Form::GnuAddrIndex:
            return constant(cursor.uleb());
        case Form::SecOffset:
            return constant(cursor.unsigned_value(unit.offset_size));
        case Form::ImplicitConst:
            return constant(static_cast<uint64_t>(implicit_value));
        case Form::FlagPresent:
            return constant(1);
        case Form::Block1:
            return block(cursor.unsigned_value(1));
        case Form::Block2:
            return block(cursor.unsigned_value(2));
        case Form::Block4:
            return block(cursor.unsigned_value(4));
        case Form::Block:
        case Form::Exprloc:
            return block(cursor.uleb());
        case Form::String:
            return string(cursor.c_string());
        case Form::Strp:
            return string(read_string(m_str, cursor.unsigned_value(unit.offset_size)));
        case Form::LineStrp:
            return string(read_string(m_line_str, cursor.unsigned_value(unit.offset_size)));
        case Form::Strx:
        case Form::GnuStrIndex:
            return string(read_indexed_string(unit, cursor.uleb()));
        case Form::Strx1:
        case Form::Strx2:
        case Form::Strx3:
        case Form::Strx4:
            return string(read_indexed_string(unit, cursor.unsigned_value(form - Form::Strx1 + 1)));
        case Form::Ref1:
            return reference(unit.start + cursor.unsigned_value(1));
        case Form::Ref2:
            return reference(unit.start + cursor.unsigned_value(2));
        case Form::Ref4:
            return reference(unit.start + cursor.unsigned_value(4));
        case Form::Ref8:
            return reference(unit.start + cursor.unsigned_value(8));
        case Form::RefUdata:
            return reference(unit.start + cursor.uleb());
        case Form::RefAddr:
            // DWARF 2 stores these with the size of an address.
            return reference(cursor.unsigned_value(unit.version == 2 ? unit.address_size : unit.offset_size));
        case Form::Indirect: {
            const auto real_form = static_cast<uint16_t>(cursor.uleb());
            return read_value(unit, cursor, real_form, real_form == Form::ImplicitConst ? cursor.sleb() : 0);
        }
        // These point into type units or other files, which are not read.
        case Form::RefSig8:
        case Form::RefSup8:
            cursor.bytes(8);
            return {};
        case Form::RefSup4:
            cursor.bytes(4);
            return {};
        case Form::StrpSup:
        case Form::GnuRefAlt:
        case Form::GnuStrpAlt:
            cursor.bytes(unit.offset_size);
            return {};
        default:
            fail(std::format("DWARF form 0x{:X} is not supported", form));
        }
    }

    auto DwarfReader::read_die(uint64_t offset) const -> DwarfDie
    {
        return read_die(find_unit(offset), offset);
    }

    auto DwarfReader::read_die(size_t unit_index, uint64_t offset) const -> DwarfDie
    {
        const auto& unit = m_units[unit_index];
        Cursor cursor{m_info, offset};

        DwarfDie die{};
        die.offset = offset;
        die.unit = unit_index;

        const auto code = cursor.uleb();
        if (code == 0)
        {
            die.next = cursor.position();
            return die;
        }

        const auto it = unit.abbreviations->entries.find(code);
        if (it == unit.abbreviations->entries.end()) fail(std::format("unknown DWARF abbreviation {} at 0x{:X}", code, offset));
        const auto& abbreviation = it->second;
        die.tag = abbreviation.tag;
        die.has_children = abbreviation.has_children;

        // Offsets and slots are a plain constant or a small expression, depending on the compiler.
        const auto to_constant = [](const Value& value) -> std::optional<uint64_t> {
            if (value.kind == Value::Kind::Constant) return value.constant;
            if (value.kind != Value::Kind::Block || value.block.empty()) return std::nullopt;

            constexpr uint8_t op_constu = 0x10;
            constexpr uint8_t op_plus_uconst = 0x23;
            constexpr uint8_t op_lit0 = 0x30;
            constexpr uint8_t op_lit31 = 0x4f;
            const auto operation = value.block[0];
            if (operation == op_constu || operation == op_plus_uconst) return Cursor{value.block, 1}.uleb();
            if (operation >= op_lit0 && operation <= op_lit31) return operation - op_lit0;
            return std::nullopt;
        };

        for (uint32_t i = 0; i < abbreviation.attribute_count; ++i)
        {
            const auto& attribute = unit.abbreviations->attributes[abbreviation.first_attribute + i];
            const auto value = read_value(unit, cursor, attribute.form, attribute.implicit_value);
            const bool is_reference = value.kind == Value::Kind::Reference;

            switch (attribute.name)
            {
            case Attr::Name:
                die.name = value.string;
                break;
            case Attr::Sibling:
                if (is_reference) die.sibling = value.constant;
                break;
            case Attr::Type:
                if (is_reference) die.type = value.constant;
                break;
            case Attr::Specification:
                if (is_reference) die.specification = value.constant;
                break;
            case Attr::ContainingType:
                if (is_reference) die.containing_type = value.constant;
                break;
            case Attr::ByteSize:
                die.byte_size = to_constant(value);
                break;
            case Attr::BitSize:
                die.bit_size = to_constant(value);
                break;
            case Attr::BitOffset:
                die.bit_offset = to_constant(value);
                break;
            case Attr::DataBitOffset:
                die.data_bit_offset = to_constant(value);
                break;
            case Attr::DataMemberLocation:
                die.member_location = to_constant(value);
                break;
            case Attr::Count:
                die.element_count = to_constant(value);
                break;
            case Attr::UpperBound:
                die.upper_bound = to_constant(value);
                break;
            case Attr::VtableElemLocation:
                die.vtable_slot = to_constant(value);
                break;
            case Attr::Virtuality:
                die.is_virtual = value.constant != 0;
                break;
            case Attr::Declaration:
                die.is_declaration = value.constant != 0;
                break;
            case Attr::External:
                die.is_external = value.constant != 0;
                break;
            case Attr::Artificial:
                die.is_artificial = value.constant != 0;
                break;
            case Attr::Reference:
                die.is_lvalue_ref_qualified = value.constant != 0;
                break;
            case Attr::RvalueReference:
                die.is_rvalue_ref_qualified = value.constant != 0;
                break;
            case Attr::DwoName:
            case Attr::GnuDwoName:
                die.has_split_unit = true;
                break;
            default:
                break;
            }
        }

        die.next = cursor.position();
        return die;
    }

    auto DwarfReader::for_each_child(const DwarfDie& parent, const std::function<void(const DwarfDie&)>& callback) const -> void
    {
        if (!parent.has_children) return;

        const auto end = m_units[parent.unit].end;
        size_t depth = 0;
        for (uint64_t offset = parent.next; offset < end;)
        {
            const auto die = read_die(parent.unit, offset);
            offset = die.next;
            if (die.tag == DwarfTag::Null)
            {
                if (depth == 0) return;
                --depth;
                continue;
            }

            if (depth == 0) callback(die);
            if (!die.has_children) continue;
            if (die.sibling)
                offset = die.sibling;
            else
                ++depth;
        }
    }

    auto DwarfReader::for_each_class_definition(const ClassCallback& callback) -> void
    {
        struct Level
        {
            uint64_t hash{hash_seed};
            std::string_view name{};
            // Types inside functions have no usable qualified name.
            bool is_local{};
        };

        bool has_split_units{};
        std::vector<Level> levels{};
        for (size_t unit_index = 0; unit_index < m_units.size(); ++unit_index)
        {
            levels.assign(1, Level{});
            const auto end = m_units[unit_index].end;
            for (uint64_t offset = m_units[unit_index].first_die; offset < end;)
            {
                const auto die = read_die(unit_index, offset);
                offset = die.next;
                if (die.tag == DwarfTag::Null)
                {
                    if (levels.size() > 1) levels.pop_back();
                    continue;
                }
                has_split_units |= die.has_split_unit;

                const auto& parent = levels.back();
                if (!parent.is_local && die.is_class() && !die.name.empty() && die.is_definition())
                {
                    m_definitions.try_emplace(hash_append(parent.hash, die.name), die.offset);

                    std::string scope{};
                    for (const auto& level : levels)
                    {
                        if (!level.name.empty()) scope.append(level.name).append("::");
                    }
                    callback(die, scope);
                }

                if (!die.has_children) continue;

                Level level{parent.hash, {}, parent.is_local};
                if (is_scope_tag(die.tag))
                {
                    level.hash = hash_scope(parent.hash, die.name);
                    level.name = die.name;
                }
                else if (die.tag == DwarfTag::Subprogram)
                {
                    level.is_local = true;
                }
                levels.push_back(level);
            }
        }

        if (m_definitions.empty() && has_split_units) fail("the debug info is split into .dwo files, which are not supported");
    }

    auto DwarfReader::build_scopes(Unit& unit, size_t unit_index) -> void
    {
        if (unit.scopes_built) return;
        unit.scopes_built = true;

        // Entries that are not a scope still need a level, so that the end markers line up.
        std::vector<size_t> levels{no_scope};
        std::vector<bool> opened_scope{false};
        for (uint64_t offset = unit.first_die; offset < unit.end;)
        {
            const auto die = read_die(unit_index, offset);
            offset = die.next;
            if (die.tag == DwarfTag::Null)
            {
                if (levels.size() == 1) continue;
                if (opened_scope.back()) unit.scopes[levels.back()].end = offset;
                levels.pop_back();
                opened_scope.pop_back();
                continue;
            }
            if (!die.has_children) continue;

            const bool is_scope = is_scope_tag(die.tag);
            const auto parent = levels.back();
            if (is_scope)
            {
                unit.scopes.push_back(Scope{.start = die.offset, .end = unit.end, .parent = parent, .name = die.name, .tag = die.tag});
            }
            levels.push_back(is_scope ? unit.scopes.size() - 1 : parent);
            opened_scope.push_back(is_scope);
        }
    }

    auto DwarfReader::get_enclosing_names(const DwarfDie& die) -> std::vector<std::string_view>
    {
        auto& unit = m_units[die.unit];
        build_scopes(unit, die.unit);

        // Scopes are sorted by start, so the last one before the entry is either around it or a neighbour.
        const auto it = std::lower_bound(unit.scopes.begin(), unit.scopes.end(), die.offset, [](const Scope& scope, uint64_t value) {
            return scope.start < value;
        });
        auto index = it == unit.scopes.begin() ? no_scope : static_cast<size_t>(std::distance(unit.scopes.begin(), it)) - 1;
        while (index != no_scope && die.offset >= unit.scopes[index].end)
        {
            index = unit.scopes[index].parent;
        }

        std::vector<std::string_view> names{};
        for (; index != no_scope; index = unit.scopes[index].parent)
        {
            if (!unit.scopes[index].name.empty()) names.push_back(unit.scopes[index].name);
        }
        std::reverse(names.begin(), names.end());
        return names;
    }

    auto DwarfReader::resolve_definition(const DwarfDie& die) -> DwarfDie
    {
        if (!die.is_class() || die.is_definition()) return die;

        auto hash = hash_seed;
        for (const auto& name : get_enclosing_names(die))
        {
            hash = hash_scope(hash, name);
        }
        const auto it = m_definitions.find(hash_append(hash, die.name));
        return it == m_definitions.end() ? die : read_die(it->second);
    }

    auto DwarfReader::strip_wrappers(uint64_t type_offset) const -> std::optional<DwarfDie>
    {
        while (type_offset)
        {
            const auto die = read_die(type_offset);
            switch (die.tag)
            {
            case DwarfTag::Typedef:
            case DwarfTag::TemplateAlias:
            case DwarfTag::ConstType:
            case DwarfTag::VolatileType:
            case DwarfTag::RestrictType:
            case DwarfTag::AtomicType:
                type_offset = die.type;
                break;
            default:
                return die;
            }
        }
        return std::nullopt;
    }

    auto DwarfReader::get_type_size(uint64_t type_offset) -> uint32_t
    {
        const auto stripped = strip_wrappers(type_offset);
        if (!stripped) return 0;

        const auto die = resolve_definition(*stripped);
        if (die.byte_size) return static_cast<uint32_t>(*die.byte_size);

        switch (die.tag)
        {
        case DwarfTag::PointerType:
        case DwarfTag::ReferenceType:
        case DwarfTag::RvalueReferenceType:
            return m_units[die.unit].address_size;
        case DwarfTag::PtrToMemberType: {
            // The Itanium ABI uses two words for functions and one for data.
            const auto target = strip_wrappers(die.type);
            const bool is_function = target && target->tag == DwarfTag::SubroutineType;
            return m_units[die.unit].address_size * (is_function ? 2 : 1);
        }
        case DwarfTag::EnumerationType:
            return get_type_size(die.type);
        case DwarfTag::ArrayType: {
            uint64_t count = 1;
            for_each_child(die, [&](const DwarfDie& child) {
                if (child.tag != DwarfTag::SubrangeType) return;
                count *= child.element_count ? *child.element_count : child.upper_bound ? *child.upper_bound + 1 : 0;
            });
            return static_cast<uint32_t>(count * get_type_size(die.type));
        }
        default:
            return 0;
        }
    }
} // namespace RC::UVTD
