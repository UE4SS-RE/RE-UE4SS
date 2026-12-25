#include <algorithm>
#include <cmath>
#include <cfloat>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>

#include <DataTableEditor.hpp>
#include <GUI/DataTableWidget.hpp>
#include <GUI/ImGuiUtility.hpp>
#include <Helpers/String.hpp>
#include <Unreal/UObject.hpp>

#include <IconsFontAwesome5.h>
#include <fmt/format.h>
#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

namespace RC::GUI
{
    using namespace RC::Unreal;
    using State = DataTableEditor::State;
    using ValueKind = DataTableEditor::ValueKind;
    using ValuePath = DataTableEditor::ValuePath;
    using ValueNode = DataTableEditor::ValueNode;

    // ImGui can't show more columns than this, and one of them is for the names of the rows.
    static constexpr int MaxValueColumns = 511;
    // Extra rows to read above and below the visible ones, so that they're ready when scrolling.
    static constexpr int NumExtraRows = 20;
    static constexpr size_t MaxCellLength = 300;
    static constexpr size_t MaxTooltipLength = 2000;

    // Without splitting a UTF-8 character.
    static auto limit_length(std::string_view text, size_t max_length) -> std::string_view
    {
        if (text.size() <= max_length)
        {
            return text;
        }
        while (max_length > 0 && (text[max_length] & 0xC0) == 0x80)
        {
            --max_length;
        }
        return text.substr(0, max_length);
    }

    static auto get_cell_text(std::string_view text) -> std::string_view
    {
        text = limit_length(text, MaxCellLength);
        return text.substr(0, text.find_first_of("\r\n"));
    }

    static auto render_text(std::string_view text) -> void
    {
        ImGui::TextUnformatted(text.data(), text.data() + text.size());
    }

    static auto get_text_width(std::string_view text) -> float
    {
        return ImGui::CalcTextSize(text.data(), text.data() + text.size()).x;
    }

    static auto render_tooltip(std::string_view text) -> void
    {
        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(scaled(600.0f));
        render_text(limit_length(text, MaxTooltipLength));
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }

    static auto get_state_text(State state) -> const char*
    {
        switch (state)
        {
        case State::Loading:
            return "Waiting for the game.";
        case State::Ready:
            break;
        case State::NoRowStruct:
            return "This table doesn't have a row struct, so its rows can't be shown.";
        case State::UnsupportedNames:
            return "The rows can't be shown because names in this game have another size than in this build of UE4SS.";
        case State::Unavailable:
            return "Showing the rows needs the EngineTick or GameViewportClientTick hook, and neither is available.";
        case State::TableDestroyed:
            return "The table has been destroyed.";
        case State::Failed:
            return "The table can't be read. See the log for the reason.";
        }
        return "";
    }

    class DataTableWidget::TableView
    {
      private:
        enum class DialogType
        {
            Add,
            Duplicate,
            Rename,
            Remove,
        };

        struct Dialog
        {
            DialogType type{};
            DataTableEditor::Row row{};
            std::string name{};
            std::unordered_set<std::string> lower_case_names{};
            bool needs_to_open{true};
        };

        struct Cell
        {
            FName row{};
            int32_t column{};
        };

        struct CellEdit : Cell
        {
            int num_frames{};
        };

        // The text that is being typed. It's kept here because the value in the table can change in the meantime.
        struct TextEdit
        {
            FName row{};
            ValuePath path{};
            std::string original_text{};
            std::string text{};
        };

      private:
        std::shared_ptr<DataTableEditor> m_editor{};
        std::shared_ptr<const DataTableEditor::Snapshot> m_snapshot{};
        DataTableEditor::View m_view{};
        std::string m_name{};
        std::vector<float> m_column_widths{};
        std::optional<Dialog> m_dialog{};
        std::optional<CellEdit> m_cell_edit{};
        std::optional<TextEdit> m_text_edit{};
        std::optional<Cell> m_enum_cell{};
        // The value in the row editor that should get the keyboard focus.
        std::optional<ValuePath> m_path_to_focus{};
        int m_menu_column{-1};
        uint32_t m_num_selections{};
        float m_rows_height{};
        bool m_is_row_editor_shown{};
        bool m_needs_to_scroll{};
        bool m_needs_enum_popup{};
        bool m_wants_window{};
        bool m_is_open{true};
        UObject* m_clicked_object{};

