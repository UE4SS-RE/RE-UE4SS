#include <algorithm>
#include <charconv>
#include <cstring>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <string_view>

#include <DataTableEditor.hpp>
#include <DynamicOutput/DynamicOutput.hpp>
#include <ExceptionHandling.hpp>
#include <Helpers/String.hpp>
#include <UE4SSRuntime.hpp>
#include <Unreal/CoreUObject/UObject/Class.hpp>
#include <Unreal/CoreUObject/UObject/UnrealType.hpp>
#include <Unreal/Engine/UDataTable.hpp>
#include <Unreal/FMemory.hpp>
#include <Unreal/FOutputDevice.hpp>
#include <Unreal/FString.hpp>
#include <Unreal/FText.hpp>
#include <Unreal/FWeakObjectPtr.hpp>
#include <Unreal/Hooks/Hooks.hpp>
#include <Unreal/Property/FEnumProperty.hpp>
#include <Unreal/ScriptContainerLayout.hpp>
#include <Unreal/UKismetNodeHelperLibrary.hpp>
#include <Unreal/UObject.hpp>
#include <Unreal/UObjectArray.hpp>
#include <Unreal/UnrealFlags.hpp>
#include <fmt/format.h>

namespace RC
{
    using namespace RC::Unreal;
    using Clock = std::chrono::steady_clock;

    // How long after the last update the table is still being read.
    static constexpr auto IdleDuration = std::chrono::seconds{2};
    static constexpr auto RefreshInterval = std::chrono::milliseconds{250};
    // Rows that take long to read are refreshed less often, so that this is at most one part in this many of the time.
    static constexpr int RefreshTimeShare = 20;
    // How long each kind of work can take per tick.
    static constexpr auto SliceDuration = std::chrono::milliseconds{2};
    static constexpr int32_t MaxShownElements = 500;

    // Keeps the reason why the engine couldn't import a value.
    class ImportErrors : public FOutputDevice
    {
      public:
        std::string text{};

      public:
        void Virtual_Serialize(const TCHAR* message, ELogVerbosity::Type, const FName&) override
        {
            add(message);
        }
        void Virtual_Serialize(const TCHAR* message, ELogVerbosity::Type, const FName&, const double) override
        {
            add(message);
        }

      private:
        auto add(const TCHAR* message) -> void
        {
            if (message && *message)
            {
                text += text.empty() ? "" : " ";
                text += to_string(ToCharTypePtr(message));
            }
        }
    };

    // Memory for a struct or a property outside of the table.
    template <typename Type>
    class TemporaryValue
    {
      private:
        Type* m_type{};
        uint8* m_data{};

      public:
        explicit TemporaryValue(UScriptStruct* type)
            requires std::is_same_v<Type, UScriptStruct>
            : m_type(type), m_data(static_cast<uint8*>(FMemory::Malloc(type->GetStructureSize(), type->GetMinAlignment())))
        {
            m_type->InitializeStruct(m_data);
        }
        explicit TemporaryValue(FProperty* type)
            requires std::is_same_v<Type, FProperty>
            : m_type(type), m_data(static_cast<uint8*>(type->AllocateAndInitializeValue()))
        {
        }
        ~TemporaryValue()
        {
            if constexpr (std::is_same_v<Type, UScriptStruct>)
            {
                m_type->DestroyStruct(m_data);
                FMemory::Free(m_data);
            }
            else
            {
                m_type->DestroyAndFreeValue(m_data);
            }
        }
        TemporaryValue(const TemporaryValue&) = delete;
        TemporaryValue& operator=(const TemporaryValue&) = delete;

        auto get() const -> uint8*
        {
            return m_data;
        }
    };

    static auto trim(std::string_view text) -> std::string_view
    {
        constexpr std::string_view whitespace = " \t\r\n";
        const auto start = text.find_first_not_of(whitespace);
        return start == text.npos ? std::string_view{} : text.substr(start, text.find_last_not_of(whitespace) - start + 1);
    }

    static auto is_final(DataTableEditor::State state) -> bool
    {
        return state == DataTableEditor::State::Unavailable || state == DataTableEditor::State::TableDestroyed || state == DataTableEditor::State::Failed;
    }

    // Copies one element, also if the property is a static array.
    static auto copy_element(FProperty* property, void* destination, const void* source) -> void
    {
        if (property->HasAnyPropertyFlags(CPF_IsPlainOldData))
        {
            std::memcpy(destination, source, property->GetElementSize());
        }
        else
        {
            property->CopySingleValue(destination, source);
        }
    }

    // Structs that were made in the editor have properties with names like 'Damage_12_0123456789ABCDEF0123456789ABCDEF'.
    static auto remove_name_suffix(const std::string& name) -> std::string
    {
        constexpr size_t guid_length = 32;
        const auto guid_start = name.size() > guid_length ? name.size() - guid_length : 0;
        if (guid_start < 4 || name[guid_start - 1] != '_' || name.find_first_not_of("0123456789ABCDEF", guid_start) != name.npos)
        {
            return name;
        }
        const auto number_end = guid_start - 1;
        const auto last_non_digit = name.find_last_not_of("0123456789", number_end - 1);
        if (last_non_digit == name.npos || last_non_digit == 0 || last_non_digit + 1 == number_end || name[last_non_digit] != '_')
        {
            return name;
        }
        return name.substr(0, last_non_digit);
    }

