#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <Unreal/NameTypes.hpp>

namespace RC::Unreal
{
    class FProperty;
    class UDataTable;
    class UEnum;
    class UObject;
    class UStruct;
} // namespace RC::Unreal

namespace RC
{
    // Reads and changes the rows of a data table for the GUI.
    // The game can free the rows at any time, so they are only accessed on the game thread.
    // The GUI gets copies of the values, and its changes are made in the next tick.
    class DataTableEditor : public std::enable_shared_from_this<DataTableEditor>
    {
      public:
        enum class State : uint8_t
        {
            Loading,
            Ready,
            NoRowStruct,
            // The names in the game have a different size than the names in this build of UE4SS.
            UnsupportedNames,
            // There is no tick function to access the table in.
            Unavailable,
            TableDestroyed,
            Failed,
        };

        enum class ValueKind : uint8_t
        {
            Text,
            Number,
            Bool,
            Enum,
            Object,
            Struct,
            Array,
            Set,
            Map,
        };

        // The index of a property, followed by the indexes of the properties and elements inside of it.
        using ValuePath = std::vector<int32_t>;

        struct EnumEntry
        {
            int64_t value{};
            std::string name{};
        };
        using EnumEntries = std::vector<EnumEntry>;

        // An object that can be checked for being alive after it may have been destroyed.
        struct ObjectLink
        {
            Unreal::UObject* object{};
            int32_t index{-1};
            Unreal::FName name{};

            ObjectLink() = default;
            // The object must be alive.
            explicit ObjectLink(Unreal::UObject* object);

            auto is_alive() const -> bool;
        };

        struct Value
        {
            std::string text{};
            int64_t enum_value{};
            ObjectLink object{};
        };

        struct PropertyInfo
        {
            Unreal::FProperty* property{};
            std::string name{};
            // The name of the property in the game, which is longer than the shown name in structs that were made in the editor.
            std::string internal_name{};
            std::string type{};
            ValueKind kind{};
            bool is_static_array{};
            bool is_editable{};
            std::shared_ptr<const EnumEntries> enum_entries{};
        };

        // A value in the selected row.
        struct ValueNode
        {
            ValuePath path{};
            std::string name{};
            PropertyInfo info{};
            Value value{};
            bool can_expand{};
            bool can_add_element{};
            bool can_remove{};
            int32_t num_hidden_children{};
            std::vector<ValueNode> children{};
        };

        struct Row
        {
            Unreal::FName name{};
            std::string text{};
        };

        // What the GUI is showing. Only these values are read.
        struct View
        {
            // Matched against the names of the rows, and also against their values if 'search_values' is set.
            std::string filter{};
            bool search_values{};
            // 0 is the name of the row, and the properties start at 1. The rows are in the order of the table if it's -1.
            int32_t sort_column{-1};
            bool is_sort_descending{};
            // Positions in 'visible_rows' of the snapshot.
            int32_t first_row{};
            int32_t last_row{};
            std::set<ValuePath> expanded_values{};
        };

        struct Snapshot
        {
            State state{};
            std::shared_ptr<const std::vector<PropertyInfo>> columns{};
            std::shared_ptr<const std::vector<Row>> rows{};
            // Indexes into 'rows' of the rows that match the filter, in the order that they are shown.
            std::shared_ptr<const std::vector<int32_t>> visible_rows{};
            // The values of the rows that the GUI asked for, by index into 'rows'.
            std::unordered_map<int32_t, std::shared_ptr<const std::vector<Value>>> values{};
            std::optional<Row> selected_row{};
            std::shared_ptr<const std::vector<ValueNode>> selected_row_values{};
            // Goes up each time that an operation selects a row, so that the GUI can scroll to it.
            uint32_t num_selections{};
            // Between 0 and 1.
            float filter_progress{1.0f};
            // Why the last operation failed. Empty if it didn't.
            std::string error{};
        };

      private:
        // A value in the table. The data isn't valid anymore after the tick.
        struct ValueRef
        {
            const PropertyInfo* info{};
            Unreal::uint8* data{};
            // The path as text, for example 'Items[3].Damage'.
            std::string name{};
            // Changing an element of a set would break the set.
            bool is_in_set{};
        };

        struct RowScan
        {
            struct SortKey
            {
                double number{};
                std::string text{};
            };

            size_t position{};
            bool is_finished{};
            std::vector<int32_t> matches{};
            std::vector<SortKey> sort_keys{};
        };

        struct RowValues
        {
            std::shared_ptr<const std::vector<Value>> values{};
            uint32_t refresh{};
        };

        struct Copy
        {
            size_t position{};
            std::shared_ptr<const std::vector<Row>> rows{};
            std::shared_ptr<const std::vector<int32_t>> visible_rows{};
            std::string text{};
        };

