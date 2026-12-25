#include <algorithm>
#include <bit>

#include <GUI/ImGuiUtility.hpp>
#include <GUI/ReferenceFinderWidget.hpp>
#include <Helpers/String.hpp>
#include <Unreal/UObject.hpp>

#include <IconsFontAwesome5.h>
#include <fmt/format.h>
#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

namespace RC::GUI
{
    using namespace RC::Unreal;

    enum class Column
    {
        Kind,
        Property,
        Object,
    };

    static auto get_property_text(const ObjectReference& reference) -> std::string
    {
        return reference.num_more > 0 ? fmt::format("{} (+{} more)", reference.property_path, reference.num_more) : reference.property_path;
    }

    ReferenceFinderWidget::ReferenceFinderWidget()
    {
        m_visible_kinds.fill(true);
    }

    ReferenceFinderWidget::~ReferenceFinderWidget()
    {
        clear();
    }

    auto ReferenceFinderWidget::clear() -> void
    {
        if (m_search)
        {
            m_search->cancel();
        }
        m_search = nullptr;
        m_references = {};
        m_visible_references = {};
    }

    auto ReferenceFinderWidget::find_references(UObject* object) -> void
    {
        if (!object || object->IsUnreachable())
        {
            return;
        }
        clear();
        m_search = ReferenceSearch::start(object);
        m_is_open = true;
        m_needs_sorting = true;
    }

    auto ReferenceFinderWidget::is_visible(const ObjectReference& reference, const std::string& lower_case_filter) const -> bool
    {
        if (!m_visible_kinds[static_cast<size_t>(reference.kind)] || (reference.is_default_object && !m_show_default_objects))
        {
            return false;
        }
        return lower_case_filter.empty() || to_lower_case(reference.object_name).contains(lower_case_filter) ||
               to_lower_case(reference.property_path).contains(lower_case_filter);
    }

    auto ReferenceFinderWidget::update_visible_references() -> void
    {
        auto first_new_reference = m_references.size();
        m_search->take_new_references(m_references);
        if (m_filters_changed)
        {
            m_filters_changed = false;
            m_visible_references.clear();
            first_new_reference = 0;
        }

        const auto lower_case_filter = to_lower_case(m_filter);
        for (auto i = first_new_reference; i < m_references.size(); ++i)
        {
            if (is_visible(m_references[i], lower_case_filter))
            {
                m_visible_references.emplace_back(i);
                m_needs_sorting = true;
            }
        }
    }

    auto ReferenceFinderWidget::sort_visible_references() -> void
    {
        auto* sort_specs = ImGui::TableGetSortSpecs();
        if (!sort_specs || sort_specs->SpecsCount == 0)
        {
            return;
        }
        if (sort_specs->SpecsDirty)
        {
            sort_specs->SpecsDirty = false;
            m_needs_sorting = true;
        }
        // New references keep coming in during the search, so the rows would jump around if they were sorted before it's over.
        if (!m_needs_sorting || m_search->get_state() == ReferenceSearch::State::Running)
        {
            return;
        }
        m_needs_sorting = false;

        const auto column = static_cast<Column>(sort_specs->Specs[0].ColumnIndex);
        const auto is_descending = sort_specs->Specs[0].SortDirection == ImGuiSortDirection_Descending;
        std::ranges::stable_sort(m_visible_references, [&](size_t left_index, size_t right_index) {
            const auto& left = m_references[is_descending ? right_index : left_index];
            const auto& right = m_references[is_descending ? left_index : right_index];
            switch (column)
            {
            case Column::Kind:
                return left.kind < right.kind;
            case Column::Property:
                return left.property_path < right.property_path;
            case Column::Object:
                break;
            }
            return left.object_name < right.object_name;
        });
    }

    auto ReferenceFinderWidget::copy_visible_references() const -> void
    {
        std::string text{};
        for (const auto index : m_visible_references)
        {
            const auto& reference = m_references[index];
            text += fmt::format("{}\t{}\t{}\n", reference_kind_to_string(reference.kind), get_property_text(reference), reference.object_name);
        }
        ImGui::SetClipboardText(text.c_str());
    }