    static auto get_type_name(FProperty* property) -> std::string
    {
        const auto get_object_name = [](UObject* object) {
            return object ? to_string(object->GetName()) : std::string{"Unknown"};
        };
        const auto property_class = property->GetClass();
        if (property_class.HasAnyCastFlags(CASTCLASS_FEnumProperty))
        {
            return get_object_name(static_cast<FEnumProperty*>(property)->GetEnum());
        }
        if (property_class.HasAnyCastFlags(CASTCLASS_FByteProperty) && static_cast<FByteProperty*>(property)->GetEnum())
        {
            return get_object_name(static_cast<FByteProperty*>(property)->GetEnum());
        }
        if (property_class.HasAnyCastFlags(CASTCLASS_FStructProperty))
        {
            return get_object_name(static_cast<FStructProperty*>(property)->GetStruct());
        }
        if (property_class.HasAnyCastFlags(CASTCLASS_FObjectPropertyBase))
        {
            const auto class_name = get_object_name(static_cast<FObjectPropertyBase*>(property)->GetPropertyClass());
            const auto prefix = property_class.HasAnyCastFlags(CASTCLASS_FSoftObjectProperty)   ? "Soft "
                                : property_class.HasAnyCastFlags(CASTCLASS_FWeakObjectProperty) ? "Weak "
                                : property_class.HasAnyCastFlags(CASTCLASS_FLazyObjectProperty) ? "Lazy "
                                                                                                : "";
            return prefix + class_name;
        }
        if (property_class.HasAnyCastFlags(CASTCLASS_FArrayProperty))
        {
            return fmt::format("Array of {}", get_type_name(static_cast<FArrayProperty*>(property)->GetInner()));
        }
        if (property_class.HasAnyCastFlags(CASTCLASS_FSetProperty))
        {
            return fmt::format("Set of {}", get_type_name(static_cast<FSetProperty*>(property)->GetElementProp()));
        }
        if (property_class.HasAnyCastFlags(CASTCLASS_FMapProperty))
        {
            auto* map_property = static_cast<FMapProperty*>(property);
            return fmt::format("Map of {} to {}", get_type_name(map_property->GetKeyProp()), get_type_name(map_property->GetValueProp()));
        }
        auto name = to_string(property_class.GetName());
        constexpr std::string_view suffix = "Property";
        if (name.size() > suffix.size() && name.ends_with(suffix))
        {
            name.erase(name.size() - suffix.size());
        }
        return name;
    }

    static auto is_signed_integer(FProperty* property) -> bool
    {
        return property->GetClass().HasAnyCastFlags(CASTCLASS_FInt8Property | CASTCLASS_FInt16Property | CASTCLASS_FIntProperty | CASTCLASS_FInt64Property);
    }

    static auto read_enum_value(FProperty* property, const uint8* data) -> int64_t
    {
        const auto size = std::clamp<size_t>(property->GetElementSize(), 1, sizeof(int64_t));
        int64_t value{};
        std::memcpy(&value, data, size);
        if (size < sizeof(value) && property->GetClass().HasAnyCastFlags(CASTCLASS_FEnumProperty) &&
            is_signed_integer(static_cast<FEnumProperty*>(property)->GetUnderlyingProp()))
        {
            const auto num_unused_bits = (sizeof(value) - size) * 8;
            value = static_cast<int64_t>(static_cast<uint64_t>(value) << num_unused_bits) >> num_unused_bits;
        }
        return value;
    }

    static auto write_enum_value(FProperty* property, uint8* data, int64_t value) -> void
    {
        std::memcpy(data, &value, std::clamp<size_t>(property->GetElementSize(), 1, sizeof(value)));
    }

    template <typename NumberType>
    static auto parse_number(std::string_view text) -> std::optional<NumberType>
    {
        NumberType number{};
        const auto* end = text.data() + text.size();
        const auto [parsed_end, error] = std::from_chars(text.data(), end, number);
        return error == std::errc{} && parsed_end == end ? std::optional{number} : std::nullopt;
    }

    // The engine isn't used for this because some versions turn text that isn't a number into 0.
    // Returns false if the text isn't a number or if the number doesn't fit.
    static auto import_number(FProperty* property, uint8* data, std::string_view text) -> bool
    {
        const auto size = std::clamp<size_t>(property->GetElementSize(), 1, sizeof(int64_t));
        const auto num_unused_bits = (sizeof(int64_t) - size) * 8;
        if (property->GetClass().HasAnyCastFlags(CASTCLASS_FFloatProperty | CASTCLASS_FDoubleProperty | CASTCLASS_FLargeWorldCoordinatesRealProperty))
        {
            const auto number = parse_number<double>(text);
            const auto small_number = static_cast<float>(number.value_or(0.0));
            if (number)
            {
                std::memcpy(data, size == sizeof(float) ? static_cast<const void*>(&small_number) : &*number, size);
            }
            return number.has_value();
        }
        if (is_signed_integer(property))
        {
            const auto number = parse_number<int64_t>(text);
            if (!number || *number > (std::numeric_limits<int64_t>::max() >> num_unused_bits) ||
                *number < (std::numeric_limits<int64_t>::min() >> num_unused_bits))
            {
                return false;
            }
            std::memcpy(data, &*number, size);
            return true;
        }
        const auto number = parse_number<uint64_t>(text);
        if (!number || *number > (std::numeric_limits<uint64_t>::max() >> num_unused_bits))
        {
            return false;
        }
        std::memcpy(data, &*number, size);
        return true;
    }

    static auto get_linked_object(FProperty* property, const uint8* data) -> UObject*
    {
        const auto property_class = property->GetClass();
        if (property_class.HasAnyCastFlags(CASTCLASS_FWeakObjectProperty | CASTCLASS_FLazyObjectProperty | CASTCLASS_FSoftObjectProperty))
        {
            // Lazy and soft pointers start with a weak pointer to the object, if it has been loaded.
            return reinterpret_cast<const FWeakObjectPtr*>(data)->Get();
        }
        UObject* object{};
        std::memcpy(&object, data, sizeof(object));
        return object;
    }

