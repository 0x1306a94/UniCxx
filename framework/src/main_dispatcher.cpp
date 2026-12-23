#include "unicxx/platform/main_dispatcher.h"

#include <mutex>

namespace unicxx {
namespace {

std::mutex &dispatcherMutex() {
    static std::mutex mutex;
    return mutex;
}

std::shared_ptr<IMainDispatcher> &dispatcherSlot() {
    static std::shared_ptr<IMainDispatcher> instance;
    return instance;
}

}  // namespace

std::shared_ptr<IMainDispatcher> IMainDispatcher::current() {
    std::lock_guard<std::mutex> lock(dispatcherMutex());
    auto &slot = dispatcherSlot();
    if (!slot) {
        slot = createPlatformMainDispatcher();
    }
    return slot;
}

void IMainDispatcher::setCurrent(std::shared_ptr<IMainDispatcher> dispatcher) {
    std::lock_guard<std::mutex> lock(dispatcherMutex());
    dispatcherSlot() = std::move(dispatcher);
}

}  // namespace unicxx
