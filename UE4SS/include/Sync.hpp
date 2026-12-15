/*
 * A synchronization helper for one thread to another.
 * Do not use "for many threads to one thread" operations.
 *
 * In the context of UE4SS, it's very difficult to use these helpers from Lua because it can be deadlocked by the Lua game thread mutexes.
 * You can use RegisterKeyBindAsync to sync between the game thread and a Lua keybind,
 * but you must still be very careful because if the Lua callback interacts with the game thread, even via ExecuteInGameThread, a deadlock will happen.
 * Therefore, only use RegisterKeyBindAsync to trigger your C++ code, never do other things in its callback.
 */

#pragma once

#include <functional>
#include <atomic>
#include <Common.hpp>

namespace RC
{
    enum class ThreadSyncStateValue
    {
        Idle = -1,
        WaitForMain = 0,
        WaitForOther = 1,
        Complete = 2,
    };

    struct RC_UE4SS_API ThreadState
    {
        std::atomic<ThreadSyncStateValue> underlying{ThreadSyncStateValue::Idle};

        ThreadState() = default;
        ThreadState(ThreadState&& other) noexcept : underlying(other.underlying.load())
        {
        }
        ThreadState& operator=(ThreadState&& other) noexcept
        {
            if (this == &other) return *this;
            underlying = other.underlying.load();
            return *this;
        }
    };

    // Force the current thread to block until the main thread replies, and then execute the provided function.
    using SyncExecutionFunc = std::function<void()>;
    RC_UE4SS_API auto sync_and_execute(ThreadState& state_manager, const SyncExecutionFunc& callable) -> void;

    // Block the current thread if another thread has requested it.
    RC_UE4SS_API auto process_sync_request(ThreadState& state_manager) -> void;

    // Same as 'sync_and_execute', but using RAII instead of providing a function.
    class RC_UE4SS_API ScopedThreadSynchronizer
    {
      private:
        ThreadState& m_state_manager;

      public:
        explicit ScopedThreadSynchronizer(ThreadState& state_manager) : m_state_manager{state_manager}
        {
            m_state_manager.underlying.store(ThreadSyncStateValue::WaitForMain);
            m_state_manager.underlying.notify_one();
            m_state_manager.underlying.wait(ThreadSyncStateValue::WaitForMain);
        }

        ~ScopedThreadSynchronizer()
        {
            m_state_manager.underlying.store(ThreadSyncStateValue::Complete);
            m_state_manager.underlying.notify_one();
            m_state_manager.underlying.wait(ThreadSyncStateValue::Complete);
        }
    };
} // namespace RC
