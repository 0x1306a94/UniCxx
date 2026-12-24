#include "unicxx/platform/harmony/harmony_napi_helper.h"
#include "unicxx/platform/main_dispatcher.h"

#include <napi/native_api.h>

#include <atomic>
#include <memory>
#include <mutex>
#include <thread>

namespace unicxx {
namespace {

std::once_flag gInitFlag;
std::atomic<napi_threadsafe_function> gTsfn{nullptr};
std::thread::id gMainThreadId{};

void onCallJs(napi_env env, napi_value /*jsCallback*/, void * /*context*/, void *data) {
    std::unique_ptr<std::function<void()>> task(static_cast<std::function<void()> *>(data));
    if (env == nullptr || !task || !(*task)) {
        return;
    }
    (*task)();
}

void onFinalize(napi_env /*env*/, void * /*finalizeData*/, void * /*finalizeHint*/) {
    gTsfn.store(nullptr, std::memory_order_release);
}

class HarmonyMainDispatcher final : public IMainDispatcher {
  public:
    void post(std::function<void()> task) override {
        if (!task) {
            return;
        }
        napi_threadsafe_function tsfn = gTsfn.load(std::memory_order_acquire);
        if (tsfn == nullptr) {
            return;
        }
        auto *taskPtr = new std::function<void()>(std::move(task));
        if (napi_call_threadsafe_function(tsfn, taskPtr, napi_tsfn_nonblocking) != napi_ok) {
            delete taskPtr;
        }
    }

    bool isMainThread() const override {
        return gTsfn.load(std::memory_order_acquire) != nullptr &&
            std::this_thread::get_id() == gMainThreadId;
    }
};

}  // namespace

std::shared_ptr<IMainDispatcher> createPlatformMainDispatcher() {
    return std::make_shared<HarmonyMainDispatcher>();
}

bool initHarmonyMainDispatcher(napi_env env) {
    if (env == nullptr) {
        return false;
    }
    std::call_once(gInitFlag, [env]() {
        napi_value resourceName = nullptr;
        if (napi_create_string_utf8(env, "UniCxxMainDispatcher", NAPI_AUTO_LENGTH,
                                    &resourceName) != napi_ok) {
            return;
        }
        napi_threadsafe_function tsfn = nullptr;
        if (napi_create_threadsafe_function(env, nullptr, nullptr, resourceName, 0, 1, nullptr,
                                            &onFinalize, nullptr, &onCallJs, &tsfn) == napi_ok &&
            tsfn != nullptr) {
            gMainThreadId = std::this_thread::get_id();
            gTsfn.store(tsfn, std::memory_order_release);
        }
    });
    return gTsfn.load(std::memory_order_acquire) != nullptr;
}

}  // namespace unicxx