      public:
        explicit TableView(UObject* table) : m_editor(std::make_shared<DataTableEditor>(table)), m_name(to_string(table->GetName()))
        {
        }

        auto shows(UObject* table) const -> bool
        {
            return m_editor->get_table().object == table && m_editor->get_table().is_alive();
        }

        auto is_open() const -> bool
        {
            return m_is_open;
        }

        // Returns true once after the button for opening the table in a window was clicked.
        auto take_wants_window() -> bool
        {
            return std::exchange(m_wants_window, false);
        }

        auto render_window() -> UObject*
        {
            UObject* clicked_object{};
            ImGui::SetNextWindowSize({scaled(1000.0f), scaled(600.0f)}, ImGuiCond_FirstUseEver);
            const auto title = fmt::format("Data table: {}###DataTable{}", m_name, static_cast<const void*>(this));
            if (ImGui::Begin(title.c_str(), &m_is_open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings))
            {
                clicked_object = render(false);
            }
            ImGui::End();
            return clicked_object;
        }

        auto render(bool has_window_button) -> UObject*
        {
            m_clicked_object = nullptr;
            m_snapshot = m_editor->update(m_view);
            if (const auto text = m_editor->take_finished_copy())
            {
                ImGui::SetClipboardText(text->c_str());
            }
            if (m_snapshot->state != State::Ready)
            {
                ImGui::TextUnformatted(get_state_text(m_snapshot->state));
                return nullptr;
            }

            if (m_num_selections != m_snapshot->num_selections)
            {
                m_num_selections = m_snapshot->num_selections;
                m_needs_to_scroll = true;
            }

            render_toolbar(has_window_button);
            render_error();
            render_rows_and_editor();
            render_enum_popup();
            render_dialog();
            return m_clicked_object;
        }

      private:
        // Opening the row editor covers a part of the table, so it waits until nothing is happening in the table.
        // A click could also be the first half of a double-click.
        auto should_show_row_editor() const -> bool
        {
            if (!m_snapshot->selected_row)
            {
                return false;
            }
            if (m_is_row_editor_shown || m_path_to_focus)
            {
                return true;
            }
            const auto& io = ImGui::GetIO();
            const auto last_click_time = std::max(io.MouseClickedTime[ImGuiMouseButton_Left], io.MouseClickedTime[ImGuiMouseButton_Right]);
            const auto is_popup_open = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup);
            return !m_cell_edit && !is_popup_open && ImGui::GetTime() - last_click_time > io.MouseDoubleClickTime;
        }

        auto render_rows_and_editor() -> void
        {
            const auto was_row_editor_shown = std::exchange(m_is_row_editor_shown, should_show_row_editor());
            auto height = 0.0f;
            ImGuiChildFlags flags{};
            if (m_is_row_editor_shown)
            {
                const auto available_height = ImGui::GetContentRegionAvail().y;
                const auto min_height = std::floor(scaled(100.0f));
                const auto max_height = std::max(available_height - min_height, min_height);
                if (m_rows_height == 0.0f)
                {
                    m_rows_height = available_height * 0.5f;
                }
                height = std::clamp(m_rows_height, min_height, max_height);
                // A child that can be resized by the user ignores the height that it's given.
                if (was_row_editor_shown && height == m_rows_height)
                {
                    flags = ImGuiChildFlags_ResizeY;
                }
                m_needs_to_scroll |= !was_row_editor_shown;
            }

            // The rows must always be in the same child, otherwise a value that is being edited loses the focus.
            if (ImGui::BeginChild("rows_area", {0.0f, height}, flags, ImGuiWindowFlags_NoSavedSettings))
            {
                render_rows();
            }
            if (m_is_row_editor_shown)
            {
                m_rows_height = ImGui::GetWindowHeight();
            }
            ImGui::EndChild();

            if (m_is_row_editor_shown)
            {
                if (ImGui::BeginChild("row_editor"))
                {
                    render_row_editor();
                }
                ImGui::EndChild();
            }
        }

