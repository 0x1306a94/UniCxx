#pragma once

#include <functional>
#include <mutex>

namespace unicxx {

// Thread-safe, one-shot cancellation signal. Use one token per async operation.
class CancelToken {
  public:
    bool isCancelled() const;
    // Runs the handler immediately if already cancelled. Replaces any previous handler.
    void setCancelHandler(std::function<void()> handler);
    void clearCancelHandler();
    void cancel();

  private:
    mutable std::mutex mutex_;
    bool cancelled_ = false;
    std::function<void()> cancelHandler_;
};

}  // namespace unicxx