    DataTableEditor::ObjectLink::ObjectLink(UObject* in_object) : object(in_object), index(in_object->GetInternalIndex()), name(in_object->GetNamePrivate())
    {
    }

    auto DataTableEditor::ObjectLink::is_alive() const -> bool
    {
        // The object can't be read until the object array shows that it still exists.
        const auto* item = object ? FUObjectArray::IndexToObject(index) : nullptr;
        return item && item->GetUObject() == object && !item->IsUnreachable() && object->GetNamePrivate() == name;
    }

    DataTableEditor::DataTableEditor(UObject* table)
        : m_table_link(table), m_table(static_cast<UDataTable*>(table)), m_snapshot(std::make_shared<const Snapshot>())
    {
    }

    auto DataTableEditor::update(const View& view) -> std::shared_ptr<const Snapshot>
    {
        bool needs_to_start{};
        {
            std::lock_guard lock{m_mutex};
            m_last_used = Clock::now();
            m_requested_view = view;
            needs_to_start = !m_is_ticking && !is_final(m_snapshot->state);
            m_is_ticking = m_is_ticking || needs_to_start;
        }
        if (needs_to_start)
        {
            start_ticking();
        }
        std::lock_guard lock{m_mutex};
        return m_snapshot;
    }

    auto DataTableEditor::start_ticking() -> void
    {
        // The callback shares ownership, so the editor can be let go of while the callback is running.
        const auto callback = [editor = shared_from_this()](auto& data, auto&&...) {
            if (!editor->tick())
            {
                data.RemoveSelf();
            }
        };
        const Hook::FCallbackOptions options{false, false, STR("UE4SS"), STR("DataTableEditor")};
        const auto callback_id = UE4SSRuntime::IsEngineTickAvailable() ? Hook::RegisterEngineTickPostCallback(callback, options)
                                                                       : Hook::RegisterGameViewportClientTickPostCallback(callback, options);
        if (callback_id == Hook::ERROR_ID)
        {
            std::lock_guard lock{m_mutex};
            m_snapshot = std::make_shared<const Snapshot>(Snapshot{.state = State::Unavailable});
            m_is_ticking = false;
        }
    }

    auto DataTableEditor::take_finished_copy() -> std::optional<std::string>
    {
        std::lock_guard lock{m_mutex};
        return std::exchange(m_finished_copy, std::nullopt);
    }

    auto DataTableEditor::add_operation(std::function<void()> operation) -> void
    {
        std::lock_guard lock{m_mutex};
        m_operations.emplace_back(std::move(operation));
    }

    auto DataTableEditor::add_change(std::function<void()> change) -> void
    {
        add_operation([this, change = std::move(change)] {
            m_state.error.clear();
            change();
        });
    }

    auto DataTableEditor::clear_error() -> void
    {
        add_change([] {
        });
    }

    auto DataTableEditor::select_row(std::optional<FName> row) -> void
    {
        add_operation([this, row] {
            m_state.selected_row = row ? std::optional{Row{*row, to_string(FName{*row}.ToString())}} : std::nullopt;
        });
    }

    auto DataTableEditor::add_row(std::string name) -> void
    {
        add_change([this, name = std::move(name)] {
            const auto row = make_row_name(name);
            UScriptStruct* row_struct = m_table->GetRowStruct();
            const TemporaryValue<UScriptStruct> new_row{row_struct};
            m_table->AddRow(row, new_row.get(), row_struct);
            set_selected_row(row);
        });
    }

    auto DataTableEditor::duplicate_row(FName row, std::string new_name) -> void
    {
        add_change([this, row, new_name = std::move(new_name)] {
            const auto* row_data = get_row(row);
            const auto new_row = make_row_name(new_name);
            m_table->AddRow(new_row, row_data, m_table->GetRowStruct());
            set_selected_row(new_row);
        });
    }

    auto DataTableEditor::rename_row(FName row, std::string new_name) -> void
    {
        add_change([this, row, new_name = std::move(new_name)] {
            get_row(row);
            const auto new_row = make_row_name(new_name);
            // The data stays where it is, so that pointers to the row that the game has kept are still valid.
            auto& row_map = m_table->GetRowMap();
            uint8* row_data{};
            row_map.RemoveAndCopyValue(row, row_data);
            row_map.Add(new_row, row_data);
            set_selected_row(new_row);
        });
    }

    auto DataTableEditor::remove_row(FName row) -> void
    {
        add_change([this, row] {
            get_row(row);
            m_table->RemoveRow(row);
        });
    }

    auto DataTableEditor::set_value(FName row, ValuePath path, std::string text) -> void
    {
        add_change([this, row, path = std::move(path), text = std::move(text)] {
            import_text(get_value(row, path), text);
        });
    }

    auto DataTableEditor::set_enum_value(FName row, ValuePath path, int64_t enum_value) -> void
    {
        add_change([this, row, path = std::move(path), enum_value] {
            const auto value = get_value(row, path);
            if (value.info->kind != ValueKind::Enum || value.is_in_set)
            {
                throw std::runtime_error{fmt::format("{} can't be changed.", value.name)};
            }
            write_enum_value(value.info->property, value.data, enum_value);
        });
    }

