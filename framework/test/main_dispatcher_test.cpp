#include "unicxx/platform/main_dispatcher.h"

#include <gtest/gtest.h>

namespace unicxx {
namespace {

class CustomTestDispatcher final : public IMainDispatcher {
  public:
    void post(std::function<void()> task) override {
        ++postedCount;
        if (task)
            task();
    }
    bool isMainThread() const override {
        return true;
    }

    int postedCount = 0;
};

TEST(MainDispatcherTest, CurrentReturnsPlatformInstanceAndSupportsOverride) {
    IMainDispatcher::setCurrent(nullptr);
    auto platformDefault = IMainDispatcher::current();
    ASSERT_NE(platformDefault, nullptr);
    EXPECT_EQ(IMainDispatcher::current(), platformDefault);

    auto custom = std::make_shared<CustomTestDispatcher>();
    IMainDispatcher::setCurrent(custom);
    EXPECT_EQ(IMainDispatcher::current(), custom);

    bool ran = false;
    IMainDispatcher::current()->post([&]() {
        ran = true;
    });
    EXPECT_TRUE(ran);
    EXPECT_EQ(custom->postedCount, 1);

    // Restore default platform dispatcher for subsequent tests
    IMainDispatcher::setCurrent(nullptr);
    EXPECT_NE(IMainDispatcher::current(), custom);
}

}  // namespace
}  // namespace unicxx
