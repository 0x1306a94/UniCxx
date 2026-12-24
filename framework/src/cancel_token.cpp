#include "unicxx/runtime/cancel_token.h"

namespace unicxx {

bool CancelToken::isCancelled() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return cancelled_;
}

void CancelToken::setCancelHandler(std::function<void()> handler) {
    std::function<void()> immediateHandler;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (cancelled_) {
            immediateHandler = std::move(handler);
        } else {
            cancelHandler_ = std::move(handler);
        }
    }
    if (immediateHandler) {
        immediateHandler();
    }
}

void CancelToken::clearCancelHandler() {
    std::lock_guard<std::mutex> lock(mutex_);
    cancelHandler_ = nullptr;
}

void CancelToken::cancel() {
    std::function<void()> handlerToRun;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (cancelled_) {
            return;
        }
        cancelled_ = true;
        handlerToRun = std::move(cancelHandler_);
    }
    if (handlerToRun) {
        handlerToRun();
    }
}

}  // namespace unicxx