    auto DataTableEditor::add_element(FName row, ValuePath array_path) -> void
    {
        add_change([this, row, array_path = std::move(array_path)] {
            const auto value = get_value(row, array_path);
            if (value.info->kind != ValueKind::Array || value.info->is_static_array || value.is_in_set)
            {
                throw std::runtime_error{fmt::format("Elements can't be added to {}.", value.name)};
            }
            FScriptArrayHelper{static_cast<FArrayProperty*>(value.info->property), value.data}.AddValue();
        });
    }

    auto DataTableEditor::remove_element(FName row, ValuePath element_path) -> void
    {
        add_change([this, row, element_path = std::move(element_path)] {
            // This throws if the element doesn't exist.
            get_value(row, element_path);
            auto array_path = element_path;
            array_path.pop_back();
            if (array_path.empty())
            {
                return;
            }
            const auto value = get_value(row, array_path);
            if (value.info->kind != ValueKind::Array || value.info->is_static_array || value.is_in_set)
            {
                throw std::runtime_error{fmt::format("Elements can't be removed from {}.", value.name)};
            }
            FScriptArrayHelper{static_cast<FArrayProperty*>(value.info->property), value.data}.RemoveValues(element_path.back());
        });
    }

    auto DataTableEditor::copy_visible_rows() -> void
    {
        add_operation([this] {
            m_copy = Copy{.rows = m_state.rows, .visible_rows = m_state.visible_rows, .text = "---"};
            for (const auto& column : *m_state.columns)
            {
                m_copy->text += fmt::format(",{}", column.name);
            }
            m_copy->text += '\n';
        });
    }

    auto DataTableEditor::set_selected_row(FName row) -> void
    {
        m_state.selected_row = Row{row, to_string(row.ToString())};
        ++m_state.num_selections;
    }

    auto DataTableEditor::make_row_name(const std::string& name) const -> FName
    {
        const auto trimmed_name = std::string{trim(name)};
        if (trimmed_name.size() >= NAME_SIZE)
        {
            throw std::runtime_error{"The name of the row is too long."};
        }
        const auto row = trimmed_name.empty() ? FName{} : FName{ensure_str(trimmed_name).c_str(), FNAME_Add};
        if (row == FName{})
        {
            throw std::runtime_error{"A row needs a name, and it can't be 'None'."};
        }
        if (m_table->GetRowMap().Find(row))
        {
            throw std::runtime_error{fmt::format("There already is a row with the name '{}'.", trimmed_name)};
        }
        return row;
    }

    auto DataTableEditor::get_row(FName row) const -> uint8*
    {
        auto* row_data = m_table->FindRowUnchecked(row);
        if (!row_data)
        {
            throw std::runtime_error{fmt::format("The row '{}' doesn't exist anymore.", to_string(row.ToString()))};
        }
        return row_data;
    }

    auto DataTableEditor::tick() -> bool
    {
        std::vector<std::function<void()>> operations{};
        View view{};
        {
            std::lock_guard lock{m_mutex};
            operations = std::exchange(m_operations, {});
            view = m_requested_view;
            if (operations.empty() && Clock::now() - m_last_used > IdleDuration)
            {
                m_is_ticking = false;
                return false;
            }
        }

        try
        {
            m_state.state = update_table(operations, view);
        }
        catch (const std::exception& e)
        {
            UE4SS_ERROR_OUTPUTTER()
            m_state.state = State::Failed;
        }

        auto snapshot = std::make_shared<const Snapshot>(m_state);
        std::lock_guard lock{m_mutex};
        m_snapshot = std::move(snapshot);
        if (m_copy && m_copy->position >= m_copy->visible_rows->size())
        {
            m_finished_copy = std::move(m_copy->text);
            m_copy = std::nullopt;
        }
        m_is_ticking = !is_final(m_state.state);
        return m_is_ticking;
    }

    auto DataTableEditor::update_table(const std::vector<std::function<void()>>& operations, const View& view) -> State
    {
        if (!m_table_link.is_alive())
        {
            return State::TableDestroyed;
        }
        if (m_table->HasAnyFlags(static_cast<EObjectFlags>(RF_NeedLoad | RF_NeedPostLoad)))
        {
            return State::Loading;
        }
        if (FName::StaticSize() != sizeof(FName))
        {
            return State::UnsupportedNames;
        }
        if (!m_table->GetRowStruct())
        {
            return State::NoRowStruct;
        }
        if (m_row_struct != m_table->GetRowStruct())
        {
            load_columns();
        }

        const auto has_new_filter = view.filter != m_view.filter || view.search_values != m_view.search_values || view.sort_column != m_view.sort_column ||
                                    view.is_sort_descending != m_view.is_sort_descending;
        const auto has_new_expanded_values = view.expanded_values != m_view.expanded_values;
        m_view = view;

        for (const auto& operation : operations)
        {
            try
            {
                operation();
            }
            catch (const std::exception& e)
            {
                m_state.error = e.what();
            }
        }

        const auto now = Clock::now();
        const auto needs_refresh = !operations.empty() || now >= m_next_refresh;
        if (needs_refresh)
        {
            ++m_refresh;
            refresh_rows();
        }
        if (has_new_filter)
        {
            m_scan = {};
        }
        update_visible_rows();
        update_row_values();
        if (needs_refresh || has_new_expanded_values)
        {
            update_selected_row();
        }
        if (needs_refresh)
        {
            const auto end = Clock::now();
            m_next_refresh = end + std::max<Clock::duration>(RefreshInterval, (end - now) * RefreshTimeShare);
        }
        update_copy();
        return State::Ready;
    }

