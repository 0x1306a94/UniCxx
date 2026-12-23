#include "unicxx/platform/main_dispatcher.h"

#import <Foundation/Foundation.h>
#import <dispatch/dispatch.h>

#include <memory>
#include <utility>

namespace unicxx {
namespace {

class AppleMainDispatcher final : public IMainDispatcher {
  public:
    void post(std::function<void()> task) override {
        if (!task) {
            return;
        }
        auto sharedTask = std::make_shared<std::function<void()>>(std::move(task));
        dispatch_async(dispatch_get_main_queue(), ^{
            (*sharedTask)();
        });
    }

    bool isMainThread() const override {
        return [NSThread isMainThread] == YES;
    }
};

}  // namespace

std::shared_ptr<IMainDispatcher> createPlatformMainDispatcher() {
    return std::make_shared<AppleMainDispatcher>();
}

}  // namespace unicxx
