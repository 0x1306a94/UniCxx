#pragma once

#include "unicxx/platform/main_dispatcher.h"
#include "unicxx/runtime/serial_queue.h"
#include "unicxx/runtime/task.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <utility>

namespace unicxx {

template <typename Derived, typename State>
class BaseStore : public std::enable_shared_from_this<Derived> {
  public:
    virtual ~BaseStore() = default;

  protected:
    BaseStore(std::shared_ptr<SerialQueue> queue,
              std::shared_ptr<IMainDispatcher> mainDispatcher = nullptr)
        : queue_(std::move(queue))
        , mainDispatcher_(mainDispatcher ? std::move(mainDispatcher) : IMainDispatcher::current()) {
    }

    // All state mutations run serialized on queue_ with weak_ptr lifetime protection.
    void runOnQueue(std::function<void(Derived &)> task) {
        std::weak_ptr<Derived> weakSelf = this->weak_from_this();
        queue_->dispatch([weakSelf, fn = std::move(task)]() {
            auto self = weakSelf.lock();
            if (!self || self->destroyed_) {
                return;
            }
            fn(*self);
        });
    }

    // Launches a coroutine serialized on queue_, holding shared_from_this() until completion so
    // member coroutines can safely use `this` without use-after-free.
    void launch(Task<void> task) {
        if (!task.valid()) {
            return;
        }
        spawn(queue_, runGuarded(this->shared_from_this(), std::move(task)));
    }

    const std::shared_ptr<SerialQueue> &queue() const {
        return queue_;
    }

    void setStateListener(std::function<void(const State &)> listener) {
        runOnQueue([fn = std::move(listener)](Derived &self) {
            self.stateListener_ = std::move(fn);
            self.emitCurrentState();
        });
    }

    void updateState(State nextState) {
        if (destroyed_) {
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
    bool isDestroyed() const {
        return destroyed_;
    }

    void destroyStore(std::function<void(Derived &)> cleanup = nullptr) {
        std::weak_ptr<Derived> weakSelf = this->weak_from_this();
        queue_->dispatch([weakSelf, onCleanup = std::move(cleanup)]() {
            auto self = weakSelf.lock();
            if (!self || self->destroyed_) {
                return;
            }
            self->destroyed_ = true;
            self->stateListener_ = nullptr;
            if (onCleanup) {
                onCleanup(*self);
            }
        });
    }

  private:
    static Task<void> runGuarded(std::shared_ptr<Derived> guard, Task<void> inner) {
        if (guard->isDestroyed()) {
            co_return;
        }
        co_await inner;
    }

    void emitCurrentState() {
        if (!stateListener_) {
            return;
        }
        State snapshot = state_;
        auto listener = stateListener_;
        std::weak_ptr<Derived> weakSelf = this->weak_from_this();
        mainDispatcher_->post(
            [weakSelf, listener = std::move(listener), snapshot = std::move(snapshot)]() {
                auto self = weakSelf.lock();
                if (!self || self->destroyed_) {
                    return;
                }
                listener(snapshot);
            });
    }

    std::shared_ptr<SerialQueue> queue_;
    std::shared_ptr<IMainDispatcher> mainDispatcher_;
    State state_{};
    std::function<void(const State &)> stateListener_;
    uint64_t refreshEpoch_ = 0;
    bool destroyed_ = false;
};

}  // namespace unicxx