    auto DataTableEditor::load_columns() -> void
    {
        m_row_struct = m_table->GetRowStruct();
        m_struct_properties.clear();
        m_property_infos.clear();
        m_enum_entries.clear();
        m_state.rows = nullptr;
        m_state.selected_row = std::nullopt;

        auto columns = std::make_shared<std::vector<PropertyInfo>>();
        for (const auto* info : get_properties(m_row_struct))
        {
            columns->emplace_back(*info);
        }
        m_state.columns = std::move(columns);
    }

    auto DataTableEditor::refresh_rows() -> void
    {
        auto& row_map = m_table->GetRowMap();
        auto has_changed = !m_state.rows || m_state.rows->size() != static_cast<size_t>(row_map.Num());
        if (!has_changed)
        {
            auto it = m_state.rows->begin();
            for (const auto& pair : row_map)
            {
                if (!(it->name == pair.Key))
                {
                    has_changed = true;
                    break;
                }
                ++it;
            }
        }

        if (has_changed)
        {
            auto rows = std::make_shared<std::vector<Row>>();
            rows->reserve(row_map.Num());
            for (const auto& pair : row_map)
            {
                rows->emplace_back(Row{pair.Key, to_string(FName{pair.Key}.ToString())});
            }
            m_state.rows = std::move(rows);
            m_state.visible_rows = std::make_shared<const std::vector<int32_t>>();
            m_row_values.clear();
            m_scan = {};
        }
        if (m_state.selected_row && !m_table->FindRowUnchecked(m_state.selected_row->name))
        {
            m_state.selected_row = std::nullopt;
        }
    }

    auto DataTableEditor::is_row_visible(const Row& row, const std::string& lower_case_filter) -> bool
    {
        // The selected row is always shown, so that a new row doesn't disappear right away.
        if (lower_case_filter.empty() || to_lower_case(row.text).contains(lower_case_filter) ||
            (m_state.selected_row && m_state.selected_row->name == row.name))
        {
            return true;
        }
        auto* row_data = m_view.search_values ? m_table->FindRowUnchecked(row.name) : nullptr;
        return row_data && std::ranges::any_of(*m_state.columns, [&](const auto& column) {
                   return to_lower_case(read_value(column, column.property->template ContainerPtrToValuePtr<uint8>(row_data)).text).contains(lower_case_filter);
               });
    }

    auto DataTableEditor::make_sort_key(const Row& row) -> RowScan::SortKey
    {
        RowScan::SortKey key{};
        if (m_view.sort_column == 0)
        {
            key.text = to_lower_case(row.text);
            return key;
        }
        const auto& column = m_state.columns->at(m_view.sort_column - 1);
        auto* row_data = m_table->FindRowUnchecked(row.name);
        if (!row_data)
        {
            return key;
        }
        const auto value = read_value(column, column.property->ContainerPtrToValuePtr<uint8>(row_data));
        if (column.kind == ValueKind::Number)
        {
            key.number = parse_number<double>(value.text).value_or(0.0);
        }
        else
        {
            key.text = to_lower_case(value.text);
        }
        return key;
    }

    auto DataTableEditor::update_visible_rows() -> void
    {
        if (m_scan.is_finished)
        {
            return;
        }
        const auto& rows = *m_state.rows;
        const auto lower_case_filter = to_lower_case(m_view.filter);
        const auto is_sorted = m_view.sort_column >= 0 && static_cast<size_t>(m_view.sort_column) <= m_state.columns->size();
        const auto slice_end = Clock::now() + SliceDuration;
        while (m_scan.position < rows.size())
        {
            const auto& row = rows[m_scan.position];
            if (is_row_visible(row, lower_case_filter))
            {
                m_scan.matches.emplace_back(static_cast<int32_t>(m_scan.position));
                if (is_sorted)
                {
                    m_scan.sort_keys.emplace_back(make_sort_key(row));
                }
            }
            ++m_scan.position;
            if (Clock::now() >= slice_end)
            {
                break;
            }
        }

        m_scan.is_finished = m_scan.position >= rows.size();
        m_state.filter_progress = m_scan.is_finished ? 1.0f : static_cast<float>(m_scan.position) / static_cast<float>(rows.size());
        if (m_scan.is_finished && is_sorted)
        {
            sort_matches();
        }
        // The previous rows stay until the new order is known.
        if (m_scan.is_finished || !is_sorted)
        {
            m_state.visible_rows = std::make_shared<const std::vector<int32_t>>(m_scan.matches);
        }
    }

    auto DataTableEditor::sort_matches() -> void
    {
        std::vector<size_t> order(m_scan.matches.size());
        std::iota(order.begin(), order.end(), size_t{});
        std::ranges::stable_sort(order, [&](size_t left_index, size_t right_index) {
            const auto& left = m_scan.sort_keys[m_view.is_sort_descending ? right_index : left_index];
            const auto& right = m_scan.sort_keys[m_view.is_sort_descending ? left_index : right_index];
            return left.number != right.number ? left.number < right.number : left.text < right.text;
        });
        std::vector<int32_t> sorted_matches{};
        sorted_matches.reserve(order.size());
        for (const auto index : order)
        {
            sorted_matches.emplace_back(m_scan.matches[index]);
        }
        m_scan.matches = std::move(sorted_matches);
        m_scan.sort_keys = {};
    }

