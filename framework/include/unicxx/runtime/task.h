#pragma once

#include "unicxx/platform/main_dispatcher.h"
#include "unicxx/runtime/serial_queue.h"

#include <atomic>
#include <cassert>
#include <coroutine>
#include <cstdlib>
#include <functional>
#include <memory>
#include <optional>
#include <utility>

namespace unicxx {

namespace detail {

struct FinalAwaiter {
    bool await_ready() const noexcept {
        return false;
    }

    template <typename Promise>
    std::coroutine_handle<> await_suspend(std::coroutine_handle<Promise> handle) noexcept {
        auto cont = handle.promise().continuation;
        return cont ? cont : std::noop_coroutine();
    }

    void await_resume() const noexcept {
    }
};

struct DetachedTask {
    struct promise_type {
        DetachedTask get_return_object() noexcept {
            return {};
        }
        std::suspend_never initial_suspend() noexcept {
            return {};
        }
        std::suspend_never final_suspend() noexcept {
            return {};
        }
        void return_void() noexcept {
        }
        void unhandled_exception() noexcept {
            std::abort();
        }
    };
};

}  // namespace detail

template <typename T = void>
class Task {
  public:
    struct promise_type {
        std::optional<T> value;
        std::coroutine_handle<> continuation;

        Task get_return_object() noexcept {
            return Task(std::coroutine_handle<promise_type>::from_promise(*this));
        }
        std::suspend_always initial_suspend() noexcept {
            return {};
        }
        detail::FinalAwaiter final_suspend() noexcept {
            return {};
        }
        void return_value(T v) noexcept(std::is_nothrow_move_constructible_v<T>) {
            value.emplace(std::move(v));
        }
        void unhandled_exception() noexcept {
            std::abort();
        }
    };

    using Handle = std::coroutine_handle<promise_type>;

    Task() noexcept = default;
    explicit Task(Handle handle) noexcept
        : handle_(handle) {
    }

    ~Task() {
        if (handle_) {
            handle_.destroy();
        }
    }

    Task(const Task &) = delete;
    Task &operator=(const Task &) = delete;

    Task(Task &&other) noexcept
        : handle_(std::exchange(other.handle_, nullptr)) {
    }
    Task &operator=(Task &&other) noexcept {
        if (this != &other) {
            if (handle_) {
                handle_.destroy();
            }
            handle_ = std::exchange(other.handle_, nullptr);
        }
        return *this;
    }

    bool valid() const noexcept {
        return static_cast<bool>(handle_);
    }

    struct Awaiter {
        Handle handle;

        bool await_ready() const noexcept {
            return !handle || handle.done();
        }

        std::coroutine_handle<> await_suspend(std::coroutine_handle<> awaiting) noexcept {
            handle.promise().continuation = awaiting;
            return handle;
        }

        T await_resume() {
            assert(handle.promise().value.has_value());
            return std::move(*handle.promise().value);
        }
    };

    Awaiter operator co_await() noexcept {
        return Awaiter{handle_};
    }

  private:
    Handle handle_ = nullptr;
};

template <>
class Task<void> {
  public:
    struct promise_type {
        std::coroutine_handle<> continuation;

        Task get_return_object() noexcept {
            return Task(std::coroutine_handle<promise_type>::from_promise(*this));
        }
        std::suspend_always initial_suspend() noexcept {
            return {};
        }
        detail::FinalAwaiter final_suspend() noexcept {
            return {};
        }
        void return_void() noexcept {
        }
        void unhandled_exception() noexcept {
            std::abort();
        }
    };

    using Handle = std::coroutine_handle<promise_type>;

    Task() noexcept = default;
    explicit Task(Handle handle) noexcept
        : handle_(handle) {
    }

    ~Task() {
        if (handle_) {
            handle_.destroy();
        }
    }

    Task(const Task &) = delete;
    Task &operator=(const Task &) = delete;

    Task(Task &&other) noexcept
        : handle_(std::exchange(other.handle_, nullptr)) {
    }
    Task &operator=(Task &&other) noexcept {
        if (this != &other) {
            if (handle_) {
                handle_.destroy();
            }
            handle_ = std::exchange(other.handle_, nullptr);
        }
        return *this;
    }

    bool valid() const noexcept {
        return static_cast<bool>(handle_);
    }

