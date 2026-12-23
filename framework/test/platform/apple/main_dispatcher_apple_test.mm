#include "unicxx/platform/main_dispatcher.h"

#import <CoreFoundation/CoreFoundation.h>

#include <gtest/gtest.h>

#include <atomic>
#include <thread>

namespace unicxx {
namespace {

TEST(AppleMainDispatcherTest, PostsAsynchronouslyOntoMainQueue) {
    IMainDispatcher::setCurrent(nullptr);
    auto dispatcher = IMainDispatcher::current();
    ASSERT_NE(dispatcher, nullptr);
    EXPECT_TRUE(dispatcher->isMainThread());

    std::atomic<bool> executed{false};
    std::atomic<bool> ranOnMainThread{false};
    std::atomic<bool> workerSawMainThread{true};

    std::thread worker([&]() {
        workerSawMainThread.store(dispatcher->isMainThread());
        dispatcher->post([&]() {
            ranOnMainThread.store(dispatcher->isMainThread());
            executed.store(true);
            CFRunLoopStop(CFRunLoopGetMain());
        });
    });

    // Pump the macOS main RunLoop briefly so dispatch_get_main_queue() executes the posted block.
    CFRunLoopRunInMode(kCFRunLoopDefaultMode, 2.0, false);
    worker.join();

    EXPECT_FALSE(workerSawMainThread.load());
    EXPECT_TRUE(executed.load());
    EXPECT_TRUE(ranOnMainThread.load());
}

}  // namespace
}  // namespace unicxx