    auto DataTableEditor::update_row_values() -> void
    {
        const auto& visible_rows = *m_state.visible_rows;
        const auto num_visible_rows = static_cast<int32_t>(visible_rows.size());
        const auto first_row = std::clamp(m_view.first_row, 0, num_visible_rows);
        const auto last_row = std::clamp(m_view.last_row, first_row, num_visible_rows);

        std::unordered_map<int32_t, RowValues> row_values{};
        for (auto i = first_row; i < last_row; ++i)
        {
            row_values.emplace(visible_rows[i], std::move(m_row_values[visible_rows[i]]));
        }
        m_row_values = std::move(row_values);

        // Rows without values go first, so that they don't have to wait for the others to be refreshed.
        const auto slice_end = Clock::now() + SliceDuration;
        auto is_out_of_time = false;
        for (const auto has_values : {false, true})
        {
            for (auto i = first_row; i < last_row && !is_out_of_time; ++i)
            {
                auto& entry = m_row_values[visible_rows[i]];
                if (static_cast<bool>(entry.values) != has_values || entry.refresh == m_refresh)
                {
                    continue;
                }
                auto values = std::make_shared<std::vector<Value>>();
                if (auto* row_data = m_table->FindRowUnchecked((*m_state.rows)[visible_rows[i]].name))
                {
                    for (const auto& column : *m_state.columns)
                    {
                        values->emplace_back(read_value(column, column.property->ContainerPtrToValuePtr<uint8>(row_data)));
                    }
                }
                entry.values = std::move(values);
                entry.refresh = m_refresh;
                is_out_of_time = Clock::now() >= slice_end;
            }
        }

        m_state.values.clear();
        for (const auto& [row, entry] : m_row_values)
        {
            if (entry.values)
            {
                m_state.values.emplace(row, entry.values);
            }
        }
    }

    auto DataTableEditor::update_selected_row() -> void
    {
        if (!m_state.selected_row)
        {
            m_state.selected_row_values = nullptr;
            return;
        }
        auto* row_data = get_row(m_state.selected_row->name);
        auto nodes = std::make_shared<std::vector<ValueNode>>();
        const auto& properties = get_properties(m_row_struct);
        for (size_t i = 0; i < properties.size(); ++i)
        {
            const ValueRef value{properties[i], properties[i]->property->ContainerPtrToValuePtr<uint8>(row_data), properties[i]->name};
            nodes->emplace_back(make_node(value, {static_cast<int32_t>(i)}));
        }
        m_state.selected_row_values = std::move(nodes);
    }

    auto DataTableEditor::update_copy() -> void
    {
        if (!m_copy)
        {
            return;
        }
        const auto slice_end = Clock::now() + SliceDuration;
        while (m_copy->position < m_copy->visible_rows->size() && Clock::now() < slice_end)
        {
            const auto& row = (*m_copy->rows)[(*m_copy->visible_rows)[m_copy->position]];
            ++m_copy->position;
            auto* row_data = m_table->FindRowUnchecked(row.name);
            if (!row_data)
            {
                continue;
            }
            m_copy->text += row.text;
            for (const auto& column : *m_state.columns)
            {
                m_copy->text += ",\"";
                for (const auto character : export_text(column, column.property->ContainerPtrToValuePtr<uint8>(row_data)))
                {
                    m_copy->text.append(character == '"' ? 2 : 1, character);
                }
                m_copy->text += '"';
            }
            m_copy->text += '\n';
        }
    }

    auto DataTableEditor::get_properties(UStruct* ustruct) -> const std::vector<const PropertyInfo*>&
    {
        auto [it, was_added] = m_struct_properties.try_emplace(ustruct);
        if (was_added && ustruct)
        {
            for (FProperty* property : TFieldRange<FProperty>(ustruct, EFieldIterationFlags::Default))
            {
                it->second.emplace_back(&get_property_info(property, false));
            }
        }
        return it->second;
    }

    auto DataTableEditor::get_property_info(FProperty* property, bool is_element) -> const PropertyInfo&
    {
        auto [it, was_added] = m_property_infos.try_emplace({property, is_element});
        auto& info = it->second;
        if (!was_added)
        {
            return info;
        }
        info.property = property;
        info.internal_name = to_string(property->GetName());
        info.name = remove_name_suffix(info.internal_name);
        info.type = get_type_name(property);
        if (property->GetArrayDim() > 1 && !is_element)
        {
            info.kind = ValueKind::Array;
            info.type += fmt::format("[{}]", property->GetArrayDim());
            info.is_static_array = true;
            return info;
        }

        const auto property_class = property->GetClass();
        info.is_editable = !property_class.HasAnyCastFlags(CASTCLASS_FDelegateProperty | CASTCLASS_FMulticastDelegateProperty);
        if (property_class.HasAnyCastFlags(CASTCLASS_FBoolProperty))
        {
            info.kind = ValueKind::Bool;
        }
        else if (property_class.HasAnyCastFlags(CASTCLASS_FEnumProperty | CASTCLASS_FByteProperty))
        {
            UEnum* uenum = property_class.HasAnyCastFlags(CASTCLASS_FEnumProperty) ? static_cast<FEnumProperty*>(property)->GetEnum()
                                                                                  : static_cast<FByteProperty*>(property)->GetEnum();
            info.kind = uenum ? ValueKind::Enum : ValueKind::Number;
            info.enum_entries = uenum ? get_enum_entries(uenum) : nullptr;
        }
        else if (property_class.HasAnyCastFlags(CASTCLASS_FNumericProperty))
        {
            info.kind = ValueKind::Number;
        }
        else if (property_class.HasAnyCastFlags(CASTCLASS_FObjectPropertyBase | CASTCLASS_FInterfaceProperty))
        {
            info.kind = ValueKind::Object;
        }
        else if (property_class.HasAnyCastFlags(CASTCLASS_FStructProperty))
        {
            info.kind = ValueKind::Struct;
        }
        else if (property_class.HasAnyCastFlags(CASTCLASS_FArrayProperty))
        {
            info.kind = ValueKind::Array;
        }
        else if (property_class.HasAnyCastFlags(CASTCLASS_FSetProperty))
        {
            info.kind = ValueKind::Set;
        }
        else if (property_class.HasAnyCastFlags(CASTCLASS_FMapProperty))
        {
            info.kind = ValueKind::Map;
        }
        return info;
    }

