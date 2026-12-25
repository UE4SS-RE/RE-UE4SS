#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <Unreal/NameTypes.hpp>

namespace RC::Unreal
{
    class UObject;
}

namespace RC
{
    enum class ReferenceKind : uint8_t
    {
        Strong,
        Weak,
        Soft,
        Lazy,
        Interface,
        Delegate,
        Script,
        Outer,

        Max,
    };

    auto reference_kind_to_string(ReferenceKind kind) -> const char*;

    // An object that can be checked for being alive after it may have been destroyed.
    struct TrackedObject
    {
        Unreal::UObject* object{};
        int32_t index{-1};
        Unreal::FName name{};

        TrackedObject() = default;
        // The object must be alive.
        explicit TrackedObject(Unreal::UObject* object);

        auto is_alive() const -> bool;
    };

    struct ObjectReference
    {
        TrackedObject object{};
        ReferenceKind kind{};
        bool is_default_object{};
        std::string object_name{};
        // Where in the object the reference is, for example 'Inventory.Items[3].Owner'.
        std::string property_path{};
        // How many more elements of the same arrays, sets or maps hold the same reference.
        int32_t num_more{};
    };

    // Finds every object that holds a reference to the target object.
    // The search runs on the game thread in short slices, one per tick, so that the game keeps running.
    class ReferenceSearch
    {
      public:
        enum class State : uint8_t
        {
            Running,
            Finished,
            Cancelled,
            TargetDestroyed,
            // There is no tick function to run the search in.
            Unavailable,
            Failed,
        };

        static constexpr size_t MaxReferences = 50'000;

      private:
        friend class ReferenceScanner;
        struct TargetInfo;

      private:
        TrackedObject m_target{};
        std::string m_target_name{};
        std::unique_ptr<const TargetInfo> m_target_info{};
        std::atomic<State> m_state{State::Running};
        std::atomic<int32_t> m_num_objects_searched{};
        std::atomic<int32_t> m_num_objects{};
        std::atomic<bool> m_reached_limit{};
        size_t m_num_references_found{};
        std::mutex m_new_references_mutex{};
        std::vector<ObjectReference> m_new_references{};

      public:
        // The target must be alive.
        explicit ReferenceSearch(Unreal::UObject* target);
        ~ReferenceSearch();
        ReferenceSearch(const ReferenceSearch&) = delete;
        ReferenceSearch& operator=(const ReferenceSearch&) = delete;

        // Can be called from any thread.
        static auto start(Unreal::UObject* target) -> std::shared_ptr<ReferenceSearch>;
        auto cancel() -> void;
        // Moves the references that were found since the last call to the end of 'out_references'.
        // Returns true if there were any.
        auto take_new_references(std::vector<ObjectReference>& out_references) -> bool;

        auto get_target() const -> const TrackedObject&
        {
            return m_target;
        }
        auto get_target_name() const -> const std::string&
        {
            return m_target_name;
        }
        auto get_state() const -> State
        {
            return m_state;
        }
        auto get_num_objects_searched() const -> int32_t
        {
            return m_num_objects_searched;
        }
        auto get_num_objects() const -> int32_t
        {
            return m_num_objects;
        }
        auto reached_limit() const -> bool
        {
            return m_reached_limit;
        }

      private:
        // Returns false when the search is over.
        auto tick() -> bool;
        auto search_slice() -> void;
        auto finish(State state) -> void;
    };
} // namespace RC
