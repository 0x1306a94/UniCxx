#include "unicxx/platform/main_dispatcher.h"

#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace unicxx {
namespace {

// Fallback dedicated dispatcher thread for HarmonyOS before ArkTS TSFN is bound via
// IMainDispatcher::setCurrent(...).
class HarmonyMainDispatcher final : public IMainDispatcher {
  public:
    HarmonyMainDispatcher() {
        worker_ = std::thread([this]() {
            runLoop();
        });
    }

    ~HarmonyMainDispatcher() override {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stopping_ = true;
        }
        cv_.notify_all();
        if (worker_.joinable()) {
            worker_.join();
        }
    }

    void post(std::function<void()> task) override {
        if (!task) {
            return;
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (stopping_)
                return;
            tasks_.push_back(std::move(task));
        }
        cv_.notify_one();
    }

    bool isMainThread() const override {
        return std::this_thread::get_id() == worker_.get_id();
    }

  private:
    void runLoop() {
        while (true) {
            std::function<void()> task;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                cv_.wait(lock, [this]() {
                    return stopping_ || !tasks_.empty();
                });
                if (stopping_ && tasks_.empty()) {
                    return;
                }
                task = std::move(tasks_.front());
                tasks_.pop_front();
            }
            task();
        }
    }

    std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<std::function<void()>> tasks_;
    bool stopping_ = false;
    std::thread worker_;
};

}  // namespace

std::shared_ptr<IMainDispatcher> createPlatformMainDispatcher() {
    return std::make_shared<HarmonyMainDispatcher>();
}

}  // namespace unicxx