    auto DataTableEditor::get_enum_entries(UEnum* uenum) -> std::shared_ptr<const EnumEntries>
    {
        auto& stored_entries = m_enum_entries[uenum];
        if (stored_entries)
        {
            return stored_entries;
        }
        // The names in enums that were made in the editor are like 'NewEnumerator3', so the game has a second set of names for them.
        const auto has_friendly_names = uenum->GetClassPrivate()->GetName() == STR("UserDefinedEnum");
        auto entries = std::make_shared<EnumEntries>();
        for (const auto& pair : uenum->GetEnumNames())
        {
            EnumEntry entry{pair.Value, to_string(FName{pair.Key}.ToString())};
            if (const auto scope_end = entry.name.rfind("::"); scope_end != entry.name.npos)
            {
                entry.name.erase(0, scope_end + 2);
            }
            if (has_friendly_names && entry.value >= 0 && entry.value <= 0xFF)
            {
                if (auto friendly_name = to_string(UKismetNodeHelperLibrary::GetEnumeratorUserFriendlyName(uenum, static_cast<uint8>(entry.value)));
                    !friendly_name.empty())
                {
                    entry.name = std::move(friendly_name);
                }
            }
            entries->emplace_back(std::move(entry));
        }
        // The engine adds this entry to every enum, and it isn't a real value.
        if (!entries->empty() && (entries->back().name == "MAX" || entries->back().name.ends_with("_MAX")))
        {
            entries->pop_back();
        }
        stored_entries = std::move(entries);
        return stored_entries;
    }

    auto DataTableEditor::export_text(const PropertyInfo& info, uint8* data) -> std::string
    {
        const auto export_element = [&](uint8* element) {
            FString text{};
            // Values that are the same as the default are left out of structs, unless the default is the value itself.
            info.property->ExportTextItem(text, element, element, m_table, PPF_None);
            return to_string(ToCharTypePtr(*text));
        };
        if (!info.is_static_array)
        {
            return export_element(data);
        }
        std::string text{"("};
        for (int32_t i = 0; i < info.property->GetArrayDim(); ++i)
        {
            text += i > 0 ? "," : "";
            text += export_element(data + static_cast<size_t>(i) * info.property->GetElementSize());
        }
        return text + ')';
    }

    auto DataTableEditor::read_value(const PropertyInfo& info, uint8* data) -> Value
    {
        Value value{};
        if (info.kind == ValueKind::Enum)
        {
            value.enum_value = read_enum_value(info.property, data);
            const auto entry = std::ranges::find(*info.enum_entries, value.enum_value, &EnumEntry::value);
            value.text = entry != info.enum_entries->end() ? entry->name : export_text(info, data);
        }
        else if (!info.is_static_array && info.property->GetClass().HasAnyCastFlags(CASTCLASS_FTextProperty))
        {
            // The exported text would also have the key of the translation.
            value.text = to_string(reinterpret_cast<const FText*>(data)->ToString());
        }
        else
        {
            value.text = export_text(info, data);
        }

        if (info.kind == ValueKind::Object)
        {
            if (auto* object = get_linked_object(info.property, data))
            {
                value.object = ObjectLink{object};
            }
        }
        return value;
    }

    auto DataTableEditor::import_text(const ValueRef& value, const std::string& text) -> void
    {
        if (!value.info->is_editable || value.is_in_set)
        {
            throw std::runtime_error{fmt::format("{} can't be changed.", value.name)};
        }
        if (value.info->kind == ValueKind::Enum)
        {
            const auto entry = std::ranges::find(*value.info->enum_entries, text, &EnumEntry::name);
            if (entry != value.info->enum_entries->end())
            {
                write_enum_value(value.info->property, value.data, entry->value);
                return;
            }
        }
        if (value.info->kind == ValueKind::Number)
        {
            if (!import_number(value.info->property, value.data, trim(text)))
            {
                throw std::runtime_error{fmt::format("{} can't be set to '{}'. It isn't a number, or it's too small or too large.", value.name, text)};
            }
            return;
        }

        // The engine can stop halfway if the text is wrong, so the value is only changed after all of the text has been read.
        auto* property = value.info->property;
        const TemporaryValue<FProperty> new_value{property};
        copy_element(property, new_value.get(), value.data);
        const auto is_object = value.info->kind == ValueKind::Object;
        const auto object_text = trim(text).empty() ? std::string_view{"None"} : trim(text);
        const auto native_text = ensure_str(is_object ? std::string{object_text} : text);
        ImportErrors errors{};
        const auto* rest = property->ImportText(FromCharTypePtr<TCHAR>(native_text.c_str()), new_value.get(), PPF_None, m_table, &errors);
        while (rest && (*rest == ' ' || *rest == '\t' || *rest == '\r' || *rest == '\n'))
        {
            ++rest;
        }
        if (!rest || *rest)
        {
            throw std::runtime_error{fmt::format("{} can't be set to '{}'. {}", value.name, text, errors.text)};
        }
        // The engine sets the value to None in this case. Soft references can be to objects that aren't loaded.
        if (is_object && native_text != STR("None") && !property->GetClass().HasAnyCastFlags(CASTCLASS_FSoftObjectProperty) &&
            !get_linked_object(property, new_value.get()))
        {
            throw std::runtime_error{fmt::format("{} can't be set to '{}'. The object wasn't found.", value.name, text)};
        }
        copy_element(property, value.data, new_value.get());
    }