        auto render_toolbar(bool has_window_button) -> void
        {
            if (ImGui::Button(ICON_FA_PLUS " Add row"))
            {
                open_dialog(DialogType::Add, {});
            }
            ImGui::SameLine();
            if (ImGui::Button(ICON_FA_COPY " Copy as CSV"))
            {
                m_editor->copy_visible_rows();
            }
            ImGui::SetItemTooltip("Copies the rows that are shown, in the format that the Unreal editor can import.");
            if (has_window_button)
            {
                ImGui::SameLine();
                m_wants_window = ImGui::Button(ICON_FA_WINDOW_RESTORE " Open in window");
            }
            ImGui::SameLine();
            ImGui::SetNextItemWidth(scaled(220.0f));
            ImGui::InputTextWithHint("##filter", m_view.search_values ? "Filter by name or value" : "Filter by name", &m_view.filter);
            ImGui::SameLine();
            ImGui::Checkbox("Search values", &m_view.search_values);

            ImGui::SameLine();
            const auto num_rows = m_snapshot->rows->size();
            const auto num_visible_rows = m_snapshot->visible_rows->size();
            if (m_snapshot->filter_progress < 1.0f)
            {
                ImGui::Text("Searching, %d%%", static_cast<int>(m_snapshot->filter_progress * 100.0f));
            }
            else if (num_visible_rows != num_rows)
            {
                ImGui::Text("%zu of %zu rows", num_visible_rows, num_rows);
            }
            else
            {
                ImGui::Text("%zu rows", num_rows);
            }
            ImGui::SameLine();
            ImGui::TextDisabled("(?)");
            ImGui::SetItemTooltip("Click a row to edit its values below the table.\n"
                                  "Double-click a value to edit it in the table.\n"
                                  "Right-click a row for more options.\n"
                                  "Changes are lost when the game is closed or loads the table again.");
        }

