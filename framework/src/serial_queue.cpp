#include "unicxx/runtime/serial_queue.h"

#include <algorithm>

namespace unicxx {

namespace {

std::mutex &sharedPoolMutex() {
    static std::mutex mutex;
    return mutex;
}

std::shared_ptr<ThreadPool> &sharedPoolSlot() {
    static std::shared_ptr<ThreadPool> instance;
    return instance;
}

}  // namespace

std::shared_ptr<ThreadPool> ThreadPool::shared() {
    std::lock_guard<std::mutex> lock(sharedPoolMutex());
    auto &slot = sharedPoolSlot();
    if (!slot) {
        slot = std::make_shared<ThreadPool>();
    }
    return slot;
}

void ThreadPool::setShared(std::shared_ptr<ThreadPool> pool) {
    std::lock_guard<std::mutex> lock(sharedPoolMutex());
    sharedPoolSlot() = std::move(pool);
}

ThreadPool::ThreadPool(size_t workerCount) {
    if (workerCount == 0) {
        const size_t cores = std::thread::hardware_concurrency();
        workerCount = std::clamp<size_t>(cores == 0 ? 2 : cores, 2, 4);
    }
    workers_.reserve(workerCount);
    for (size_t i = 0; i < workerCount; ++i) {
        workers_.emplace_back([this]() {
            workerLoop();
        });
    }
}

ThreadPool::~ThreadPool() {
    shutdown();
}

void ThreadPool::submit(std::function<void()> task) {
    if (!task) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_) {
            return;
        }
        tasks_.push_back(std::move(task));
    }
    cv_.notify_one();
}

void ThreadPool::shutdown() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_) {
            return;
        }
        stopping_ = true;
    }
    cv_.notify_all();
    for (auto &worker : workers_) {
        if (worker.joinable()) {
            worker.join();
        }
    }
    workers_.clear();
}

void ThreadPool::workerLoop() {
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

SerialQueue::SerialQueue(std::shared_ptr<ThreadPool> pool)
    : pool_(std::move(pool)) {
}

void SerialQueue::dispatch(std::function<void()> task) {
    if (!task || !pool_) {
        return;
    }
    bool shouldSchedule = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        pending_.push_back(std::move(task));
        if (!running_) {
            running_ = true;
            shouldSchedule = true;
        }
    }
    if (shouldSchedule) {
        auto self = shared_from_this();
        pool_->submit([self]() {
            self->drain();
        });
    }
}

void SerialQueue::drain() {
    while (true) {
        std::function<void()> task;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (pending_.empty()) {
                running_ = false;
                return;
            }
            task = std::move(pending_.front());
            pending_.pop_front();
        }
        task();
    }
}

}  // namespace unicxx