    auto DataTableEditor::get_num_children(const ValueRef& value) -> int32_t
    {
        auto* property = value.info->property;
        if (value.info->is_static_array)
        {
            return property->GetArrayDim();
        }
        switch (value.info->kind)
        {
        case ValueKind::Struct:
            return static_cast<int32_t>(get_properties(static_cast<FStructProperty*>(property)->GetStruct()).size());
        case ValueKind::Array:
            return FScriptArrayHelper{static_cast<FArrayProperty*>(property), value.data}.NumUnchecked();
        case ValueKind::Set:
            return reinterpret_cast<const FScriptSet*>(value.data)->GetMaxIndex();
        case ValueKind::Map:
            return reinterpret_cast<const FScriptMap*>(value.data)->GetMaxIndex();
        default:
            return 0;
        }
    }

    auto DataTableEditor::get_child(const ValueRef& parent, int32_t index) -> std::optional<ValueRef>
    {
        if (index < 0 || index >= get_num_children(parent))
        {
            return std::nullopt;
        }
        auto* property = parent.info->property;
        ValueRef child{.name = fmt::format("{}[{}]", parent.name, index), .is_in_set = parent.is_in_set};
        if (parent.info->is_static_array)
        {
            child.info = &get_property_info(property, true);
            child.data = parent.data + static_cast<size_t>(index) * property->GetElementSize();
            return child;
        }
        switch (parent.info->kind)
        {
        case ValueKind::Struct: {
            child.info = get_properties(static_cast<FStructProperty*>(property)->GetStruct())[index];
            child.data = child.info->property->ContainerPtrToValuePtr<uint8>(parent.data);
            child.name = fmt::format("{}.{}", parent.name, child.info->name);
            return child;
        }
        case ValueKind::Array: {
            child.info = &get_property_info(static_cast<FArrayProperty*>(property)->GetInner(), false);
            child.data = FScriptArrayHelper{static_cast<FArrayProperty*>(property), parent.data}.GetRawPtr(index);
            return child;
        }
        case ValueKind::Set: {
            auto& set = *reinterpret_cast<FScriptSet*>(parent.data);
            if (!set.IsValidIndex(index))
            {
                return std::nullopt;
            }
            auto* element_property = static_cast<FSetProperty*>(property)->GetElementProp();
            child.info = &get_property_info(element_property, false);
            child.data = static_cast<uint8*>(set.GetData(index, ScriptContainerLayout::ComputeSetLayout(element_property)));
            child.is_in_set = true;
            return child;
        }
        case ValueKind::Map: {
            auto& map = *reinterpret_cast<FScriptMap*>(parent.data);
            if (!map.IsValidIndex(index))
            {
                return std::nullopt;
            }
            auto* key_property = static_cast<FMapProperty*>(property)->GetKeyProp();
            auto* value_property = static_cast<FMapProperty*>(property)->GetValueProp();
            auto* pair = static_cast<uint8*>(map.GetData(index, ScriptContainerLayout::ComputeMapLayout(key_property, value_property)));
            child.info = &get_property_info(value_property, false);
            child.data = value_property->ContainerPtrToValuePtr<uint8>(pair);
            child.name = fmt::format("{}[{}]", parent.name, read_value(get_property_info(key_property, false), pair).text);
            return child;
        }
        default:
            return std::nullopt;
        }
    }

    auto DataTableEditor::get_value(FName row, const ValuePath& path) -> ValueRef
    {
        auto* row_data = get_row(row);
        const auto& properties = get_properties(m_row_struct);
        if (path.empty() || path[0] < 0 || static_cast<size_t>(path[0]) >= properties.size())
        {
            throw std::runtime_error{"The value doesn't exist."};
        }
        const auto* info = properties[path[0]];
        ValueRef value{info, info->property->ContainerPtrToValuePtr<uint8>(row_data), info->name};
        for (size_t i = 1; i < path.size(); ++i)
        {
            auto child = get_child(value, path[i]);
            if (!child)
            {
                throw std::runtime_error{fmt::format("The value in {} doesn't exist anymore.", value.name)};
            }
            value = std::move(*child);
        }
        return value;
    }

    auto DataTableEditor::make_node(const ValueRef& value, ValuePath path) -> ValueNode
    {
        ValueNode node{
                .path = std::move(path),
                .name = value.info->name,
                .info = *value.info,
                .value = read_value(*value.info, value.data),
        };
        node.info.is_editable = node.info.is_editable && !value.is_in_set;
        node.can_expand = get_num_children(value) > 0;
        node.can_add_element = node.info.kind == ValueKind::Array && node.info.is_editable;
        if (node.can_expand && m_view.expanded_values.contains(node.path))
        {
            make_child_nodes(value, node);
        }
        return node;
    }

    auto DataTableEditor::make_child_nodes(const ValueRef& parent, ValueNode& node) -> void
    {
        const auto num_children = get_num_children(parent);
        for (int32_t i = 0; i < num_children; ++i)
        {
            if (node.children.size() >= MaxShownElements)
            {
                node.num_hidden_children = num_children - i;
                break;
            }
            // Sets and maps can have empty places.
            const auto child = get_child(parent, i);
            if (!child)
            {
                continue;
            }
            auto path = node.path;
            path.emplace_back(i);
            auto child_node = make_node(*child, std::move(path));
            if (node.info.kind != ValueKind::Struct)
            {
                child_node.name = child->name.substr(parent.name.size());
            }
            child_node.can_remove = node.can_add_element;
            node.children.emplace_back(std::move(child_node));
        }
    }
} // namespace RC
