#include "unicxx/runtime/result.h"
#include "unicxx/runtime/task.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>

namespace unicxx {
namespace {

class RecordingMainDispatcher final : public IMainDispatcher {
  public:
    void post(std::function<void()> task) override {
        postCount_.fetch_add(1);
        if (task) {
            task();
        }
    }

    bool isMainThread() const override {
        return true;
    }

    int postCount() const {
        return postCount_.load();
    }

  private:
    std::atomic<int> postCount_{0};
};

Task<int> computeValue(int base) {
    co_return base * 2;
}

Task<Result<int>> computeResult(int base) {
    int doubled = co_await computeValue(base);
    co_return Result<int>::ok(doubled + 1);
}

Task<int> deepChain(int depth) {
    if (depth <= 0) {
        co_return 1;
    }
    int prev = co_await deepChain(depth - 1);
    co_return prev + 1;
}

Task<void> runNestedTaskFlow(std::shared_ptr<IMainDispatcher> dispatcher,
                             std::shared_ptr<int> output,
                             std::shared_ptr<std::mutex> mutex,
                             std::shared_ptr<std::condition_variable> cv,
                             std::shared_ptr<bool> done) {
    auto res = co_await computeResult(20);
    co_await switchTo(std::move(dispatcher));
    {
        std::lock_guard<std::mutex> lock(*mutex);
        *output = res.isOk() ? res.value() : -1;
        *done = true;
    }
    cv->notify_all();
}

Task<void> runCallbackAwaiterFlow(std::shared_ptr<ThreadPool> pool,
                                  std::shared_ptr<SerialQueue> queue,
                                  std::shared_ptr<std::string> inlineResult,
                                  std::shared_ptr<std::string> asyncResult,
                                  std::shared_ptr<std::mutex> mutex,
                                  std::shared_ptr<std::condition_variable> cv,
                                  std::shared_ptr<bool> done) {
    std::string syncVal = co_await makeCallbackAwaiter<std::string>(
        [](auto cb) {
            cb("inline-ok");
        },
        queue);

    std::string asyncVal = co_await makeCallbackAwaiter<std::string>(
        [pool](auto cb) {
            pool->submit([cb = std::move(cb)]() mutable {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
                cb("async-ok");
            });
        },
        queue);

    {
        std::lock_guard<std::mutex> lock(*mutex);
        *inlineResult = std::move(syncVal);
        *asyncResult = std::move(asyncVal);
        *done = true;
    }
    cv->notify_all();
}

Task<void> runDeepChainFlow(int depth,
                            std::shared_ptr<int> output,
                            std::shared_ptr<std::mutex> mutex,
                            std::shared_ptr<std::condition_variable> cv,
                            std::shared_ptr<bool> done) {
    int total = co_await deepChain(depth);
    {
        std::lock_guard<std::mutex> lock(*mutex);
        *output = total;
        *done = true;
    }
    cv->notify_all();
}

TEST(TaskTest, NestedTaskAndSwitchToMainDispatcher) {
    auto pool = std::make_shared<ThreadPool>(2);
    auto queue = std::make_shared<SerialQueue>(pool);
    auto dispatcher = std::make_shared<RecordingMainDispatcher>();

    auto output = std::make_shared<int>(0);
    auto mutex = std::make_shared<std::mutex>();
    auto cv = std::make_shared<std::condition_variable>();
    auto done = std::make_shared<bool>(false);

    spawn(queue, runNestedTaskFlow(dispatcher, output, mutex, cv, done));

    {
        std::unique_lock<std::mutex> lock(*mutex);
        ASSERT_TRUE(cv->wait_for(lock, std::chrono::seconds(2), [&]() {
            return *done;
        }));
    }

    EXPECT_EQ(*output, 41);
    EXPECT_EQ(dispatcher->postCount(), 1);
    pool->shutdown();
}

TEST(TaskTest, CallbackAwaiterHandlesInlineAndAsyncCallbacks) {
    auto pool = std::make_shared<ThreadPool>(2);
    auto queue = std::make_shared<SerialQueue>(pool);

    auto inlineResult = std::make_shared<std::string>();
    auto asyncResult = std::make_shared<std::string>();
    auto mutex = std::make_shared<std::mutex>();
    auto cv = std::make_shared<std::condition_variable>();
    auto done = std::make_shared<bool>(false);

    spawn(queue, runCallbackAwaiterFlow(pool, queue, inlineResult, asyncResult, mutex, cv, done));

    {
        std::unique_lock<std::mutex> lock(*mutex);
        ASSERT_TRUE(cv->wait_for(lock, std::chrono::seconds(2), [&]() {
            return *done;
        }));
    }

    EXPECT_EQ(*inlineResult, "inline-ok");
    EXPECT_EQ(*asyncResult, "async-ok");
    pool->shutdown();
}

TEST(TaskTest, DeepCoroutineChainUsesSymmetricTransferWithoutStackOverflow) {
    auto pool = std::make_shared<ThreadPool>(1);
    auto queue = std::make_shared<SerialQueue>(pool);

    auto output = std::make_shared<int>(0);
    auto mutex = std::make_shared<std::mutex>();
    auto cv = std::make_shared<std::condition_variable>();
    auto done = std::make_shared<bool>(false);

    constexpr int kDepth = 1000;
    spawn(queue, runDeepChainFlow(kDepth, output, mutex, cv, done));

    {
        std::unique_lock<std::mutex> lock(*mutex);
        ASSERT_TRUE(cv->wait_for(lock, std::chrono::seconds(5), [&]() {
            return *done;
        }));
    }

    EXPECT_EQ(*output, kDepth + 1);
    pool->shutdown();
}

}  // namespace
}  // namespace unicxx
