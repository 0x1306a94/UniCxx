#pragma once

#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace unicxx {

class ThreadPool {
  public:
    // 0 selects an automatic worker count based on hardware_concurrency() (clamped to 2..4).
    explicit ThreadPool(size_t workerCount = 0);
    ~ThreadPool();

    ThreadPool(const ThreadPool &) = delete;
    ThreadPool &operator=(const ThreadPool &) = delete;

    void submit(std::function<void()> task);
    void shutdown();

    static std::shared_ptr<ThreadPool> shared();
    static void setShared(std::shared_ptr<ThreadPool> pool);

  private:
    void workerLoop();

    std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<std::function<void()>> tasks_;
    std::vector<std::thread> workers_;
    bool stopping_ = false;
};

class SerialQueue : public std::enable_shared_from_this<SerialQueue> {
  public:
    explicit SerialQueue(std::shared_ptr<ThreadPool> pool);

    void dispatch(std::function<void()> task);

  private:
    void drain();

    std::shared_ptr<ThreadPool> pool_;
    std::mutex mutex_;
    std::deque<std::function<void()>> pending_;
    bool running_ = false;
};

}  // namespace unicxx
