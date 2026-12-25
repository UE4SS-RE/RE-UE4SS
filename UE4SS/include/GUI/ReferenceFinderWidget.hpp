#pragma once

#include <array>
#include <memory>
#include <string>
#include <vector>

#include <ReferenceSearch.hpp>

namespace RC::GUI
{
    class ReferenceFinderWidget
    {
      private:
        std::shared_ptr<ReferenceSearch> m_search{};
        std::vector<ObjectReference> m_references{};
        // Indexes into m_references, in the order that they are shown.
        std::vector<size_t> m_visible_references{};
        std::array<bool, static_cast<size_t>(ReferenceKind::Max)> m_visible_kinds{};
        std::string m_filter{};
        bool m_show_default_objects{true};
        bool m_is_open{};
        bool m_filters_changed{};
        bool m_needs_sorting{};

      public:
        ReferenceFinderWidget();
        ~ReferenceFinderWidget();

      public:
        // Opens the window and starts searching for references to the object.
        auto find_references(Unreal::UObject* object) -> void;
        // Returns the object that was clicked, or nullptr if there was none.
        auto render() -> Unreal::UObject*;

      private:
        auto clear() -> void;
        auto is_visible(const ObjectReference& reference, const std::string& lower_case_filter) const -> bool;
        auto update_visible_references() -> void;
        auto sort_visible_references() -> void;
        auto copy_visible_references() const -> void;
        auto render_status() -> void;
        auto render_filters() -> void;
        auto render_references() -> Unreal::UObject*;
    };
} // namespace RC::GUI
