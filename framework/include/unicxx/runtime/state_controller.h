#pragma once

#include "unicxx/platform/main_dispatcher.h"
#include "unicxx/runtime/serial_queue.h"
#include "unicxx/runtime/task.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <utility>

namespace unicxx {

template <typename Derived, typename State>
class StateController : public std::enable_shared_from_this<Derived> {
  public:
    virtual ~StateController() = default;

  protected:
    StateController(std::shared_ptr<SerialQueue> queue,
                    std::shared_ptr<IMainDispatcher> mainDispatcher = nullptr)
        : queue_(std::move(queue))
        , mainDispatcher_(mainDispatcher ? std::move(mainDispatcher) : IMainDispatcher::current()) {
    }

    // Wraps an internal shared_ptr<Derived> in an external lifetime handle.
    // Dropping the last external reference immediately marks the controller disposed and schedules
    // onDispose() on queue_, while keeping `impl` alive until any in-flight coroutines exit safely.
    static std::shared_ptr<Derived> wrapLifetime(std::shared_ptr<Derived> impl) {
        if (!impl) {
            return nullptr;
        }
        Derived *raw = impl.get();
        return std::shared_ptr<Derived>(raw, [inner = std::move(impl)](Derived *) mutable {
            inner->dispose();
            inner.reset();
        });
    }

    // Override to cancel in-flight work or clear references when external handle is released.
    // Always runs serialized on queue_.
    virtual void onDispose() {}

    void dispose() {
        if (disposed_.exchange(true, std::memory_order_acq_rel)) {
            return;
        }
        auto self = this->shared_from_this();
        queue_->dispatch([self = std::move(self)]() {
            auto *base = static_cast<StateController *>(self.get());
            base->stateListener_ = nullptr;
            base->onDispose();
        });
    }

    // All state mutations run serialized on queue_ with weak_ptr lifetime protection.
    void runOnQueue(std::function<void(Derived &)> task) {
        if (isDisposed()) {
            return;
        }
        std::weak_ptr<Derived> weakSelf = this->weak_from_this();
        queue_->dispatch([weakSelf, fn = std::move(task)]() {
            auto self = weakSelf.lock();
            if (!self || self->isDisposed()) {
                return;
            }
            fn(*self);
        });
    }

    // Launches a coroutine serialized on queue_, holding internal shared_from_this() until
    // completion so member coroutines can safely access `this` without use-after-free.
    void launch(Task<void> task) {
        if (!task.valid() || isDisposed()) {
            return;
        }
        spawn(queue_, runGuarded(this->shared_from_this(), std::move(task)));
    }

    const std::shared_ptr<SerialQueue> &queue() const {
        return queue_;
    }

    void postToMain(std::function<void()> task) {
        if (!task || isDisposed()) {
            return;
        }
        std::weak_ptr<Derived> weakSelf = this->weak_from_this();
        mainDispatcher_->post([weakSelf, fn = std::move(task)]() {
            auto self = weakSelf.lock();
            if (!self || self->isDisposed()) {
                return;
            }
            fn();
        });
    }

    void setStateListener(std::function<void(const State &)> listener) {
        runOnQueue([fn = std::move(listener)](Derived &self) {
            self.stateListener_ = std::move(fn);
            self.emitCurrentState();
        });
    }

    void updateState(State nextState) {
        if (isDisposed()) {
            return;
        }
        state_ = std::move(nextState);
        emitCurrentState();
    }

    State &mutableState() {
        return state_;
    }
    const State &currentState() const {
        return state_;
    }

    uint64_t nextRefreshEpoch() {
        return ++refreshEpoch_;
    }
    uint64_t currentRefreshEpoch() const {
        return refreshEpoch_;
    }
    bool isEpochCurrent(uint64_t epoch) const {
        return epoch == refreshEpoch_;
    }
    bool isDisposed() const {
        return disposed_.load(std::memory_order_acquire);
    }

  private:
    static Task<void> runGuarded(std::shared_ptr<Derived> guard, Task<void> inner) {
        if (guard->isDisposed()) {
            co_return;
        }
        co_await inner;
    }

    void emitCurrentState() {
        if (!stateListener_ || isDisposed()) {
            return;
        }
        State snapshot = state_;
        auto listener = stateListener_;
        postToMain([listener = std::move(listener), snapshot = std::move(snapshot)]() {
            listener(snapshot);
        });
    }

    std::shared_ptr<SerialQueue> queue_;
    std::shared_ptr<IMainDispatcher> mainDispatcher_;
    State state_{};
    std::function<void(const State &)> stateListener_;
    uint64_t refreshEpoch_ = 0;
    std::atomic<bool> disposed_{false};
};

}  // namespace unicxx