    struct Awaiter {
        Handle handle;

        bool await_ready() const noexcept {
            return !handle || handle.done();
        }

        std::coroutine_handle<> await_suspend(std::coroutine_handle<> awaiting) noexcept {
            handle.promise().continuation = awaiting;
            return handle;
        }

        void await_resume() const noexcept {
        }
    };

    Awaiter operator co_await() noexcept {
        return Awaiter{handle_};
    }

  private:
    Handle handle_ = nullptr;
};

struct QueueSwitchAwaiter {
    std::shared_ptr<SerialQueue> queue;

    bool await_ready() const noexcept {
        return !queue;
    }

    void await_suspend(std::coroutine_handle<> handle) const {
        queue->dispatch([handle]() {
            handle.resume();
        });
    }

    void await_resume() const noexcept {
    }
};

inline QueueSwitchAwaiter switchTo(std::shared_ptr<SerialQueue> queue) {
    return QueueSwitchAwaiter{std::move(queue)};
}

struct MainDispatcherSwitchAwaiter {
    std::shared_ptr<IMainDispatcher> dispatcher;

    bool await_ready() const noexcept {
        return !dispatcher;
    }

    void await_suspend(std::coroutine_handle<> handle) const {
        dispatcher->post([handle]() {
            handle.resume();
        });
    }

    void await_resume() const noexcept {
    }
};

inline MainDispatcherSwitchAwaiter switchTo(std::shared_ptr<IMainDispatcher> dispatcher) {
    return MainDispatcherSwitchAwaiter{std::move(dispatcher)};
}

// Race-free bridge from callback-based async APIs to co_await.
// Handles both inline synchronous callbacks and cross-thread asynchronous callbacks.
template <typename T, typename StartFn>
class CallbackAwaiter {
  public:
    CallbackAwaiter(StartFn startFn, std::shared_ptr<SerialQueue> resumeQueue)
        : startFn_(std::move(startFn))
        , resumeQueue_(std::move(resumeQueue))
        , shared_(std::make_shared<SharedState>()) {
    }

    bool await_ready() const noexcept {
        return false;
    }

    bool await_suspend(std::coroutine_handle<> handle) {
        auto shared = shared_;
        auto queue = resumeQueue_;
        startFn_([shared, queue, handle](T result) mutable {
            shared->value.emplace(std::move(result));
            // 0 -> 2: completed before await_suspend finished (caller will not suspend)
            // 1 -> 2: await_suspend already suspended -> resume coroutine now
            if (shared->state.exchange(2, std::memory_order_acq_rel) == 1) {
                if (queue) {
                    queue->dispatch([handle]() {
                        handle.resume();
                    });
                } else {
                    handle.resume();
                }
            }
        });
        // 0 -> 1: async operation still pending -> stay suspended
        // 2 -> 1: callback already completed before await_suspend returned
        if (shared->state.exchange(1, std::memory_order_acq_rel) == 2) {
            if (queue) {
                queue->dispatch([handle]() {
                    handle.resume();
                });
                return true;
            }
            return false;
        }
        return true;
    }

    T await_resume() {
        assert(shared_->value.has_value());
        return std::move(*shared_->value);
    }

  private:
    struct SharedState {
        std::atomic<int> state{0};
        std::optional<T> value;
    };

    StartFn startFn_;
    std::shared_ptr<SerialQueue> resumeQueue_;
    std::shared_ptr<SharedState> shared_;
};

// resumeQueue is required on purpose: passing nullptr explicitly resumes the coroutine on the
// thread that invokes the callback.
template <typename T, typename StartFn>
auto makeCallbackAwaiter(StartFn &&startFn, std::shared_ptr<SerialQueue> resumeQueue) {
    return CallbackAwaiter<T, std::decay_t<StartFn>>(std::forward<StartFn>(startFn),
                                                     std::move(resumeQueue));
}

namespace detail {

inline DetachedTask runTaskOnQueue(std::shared_ptr<SerialQueue> queue, Task<void> task) {
    co_await switchTo(std::move(queue));
    co_await task;
}

}  // namespace detail

inline void spawn(std::shared_ptr<SerialQueue> queue, Task<void> task) {
    if (!task.valid()) {
        return;
    }
    detail::runTaskOnQueue(std::move(queue), std::move(task));
}

}  // namespace unicxx