    auto ReferenceFinderWidget::render_status() -> void
    {
        ImGui::TextWrapped("References to %s", m_search->get_target_name().c_str());

        const auto state = m_search->get_state();
        if (state == ReferenceSearch::State::Running)
        {
            const auto num_objects_searched = m_search->get_num_objects_searched();
            const auto num_objects = m_search->get_num_objects();
            const auto progress = num_objects > 0 ? static_cast<float>(num_objects_searched) / static_cast<float>(num_objects) : 0.0f;
            ImGui::ProgressBar(progress, {scaled(300.0f), 0.0f}, fmt::format("{} / {} objects", num_objects_searched, num_objects).c_str());
            ImGui::SameLine();
            if (ImGui::Button("Cancel"))
            {
                m_search->cancel();
            }
        }
        else
        {
            const auto can_refresh = m_search->get_target().is_alive();
            ImGui::BeginDisabled(!can_refresh);
            const auto was_refresh_clicked = ImGui::Button(ICON_FA_SYNC " Refresh");
            ImGui::EndDisabled();
            if (was_refresh_clicked)
            {
                find_references(m_search->get_target().object);
                return;
            }
            ImGui::SameLine();
            ImGui::BeginDisabled(m_visible_references.empty());
            if (ImGui::Button(ICON_FA_COPY " Copy list"))
            {
                copy_visible_references();
            }
            ImGui::EndDisabled();
        }

        ImGui::SameLine();
        ImGui::Text("Showing %zu of %zu", m_visible_references.size(), m_references.size());
        ImGui::SameLine();
        ImGui::TextDisabled("(?)");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Finds references in properties, data table rows, bytecode and outers.\n"
                              "References that are only held by native code can't be found.\n"
                              "Click a row to select the object, or right-click it for more options.");
        }

        switch (state)
        {
        case ReferenceSearch::State::Cancelled:
            ImGui::TextUnformatted("The search was cancelled, so there can be more references.");
            break;
        case ReferenceSearch::State::TargetDestroyed:
            ImGui::TextUnformatted("The object was destroyed before the search was finished.");
            break;
        case ReferenceSearch::State::Unavailable:
            ImGui::TextUnformatted("Searching needs the EngineTick or GameViewportClientTick hook, and neither is available.");
            break;
        case ReferenceSearch::State::Failed:
            ImGui::TextUnformatted("The search failed. See the log for the reason.");
            break;
        case ReferenceSearch::State::Running:
        case ReferenceSearch::State::Finished:
            break;
        }
        if (m_search->reached_limit())
        {
            ImGui::Text("The search was stopped after finding %zu references.", ReferenceSearch::MaxReferences);
        }
    }

    auto ReferenceFinderWidget::render_filters() -> void
    {
        ImGui::SetNextItemWidth(-1.0f);
        if (ImGui::InputTextWithHint("##filter", "Filter by object or property name", &m_filter))
        {
            m_filters_changed = true;
        }
        for (size_t i = 0; i < m_visible_kinds.size(); ++i)
        {
            if (ImGui::Checkbox(reference_kind_to_string(static_cast<ReferenceKind>(i)), &m_visible_kinds[i]))
            {
                m_filters_changed = true;
            }
            ImGui::SameLine();
        }
        if (ImGui::Checkbox("Default objects", &m_show_default_objects))
        {
            m_filters_changed = true;
        }
    }

    auto ReferenceFinderWidget::render_references() -> UObject*
    {
        UObject* clicked_object{};
        UObject* object_to_search_for{};

        constexpr auto table_flags = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY |
                                     ImGuiTableFlags_Sortable | ImGuiTableFlags_SizingStretchProp;
        if (!ImGui::BeginTable("references", 3, table_flags))
        {
            return nullptr;
        }
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Kind", ImGuiTableColumnFlags_WidthFixed, scaled(70.0f));
        ImGui::TableSetupColumn("Property", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn("Object", ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_DefaultSort, 2.0f);
        ImGui::TableHeadersRow();
        sort_visible_references();

        ImGuiListClipper clipper{};
        clipper.Begin(static_cast<int>(m_visible_references.size()));
        while (clipper.Step())
        {
            for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row)
            {
                const auto& reference = m_references[m_visible_references[row]];
                const auto is_alive = reference.object.is_alive();

                ImGui::PushID(static_cast<int>(m_visible_references[row]));
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(is_alive ? ImGuiCol_Text : ImGuiCol_TextDisabled));
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                if (ImGui::Selectable(reference_kind_to_string(reference.kind), false, ImGuiSelectableFlags_SpanAllColumns) && is_alive)
                {
                    clicked_object = reference.object.object;
                }
                ImGui::PopStyleColor();
                // The columns are often too narrow for the whole text.
                if (ImGui::BeginItemTooltip())
                {
                    ImGui::TextUnformatted(reference.object_name.c_str());
                    if (!reference.property_path.empty())
                    {
                        ImGui::TextUnformatted(get_property_text(reference).c_str());
                    }
                    if (!is_alive)
                    {
                        ImGui::TextUnformatted("This object has been destroyed.");
                    }
                    ImGui::EndTooltip();
                }
                if (ImGui::BeginPopupContextItem("reference_menu"))
                {
                    if (ImGui::MenuItem(ICON_FA_COPY " Copy Full Name"))
                    {
                        ImGui::SetClipboardText(reference.object_name.c_str());
                    }
                    if (ImGui::MenuItem(ICON_FA_COPY " Copy property", nullptr, false, !reference.property_path.empty()))
                    {
                        ImGui::SetClipboardText(reference.property_path.c_str());
                    }
                    if (ImGui::MenuItem(ICON_FA_COPY " Copy address"))
                    {
                        ImGui::SetClipboardText(fmt::format("{:016X}", std::bit_cast<uintptr_t>(reference.object.object)).c_str());
                    }
                    ImGui::Separator();
                    if (ImGui::MenuItem(ICON_FA_PROJECT_DIAGRAM " Find references", nullptr, false, is_alive))
                    {
                        object_to_search_for = reference.object.object;
                    }
                    ImGui::EndPopup();
                }

                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(is_alive ? ImGuiCol_Text : ImGuiCol_TextDisabled));
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(get_property_text(reference).c_str());
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(reference.object_name.c_str());
                ImGui::PopStyleColor();
                ImGui::PopID();
            }
        }
        ImGui::EndTable();

        // This clears the references, so it can't be done while they are being rendered.
        if (object_to_search_for)
        {
            find_references(object_to_search_for);
        }
        return clicked_object;
    }

    auto ReferenceFinderWidget::render() -> UObject*
    {
        if (!m_is_open)
        {
            return nullptr;
        }

        update_visible_references();

        UObject* clicked_object{};
        ImGui::SetNextWindowSize({scaled(900.0f), scaled(450.0f)}, ImGuiCond_FirstUseEver);
        if (ImGui::Begin("Find references", &m_is_open, ImGuiWindowFlags_NoCollapse))
        {
            render_status();
            render_filters();
            clicked_object = render_references();
        }
        ImGui::End();

        if (!m_is_open)
        {
            clear();
        }
        return clicked_object;
    }
} // namespace RC::GUI