        auto render_error() -> void
        {
            if (m_snapshot->error.empty())
            {
                return;
            }
            if (ImGui::SmallButton(ICON_FA_TIMES "##clear_error"))
            {
                m_editor->clear_error();
            }
            ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Text, {1.0f, 0.45f, 0.4f, 1.0f});
            ImGui::PushTextWrapPos(0.0f);
            render_text(limit_length(m_snapshot->error, MaxTooltipLength));
            ImGui::PopTextWrapPos();
            ImGui::PopStyleColor();
        }

        // The widths depend on the values, so this can only be done after the first values have been read.
        auto update_column_widths() -> bool
        {
            if (!m_column_widths.empty())
            {
                return true;
            }
            if (!m_snapshot->visible_rows->empty() && m_snapshot->values.empty())
            {
                return false;
            }
            const auto padding = scaled(24.0f);
            auto name_width = get_text_width("Row name");
            for (const auto& [row, values] : m_snapshot->values)
            {
                name_width = std::max(name_width, get_text_width(get_cell_text((*m_snapshot->rows)[row].text)));
            }
            m_column_widths.emplace_back(std::min(name_width + padding, scaled(300.0f)));
            for (size_t i = 0; i < m_snapshot->columns->size(); ++i)
            {
                auto width = get_text_width((*m_snapshot->columns)[i].name);
                for (const auto& [row, values] : m_snapshot->values)
                {
                    width = i < values->size() ? std::max(width, get_text_width(get_cell_text((*values)[i].text))) : width;
                }
                m_column_widths.emplace_back(std::min(width + padding, scaled(250.0f)));
            }
            return true;
        }

        auto render_headers() -> void
        {
            ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
            for (int column = 0; column < ImGui::TableGetColumnCount(); ++column)
            {
                if (!ImGui::TableSetColumnIndex(column))
                {
                    continue;
                }
                ImGui::PushID(column);
                ImGui::TableHeader(ImGui::TableGetColumnName(column));
                ImGui::PopID();
                if (column > 0 && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
                {
                    const auto& info = (*m_snapshot->columns)[column - 1];
                    ImGui::SetTooltip("%s\n%s", info.internal_name.c_str(), info.type.c_str());
                }
            }
        }

        auto update_sorting() -> void
        {
            auto* sort_specs = ImGui::TableGetSortSpecs();
            if (sort_specs && sort_specs->SpecsDirty)
            {
                sort_specs->SpecsDirty = false;
                m_view.sort_column = sort_specs->SpecsCount > 0 ? sort_specs->Specs[0].ColumnIndex : -1;
                m_view.is_sort_descending = sort_specs->SpecsCount > 0 && sort_specs->Specs[0].SortDirection == ImGuiSortDirection_Descending;
            }
        }

        auto scroll_to_selected_row(float row_height) -> void
        {
            if (!m_needs_to_scroll || !m_snapshot->selected_row || m_snapshot->filter_progress < 1.0f)
            {
                return;
            }
            m_needs_to_scroll = false;
            const auto it = std::ranges::find_if(*m_snapshot->visible_rows, [&](const auto row) {
                return (*m_snapshot->rows)[row].name == m_snapshot->selected_row->name;
            });
            if (it != m_snapshot->visible_rows->end())
            {
                const auto position = static_cast<float>(it - m_snapshot->visible_rows->begin()) * row_height;
                const auto visible_height = ImGui::GetWindowHeight() - row_height - ImGui::GetStyle().ScrollbarSize;
                if (position < ImGui::GetScrollY() || position + row_height > ImGui::GetScrollY() + visible_height)
                {
                    ImGui::SetScrollY(position - visible_height * 0.5f);
                }
            }
        }

        auto render_rows() -> void
        {
            if (!update_column_widths())
            {
                // Without this no values would be read, because the rows aren't shown yet.
                m_view.first_row = 0;
                m_view.last_row = NumExtraRows;
                return;
            }

            const auto num_columns = std::min(static_cast<int>(m_snapshot->columns->size()), MaxValueColumns) + 1;
            constexpr auto table_flags = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable | ImGuiTableFlags_Reorderable |
                                         ImGuiTableFlags_Hideable | ImGuiTableFlags_Sortable | ImGuiTableFlags_SortTristate | ImGuiTableFlags_ScrollX |
                                         ImGuiTableFlags_ScrollY | ImGuiTableFlags_NoSavedSettings;
            if (!ImGui::BeginTable("rows", num_columns, table_flags))
            {
                return;
            }
            ImGui::TableSetupScrollFreeze(1, 1);
            ImGui::TableSetupColumn("Row name",
                                    ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoReorder | ImGuiTableColumnFlags_NoHide,
                                    m_column_widths[0]);
            for (int i = 1; i < num_columns; ++i)
            {
                ImGui::TableSetupColumn((*m_snapshot->columns)[i - 1].name.c_str(), ImGuiTableColumnFlags_WidthFixed, m_column_widths[i]);
            }
            render_headers();
            update_sorting();

            const auto row_height = ImGui::GetTextLineHeight() + ImGui::GetStyle().CellPadding.y * 2.0f;
            scroll_to_selected_row(row_height);

            const auto num_rows = static_cast<int>(m_snapshot->visible_rows->size());
            auto first_row = num_rows;
            auto last_row = 0;
            ImGuiListClipper clipper{};
            clipper.Begin(num_rows, row_height);
            while (clipper.Step())
            {
                first_row = std::min(first_row, clipper.DisplayStart);
                last_row = std::max(last_row, clipper.DisplayEnd);
                for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i)
                {
                    render_row((*m_snapshot->visible_rows)[i], num_columns);
                }
            }
            ImGui::EndTable();
            m_view.first_row = std::max(first_row - NumExtraRows, 0);
            m_view.last_row = last_row + NumExtraRows;
        }

        auto render_row(int32_t row_index, int num_columns) -> void
        {
            const auto& row = (*m_snapshot->rows)[row_index];
            const auto values_it = m_snapshot->values.find(row_index);
            const auto* values = values_it != m_snapshot->values.end() ? values_it->second.get() : nullptr;
            const auto get_value = [&](int column) -> const DataTableEditor::Value* {
                return values && column > 0 && static_cast<size_t>(column) <= values->size() ? &(*values)[column - 1] : nullptr;
            };

            ImGui::PushID(row_index);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            const auto is_selected = m_snapshot->selected_row && m_snapshot->selected_row->name == row.name;
            constexpr auto selectable_flags =
                    ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap | ImGuiSelectableFlags_AllowDoubleClick;
            if (ImGui::Selectable(row.text.c_str(), is_selected, selectable_flags))
            {
                const auto column = ImGui::TableGetHoveredColumn();
                if (!ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
                {
                    m_editor->select_row(row.name);
                }
                else if (column == 0)
                {
                    open_dialog(DialogType::Rename, row);
                }
                else if (const auto* value = get_value(column))
                {
                    edit_cell(row.name, column, *value);
                }
            }
            if (ImGui::IsItemClicked(ImGuiMouseButton_Right))
            {
                m_menu_column = ImGui::TableGetHoveredColumn();
                m_editor->select_row(row.name);
            }
            if (ImGui::BeginPopupContextItem("row_menu"))
            {
                render_row_menu(row, get_value(m_menu_column));
                ImGui::EndPopup();
            }

            for (int column = 1; column < num_columns; ++column)
            {
                if (!ImGui::TableSetColumnIndex(column))
                {
                    continue;
                }
                if (const auto* value = get_value(column))
                {
                    render_cell(row.name, column, *value);
                }
                else
                {
                    ImGui::TextDisabled("...");
                }
            }
            ImGui::PopID();
        }

        auto render_cell(FName row, int column, const DataTableEditor::Value& value) -> void
        {
            if (m_cell_edit && m_cell_edit->row == row && m_cell_edit->column == column)
            {
                ImGui::PushID(column);
                ImGui::PushStyleVarY(ImGuiStyleVar_FramePadding, 0.0f);
                ImGui::SetNextItemWidth(-FLT_MIN);
                if (m_cell_edit->num_frames == 0)
                {
                    ImGui::SetKeyboardFocusHere();
                }
                render_text_input(row, {column - 1}, value.text);
                ImGui::PopStyleVar();
                ImGui::PopID();
                // It takes a frame before the field has the focus.
                if (++m_cell_edit->num_frames > 2 && !ImGui::IsItemActive())
                {
                    m_cell_edit = std::nullopt;
                }
                return;
            }

            const auto text = get_cell_text(value.text);
            render_text(text);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip) &&
                (text.size() != value.text.size() || ImGui::GetItemRectSize().x > ImGui::GetColumnWidth()))
            {
                render_tooltip(value.text);
            }
        }

        auto edit_cell(FName row, int column, const DataTableEditor::Value& value) -> void
        {
            const auto& info = (*m_snapshot->columns)[column - 1];
            if (!info.is_editable)
            {
                return;
            }
            if (info.kind == ValueKind::Bool)
            {
                m_editor->set_value(row, {column - 1}, value.text == "True" ? "False" : "True");
            }
            else if (info.kind == ValueKind::Enum)
            {
                m_enum_cell = Cell{row, column};
                m_needs_enum_popup = true;
            }
            else if (value.text.find('\n') != value.text.npos)
            {
                // There is only room for one line in the table.
                m_path_to_focus = ValuePath{column - 1};
            }
            else
            {
                m_cell_edit = CellEdit{{row, column}};
            }
        }

        auto render_row_menu(const DataTableEditor::Row& row, const DataTableEditor::Value* value) -> void
        {
            if (value)
            {
                const auto& info = (*m_snapshot->columns)[m_menu_column - 1];
                ImGui::TextDisabled("%s", info.name.c_str());
                if (ImGui::MenuItem(ICON_FA_EDIT " Edit value", nullptr, false, info.is_editable))
                {
                    edit_cell(row.name, m_menu_column, *value);
                }
                if (ImGui::MenuItem(ICON_FA_COPY " Copy value"))
                {
                    ImGui::SetClipboardText(value->text.c_str());
                }
                if (info.kind == ValueKind::Object && ImGui::MenuItem(ICON_FA_ARROW_RIGHT " Go to object", nullptr, false, value->object.is_alive()))
                {
                    m_clicked_object = value->object.object;
                }
                ImGui::Separator();
            }
            ImGui::TextDisabled("%s", row.text.c_str());
            if (ImGui::MenuItem(ICON_FA_CLONE " Duplicate row"))
            {
                open_dialog(DialogType::Duplicate, row);
            }
            if (ImGui::MenuItem(ICON_FA_EDIT " Rename row"))
            {
                open_dialog(DialogType::Rename, row);
            }
            if (ImGui::MenuItem(ICON_FA_TRASH " Remove row"))
            {
                open_dialog(DialogType::Remove, row);
            }
            if (ImGui::MenuItem(ICON_FA_COPY " Copy row name"))
            {
                ImGui::SetClipboardText(row.text.c_str());
            }
        }

        auto render_enum_popup() -> void
        {
            if (m_needs_enum_popup)
            {
                m_needs_enum_popup = false;
                ImGui::OpenPopup("enum_values");
            }
            ImGui::SetNextWindowSizeConstraints({0.0f, 0.0f}, {FLT_MAX, scaled(300.0f)});
            if (!ImGui::BeginPopup("enum_values"))
            {
                return;
            }
            if (m_enum_cell)
            {
                render_enum_entries((*m_snapshot->columns)[m_enum_cell->column - 1], m_enum_cell->row, {m_enum_cell->column - 1}, std::nullopt);
            }
            ImGui::EndPopup();
        }

        auto render_enum_entries(const DataTableEditor::PropertyInfo& info, FName row, const ValuePath& path, std::optional<int64_t> current_value) -> void
        {
            for (size_t i = 0; i < info.enum_entries->size(); ++i)
            {
                const auto& entry = (*info.enum_entries)[i];
                ImGui::PushID(static_cast<int>(i));
                const auto is_current = current_value == entry.value;
                if (ImGui::Selectable(entry.name.c_str(), is_current))
                {
                    m_editor->set_enum_value(row, path, entry.value);
                }
                if (is_current)
                {
                    ImGui::SetItemDefaultFocus();
                }
                ImGui::PopID();
            }
        }

        auto render_text_input(FName row, const ValuePath& path, const std::string& text) -> void
        {
            const auto is_being_edited = m_text_edit && m_text_edit->row == row && m_text_edit->path == path;
            auto current_text = is_being_edited ? m_text_edit->text : text;
            if (current_text.find('\n') != current_text.npos)
            {
                const auto num_lines = std::clamp<size_t>(std::ranges::count(current_text, '\n') + 1, 2, 8);
                const auto height = ImGui::GetTextLineHeight() * static_cast<float>(num_lines) + ImGui::GetStyle().FramePadding.y * 2.0f;
                ImGui::InputTextMultiline("##value", &current_text, {ImGui::CalcItemWidth(), height});
            }
            else
            {
                ImGui::InputText("##value", &current_text, ImGuiInputTextFlags_AutoSelectAll);
            }

            if (ImGui::IsItemActivated())
            {
                m_text_edit = TextEdit{row, path, text, current_text};
            }
            else if (is_being_edited)
            {
                m_text_edit->text = std::move(current_text);
            }
            if (ImGui::IsItemDeactivated() && m_text_edit)
            {
                // Pressing Escape puts the original text back, so then there is nothing to do.
                if (m_text_edit->text != m_text_edit->original_text)
                {
                    m_editor->set_value(m_text_edit->row, m_text_edit->path, m_text_edit->text);
                }
                m_text_edit = std::nullopt;
            }
        }

        auto render_row_editor() -> void
        {
            const auto& row = *m_snapshot->selected_row;
            if (ImGui::Button(ICON_FA_TIMES))
            {
                m_editor->select_row(std::nullopt);
            }
            ImGui::SetItemTooltip("Close");
            ImGui::SameLine();
            if (ImGui::Button(ICON_FA_CLONE " Duplicate"))
            {
                open_dialog(DialogType::Duplicate, row);
            }
            ImGui::SameLine();
            if (ImGui::Button(ICON_FA_EDIT " Rename"))
            {
                open_dialog(DialogType::Rename, row);
            }
            ImGui::SameLine();
            if (ImGui::Button(ICON_FA_TRASH " Remove"))
            {
                open_dialog(DialogType::Remove, row);
            }
            ImGui::SameLine();
            render_text(row.text);

            constexpr auto table_flags = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY |
                                         ImGuiTableFlags_NoSavedSettings;
            if (!m_snapshot->selected_row_values || !ImGui::BeginTable("values", 3, table_flags))
            {
                return;
            }
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("Property", ImGuiTableColumnFlags_WidthStretch, 1.0f);
            ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 2.0f);
            ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthStretch, 0.6f);
            ImGui::TableHeadersRow();
            for (const auto& node : *m_snapshot->selected_row_values)
            {
                render_node(row.name, node);
            }
            ImGui::EndTable();
        }

        auto render_node(FName row, const ValueNode& node) -> void
        {
            ImGui::PushID(node.path.back());
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::SetNextItemOpen(node.can_expand && m_view.expanded_values.contains(node.path));
            const auto flags = ImGuiTreeNodeFlags_SpanAvailWidth | (node.can_expand ? ImGuiTreeNodeFlags_None : ImGuiTreeNodeFlags_Leaf);
            const auto is_expanded = ImGui::TreeNodeEx("##node", flags, "%s", node.name.c_str());
            if (node.can_expand && ImGui::IsItemToggledOpen())
            {
                if (!m_view.expanded_values.erase(node.path))
                {
                    m_view.expanded_values.emplace(node.path);
                }
            }
            if (ImGui::BeginPopupContextItem("value_menu"))
            {
                if (ImGui::MenuItem(ICON_FA_COPY " Copy value"))
                {
                    ImGui::SetClipboardText(node.value.text.c_str());
                }
                if (ImGui::MenuItem(ICON_FA_COPY " Copy name"))
                {
                    ImGui::SetClipboardText(node.info.internal_name.c_str());
                }
                ImGui::EndPopup();
            }

            ImGui::TableNextColumn();
            render_node_value(row, node);
            ImGui::TableNextColumn();
            render_text(node.info.type);

            if (is_expanded)
            {
                for (const auto& child : node.children)
                {
                    render_node(row, child);
                }
                if (node.num_hidden_children > 0)
                {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TextDisabled("%d more are not shown", node.num_hidden_children);
                }
                ImGui::TreePop();
            }
            ImGui::PopID();
        }

        auto render_node_value(FName row, const ValueNode& node) -> void
        {
            const auto num_buttons = static_cast<int>(node.info.kind == ValueKind::Object) + static_cast<int>(node.can_add_element) +
                                     static_cast<int>(node.can_remove);
            const auto button_size = ImGui::GetFrameHeight();
            const auto buttons_width = static_cast<float>(num_buttons) * (button_size + ImGui::GetStyle().ItemSpacing.x);

            if (!node.info.is_editable)
            {
                render_text(get_cell_text(node.value.text));
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
                {
                    render_tooltip(node.value.text);
                }
            }
            else if (node.info.kind == ValueKind::Bool)
            {
                auto is_checked = node.value.text == "True";
                if (ImGui::Checkbox("##value", &is_checked))
                {
                    m_editor->set_value(row, node.path, is_checked ? "True" : "False");
                }
            }
            else if (node.info.kind == ValueKind::Enum)
            {
                ImGui::SetNextItemWidth(std::max(ImGui::GetContentRegionAvail().x - buttons_width, 1.0f));
                if (ImGui::BeginCombo("##value", node.value.text.c_str()))
                {
                    render_enum_entries(node.info, row, node.path, node.value.enum_value);
                    ImGui::EndCombo();
                }
            }
            else
            {
                if (m_path_to_focus == node.path)
                {
                    m_path_to_focus = std::nullopt;
                    ImGui::SetKeyboardFocusHere();
                }
                ImGui::SetNextItemWidth(std::max(ImGui::GetContentRegionAvail().x - buttons_width, 1.0f));
                render_text_input(row, node.path, node.value.text);
            }

            const auto render_button = [&](const char* icon, const char* tooltip, bool is_enabled) {
                ImGui::SameLine();
                ImGui::BeginDisabled(!is_enabled);
                const auto was_clicked = ImGui::Button(icon, {button_size, button_size});
                ImGui::EndDisabled();
                ImGui::SetItemTooltip("%s", tooltip);
                return was_clicked;
            };
            if (node.info.kind == ValueKind::Object && render_button(ICON_FA_ARROW_RIGHT, "Go to object", node.value.object.is_alive()))
            {
                m_clicked_object = node.value.object.object;
            }
            if (node.can_add_element && render_button(ICON_FA_PLUS, "Add element", true))
            {
                m_editor->add_element(row, node.path);
                m_view.expanded_values.emplace(node.path);
            }
            if (node.can_remove && render_button(ICON_FA_TRASH, "Remove element", true))
            {
                m_editor->remove_element(row, node.path);
            }
        }

        auto open_dialog(DialogType type, const DataTableEditor::Row& row) -> void
        {
            Dialog dialog{.type = type, .row = row};
            for (const auto& other_row : *m_snapshot->rows)
            {
                dialog.lower_case_names.emplace(to_lower_case(other_row.text));
            }
            if (type == DialogType::Rename)
            {
                dialog.name = row.text;
            }
            else if (type != DialogType::Remove)
            {
                dialog.name = make_unique_name(type == DialogType::Add ? "NewRow" : row.text, dialog.lower_case_names);
            }
            m_dialog = std::move(dialog);
        }

        // Names like 'Sword_3' are followed by 'Sword_4', the same as in the Unreal editor.
        static auto make_unique_name(const std::string& name, const std::unordered_set<std::string>& lower_case_names) -> std::string
        {
            if (!lower_case_names.contains(to_lower_case(name)))
            {
                return name;
            }
            auto base_name = name;
            const auto number_start = name.find_last_not_of("0123456789") + 1;
            if (number_start > 1 && number_start < name.size() && name[number_start - 1] == '_')
            {
                base_name.erase(number_start - 1);
            }
            for (int number = 0;; ++number)
            {
                auto unique_name = fmt::format("{}_{}", base_name, number);
                if (!lower_case_names.contains(to_lower_case(unique_name)))
                {
                    return unique_name;
                }
            }
        }

        auto render_dialog() -> void
        {
            if (!m_dialog)
            {
                return;
            }
            const auto needs_focus = m_dialog->needs_to_open;
            const auto* title = m_dialog->type == DialogType::Add         ? "Add row"
                                : m_dialog->type == DialogType::Duplicate ? "Duplicate row"
                                : m_dialog->type == DialogType::Rename    ? "Rename row"
                                                                          : "Remove row";
            if (m_dialog->needs_to_open)
            {
                m_dialog->needs_to_open = false;
                ImGui::OpenPopup(title);
            }
            ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
            if (!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
            {
                m_dialog = std::nullopt;
                return;
            }

            auto is_confirmed = false;
            auto can_confirm = true;
            if (m_dialog->type == DialogType::Remove)
            {
                ImGui::Text("Remove '%s'?", m_dialog->row.text.c_str());
                ImGui::TextUnformatted("The game could crash if it's still using the row.");
            }
            else
            {
                if (m_dialog->type == DialogType::Add)
                {
                    ImGui::TextUnformatted("Name of the new row:");
                }
                else
                {
                    ImGui::Text("New name for %s'%s':", m_dialog->type == DialogType::Duplicate ? "the copy of " : "", m_dialog->row.text.c_str());
                }
                if (needs_focus)
                {
                    ImGui::SetKeyboardFocusHere();
                }
                ImGui::SetNextItemWidth(scaled(350.0f));
                is_confirmed = ImGui::InputText("##name", &m_dialog->name, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
                const auto lower_case_name = to_lower_case(m_dialog->name);
                const auto is_unchanged = m_dialog->type == DialogType::Rename && lower_case_name == to_lower_case(m_dialog->row.text);
                const auto is_taken = !is_unchanged && m_dialog->lower_case_names.contains(lower_case_name);
                can_confirm = !m_dialog->name.empty() && !is_unchanged && !is_taken;
                if (is_confirmed && !can_confirm)
                {
                    // Pressing Enter takes the focus away from the field.
                    ImGui::SetKeyboardFocusHere(-1);
                }
                ImGui::TextUnformatted(is_taken ? "There already is a row with this name." : "");
            }

            ImGui::BeginDisabled(!can_confirm);
            is_confirmed = ImGui::Button(title) || (is_confirmed && can_confirm);
            ImGui::EndDisabled();
            ImGui::SameLine();
            auto is_done = ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape);
            if (is_confirmed)
            {
                confirm_dialog();
                is_done = true;
            }
            if (is_done)
            {
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }

        auto confirm_dialog() -> void
        {
            switch (m_dialog->type)
            {
            case DialogType::Add:
                m_editor->add_row(m_dialog->name);
                break;
            case DialogType::Duplicate:
                m_editor->duplicate_row(m_dialog->row.name, m_dialog->name);
                break;
            case DialogType::Rename:
                m_editor->rename_row(m_dialog->row.name, m_dialog->name);
                break;
            case DialogType::Remove:
                m_editor->remove_row(m_dialog->row.name);
                break;
            }
        }
    };

    DataTableWidget::DataTableWidget() = default;
    DataTableWidget::~DataTableWidget() = default;

    auto DataTableWidget::render_panel(UObject* table) -> UObject*
    {
        if (!m_panel || !m_panel->shows(table))
        {
            m_panel = std::make_unique<TableView>(table);
        }
        auto* clicked_object = m_panel->render(true);
        if (m_panel->take_wants_window())
        {
            m_windows.emplace_back(std::make_unique<TableView>(table));
        }
        return clicked_object;
    }

    auto DataTableWidget::render_windows() -> UObject*
    {
        UObject* clicked_object{};
        for (const auto& window : m_windows)
        {
            if (auto* object = window->render_window())
            {
                clicked_object = object;
            }
        }
        std::erase_if(m_windows, [](const auto& window) {
            return !window->is_open();
        });
        return clicked_object;
    }
} // namespace RC::GUI
