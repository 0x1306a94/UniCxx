#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace unicxx {

class EventBus;

class EventSubscription {
  public:
    EventSubscription() = default;
    EventSubscription(std::function<void()> unsubscribeFn)
        : unsubscribeFn_(std::move(unsubscribeFn)) {
    }
    ~EventSubscription() {
        reset();
    }

    EventSubscription(const EventSubscription &) = delete;
    EventSubscription &operator=(const EventSubscription &) = delete;

    EventSubscription(EventSubscription &&other) noexcept
        : unsubscribeFn_(std::move(other.unsubscribeFn_)) {
        other.unsubscribeFn_ = nullptr;
    }

    EventSubscription &operator=(EventSubscription &&other) noexcept {
        if (this != &other) {
            reset();
            unsubscribeFn_ = std::move(other.unsubscribeFn_);
            other.unsubscribeFn_ = nullptr;
        }
        return *this;
    }

    void reset() {
        if (unsubscribeFn_) {
            auto fn = std::move(unsubscribeFn_);
            unsubscribeFn_ = nullptr;
            fn();
        }
    }

  private:
    std::function<void()> unsubscribeFn_;
};

class EventBus {
  public:
    EventBus()
        : state_(std::make_shared<State>()) {
    }

    template <typename Event>
    EventSubscription subscribe(std::function<void(const Event &)> handler) {
        const TypeKey key = typeKey<Event>();
        uint64_t id = 0;
        {
            std::lock_guard<std::mutex> lock(state_->mutex);
            id = ++state_->nextId;
            state_->listeners[key].push_back(Entry{
                id,
                [fn = std::move(handler)](const void *raw) {
                    fn(*static_cast<const Event *>(raw));
                },
            });
        }

        std::weak_ptr<State> weakState = state_;
        return EventSubscription([weakState, key, id]() {
            auto sharedState = weakState.lock();
            if (!sharedState)
                return;
            std::lock_guard<std::mutex> lock(sharedState->mutex);
            auto it = sharedState->listeners.find(key);
            if (it == sharedState->listeners.end())
                return;
            auto &list = it->second;
            for (auto iter = list.begin(); iter != list.end(); ++iter) {
                if (iter->id == id) {
                    list.erase(iter);
                    break;
                }
            }
        });
    }

    template <typename Event>
    void publish(const Event &event) {
        std::vector<std::function<void(const void *)>> snapshot;
        {
            std::lock_guard<std::mutex> lock(state_->mutex);
            auto it = state_->listeners.find(typeKey<Event>());
            if (it == state_->listeners.end())
                return;
            snapshot.reserve(it->second.size());
            for (const auto &entry : it->second) {
                snapshot.push_back(entry.callback);
            }
        }
        for (const auto &callback : snapshot) {
            callback(&event);
        }
    }

  private:
    using TypeKey = const void *;

    template <typename Event>
    static TypeKey typeKey() {
        static char tag = 0;
        return &tag;
    }

    struct Entry {
        uint64_t id = 0;
        std::function<void(const void *)> callback;
    };

    struct State {
        std::mutex mutex;
        uint64_t nextId = 0;
        std::unordered_map<TypeKey, std::vector<Entry>> listeners;
    };

    std::shared_ptr<State> state_;
};

}  // namespace unicxx