      private:
        ObjectLink m_table_link{};
        Unreal::UDataTable* m_table{};

        // Shared with the GUI, and protected by the mutex.
        std::mutex m_mutex{};
        std::vector<std::function<void()>> m_operations{};
        View m_requested_view{};
        std::shared_ptr<const Snapshot> m_snapshot{};
        std::optional<std::string> m_finished_copy{};
        std::chrono::steady_clock::time_point m_last_used{};
        bool m_is_ticking{};

        // Only used on the game thread.
        View m_view{};
        Snapshot m_state{};
        Unreal::UStruct* m_row_struct{};
        std::unordered_map<Unreal::UStruct*, std::vector<const PropertyInfo*>> m_struct_properties{};
        // The second part of the key is whether it's for a single element of a static array.
        std::map<std::pair<Unreal::FProperty*, bool>, PropertyInfo> m_property_infos{};
        std::unordered_map<Unreal::UEnum*, std::shared_ptr<const EnumEntries>> m_enum_entries{};
        std::unordered_map<int32_t, RowValues> m_row_values{};
        RowScan m_scan{};
        std::optional<Copy> m_copy{};
        std::chrono::steady_clock::time_point m_next_refresh{};
        uint32_t m_refresh{};

      public:
        // The table must be alive.
        explicit DataTableEditor(Unreal::UObject* table);
        DataTableEditor(const DataTableEditor&) = delete;
        DataTableEditor& operator=(const DataTableEditor&) = delete;

        // The functions below can be called from any thread.
      public:
        // Keeps the snapshot up to date for a short while, so it has to be called for as long as the table is shown.
        auto update(const View& view) -> std::shared_ptr<const Snapshot>;

        auto select_row(std::optional<Unreal::FName> row) -> void;
        auto add_row(std::string name) -> void;
        auto duplicate_row(Unreal::FName row, std::string new_name) -> void;
        auto rename_row(Unreal::FName row, std::string new_name) -> void;
        auto remove_row(Unreal::FName row) -> void;
        // Takes the same format as the text of a value.
        auto set_value(Unreal::FName row, ValuePath path, std::string text) -> void;
        auto set_enum_value(Unreal::FName row, ValuePath path, int64_t value) -> void;
        auto add_element(Unreal::FName row, ValuePath array_path) -> void;
        auto remove_element(Unreal::FName row, ValuePath element_path) -> void;
        auto clear_error() -> void;
        // Turns the visible rows into the CSV format that the Unreal editor can import.
        auto copy_visible_rows() -> void;
        // Returns the text once after it has been made.
        auto take_finished_copy() -> std::optional<std::string>;

        auto get_table() const -> const ObjectLink&
        {
            return m_table_link;
        }

      private:
        auto add_operation(std::function<void()> operation) -> void;
        // Like an operation, but it replaces the error of the previous change.
        auto add_change(std::function<void()> change) -> void;
        auto start_ticking() -> void;
        // Returns false when it shouldn't be called again.
        auto tick() -> bool;
        auto update_table(const std::vector<std::function<void()>>& operations, const View& view) -> State;
        auto load_columns() -> void;
        auto refresh_rows() -> void;
        auto update_visible_rows() -> void;
        auto is_row_visible(const Row& row, const std::string& lower_case_filter) -> bool;
        auto make_sort_key(const Row& row) -> RowScan::SortKey;
        auto sort_matches() -> void;
        auto update_row_values() -> void;
        auto update_selected_row() -> void;
        auto update_copy() -> void;

      private:
        auto set_selected_row(Unreal::FName row) -> void;
        auto make_row_name(const std::string& name) const -> Unreal::FName;
        // Throws if the row doesn't exist.
        auto get_row(Unreal::FName row) const -> Unreal::uint8*;

        auto get_properties(Unreal::UStruct* ustruct) -> const std::vector<const PropertyInfo*>&;
        auto get_property_info(Unreal::FProperty* property, bool is_element) -> const PropertyInfo&;
        auto get_enum_entries(Unreal::UEnum* uenum) -> std::shared_ptr<const EnumEntries>;

        auto export_text(const PropertyInfo& info, Unreal::uint8* data) -> std::string;
        auto read_value(const PropertyInfo& info, Unreal::uint8* data) -> Value;
        auto import_text(const ValueRef& value, const std::string& text) -> void;
        auto get_num_children(const ValueRef& value) -> int32_t;
        auto get_child(const ValueRef& parent, int32_t index) -> std::optional<ValueRef>;
        // Throws if the value doesn't exist.
        auto get_value(Unreal::FName row, const ValuePath& path) -> ValueRef;
        auto make_node(const ValueRef& value, ValuePath path) -> ValueNode;
        auto make_child_nodes(const ValueRef& parent, ValueNode& node) -> void;
    };
} // namespace RC
