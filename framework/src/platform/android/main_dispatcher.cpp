#include "unicxx/platform/main_dispatcher.h"

#include <android/looper.h>
#include <unistd.h>

#include <deque>
#include <mutex>
#include <thread>

namespace unicxx {
namespace {

// Default Android main dispatcher backed by ALooper + pipe when initialized on the UI thread.
// Apps can also call IMainDispatcher::setCurrent(...) to bind a JVM Handler(Looper.getMainLooper()).
class AndroidMainDispatcher final : public IMainDispatcher {
  public:
    AndroidMainDispatcher()
        : mainThreadId_(std::this_thread::get_id()) {
        looper_ = ALooper_forThread();
        if (looper_ != nullptr && pipe(wakePipe_) == 0) {
            ALooper_acquire(looper_);
            ALooper_addFd(looper_, wakePipe_[0], ALOOPER_POLL_CALLBACK, ALOOPER_EVENT_INPUT,
                          &AndroidMainDispatcher::onPipeReadable, this);
        } else {
            looper_ = nullptr;
        }
    }

    ~AndroidMainDispatcher() override {
        if (looper_ != nullptr) {
            ALooper_removeFd(looper_, wakePipe_[0]);
            ALooper_release(looper_);
            looper_ = nullptr;
        }
        if (wakePipe_[0] >= 0)
            close(wakePipe_[0]);
        if (wakePipe_[1] >= 0)
            close(wakePipe_[1]);
    }

    void post(std::function<void()> task) override {
        if (!task) {
            return;
        }
        if (looper_ == nullptr) {
            task();
            return;
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            tasks_.push_back(std::move(task));
        }
        const char signalByte = 1;
        (void)write(wakePipe_[1], &signalByte, 1);
    }

    bool isMainThread() const override {
        return std::this_thread::get_id() == mainThreadId_;
    }

  private:
    static int onPipeReadable(int fd, int /*events*/, void *data) {
        char buffer[64];
        while (read(fd, buffer, sizeof(buffer)) > 0) {
        }
        auto *self = static_cast<AndroidMainDispatcher *>(data);
        self->drain();
        return 1;
    }

    void drain() {
        std::deque<std::function<void()>> batch;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            batch.swap(tasks_);
        }
        for (auto &task : batch) {
            task();
        }
    }

    std::thread::id mainThreadId_;
    ALooper *looper_ = nullptr;
    int wakePipe_[2] = {-1, -1};
    std::mutex mutex_;
    std::deque<std::function<void()>> tasks_;
};

}  // namespace

std::shared_ptr<IMainDispatcher> createPlatformMainDispatcher() {
    return std::make_shared<AndroidMainDispatcher>();
}

}  // namespace unicxx
