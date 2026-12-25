#pragma once

#include <memory>
#include <vector>

namespace RC::Unreal
{
    class UObject;
}

namespace RC::GUI
{
    // Shows and edits the rows of data tables.
    class DataTableWidget
    {
      private:
        class TableView;

      private:
        std::unique_ptr<TableView> m_panel{};
        std::vector<std::unique_ptr<TableView>> m_windows{};

      public:
        DataTableWidget();
        ~DataTableWidget();

        // Both return the object that was clicked, or nullptr if there was none.
      public:
        // Shows the table in the current window. The table must be alive.
        auto render_panel(Unreal::UObject* table) -> Unreal::UObject*;
        // Shows the tables that were opened in a window of their own.
        auto render_windows() -> Unreal::UObject*;
    };
} // namespace RC::GUI
