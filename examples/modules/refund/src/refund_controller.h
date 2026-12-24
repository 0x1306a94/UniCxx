#pragma once

#include "refund/refund_controller.h"
#include "refund/refund_state.h"
#include "refund_repository.h"
#include "unicxx/runtime/state_controller.h"

#include <cstdint>
#include <memory>
#include <string>

namespace unicxx::logger {
class ILogger;
}

namespace unicxx::mod::refund {

class RefundControllerImpl final : public RefundController,
                                   public StateController<RefundControllerImpl, RefundState> {
  public:
    static std::shared_ptr<RefundControllerImpl> create(
        std::string orderId,
        std::shared_ptr<SerialQueue> queue,
        std::shared_ptr<IMainDispatcher> mainDispatcher,
        std::shared_ptr<IRefundRepository> repository,
        std::shared_ptr<logger::ILogger> logger = nullptr);

    void subscribe(std::shared_ptr<RefundObserver> observer) override;
    void load() override;
    void toggleTicket(const std::string &ticketId) override;
    void selectReason(const std::string &reasonCode) override;
    void submit(const std::string &remark) override;

  protected:
    void onDispose() override;

  private:
    RefundControllerImpl(std::string orderId,
                         std::shared_ptr<SerialQueue> queue,
                         std::shared_ptr<IMainDispatcher> mainDispatcher,
                         std::shared_ptr<IRefundRepository> repository,
                         std::shared_ptr<logger::ILogger> logger);

    Task<void> loadAsync();
    Task<void> quoteAsync(uint64_t quoteEpoch);
    Task<void> submitAsync(std::string remark);

    void triggerQuoteLocked();
    void cancelInFlightLocked(std::shared_ptr<CancelToken> &cancelToken);
    void recomputeCanSubmitLocked(RefundState &state) const;
    int64_t selectedPaidCentsLocked() const;
    int32_t selectedFeeRatePercentLocked() const;

    void emitToastLocked(std::string message);
    void emitSubmitSucceededLocked(std::string refundNo);

    std::string orderId_;
    std::shared_ptr<IRefundRepository> repository_;
    std::shared_ptr<logger::ILogger> logger_;
    std::shared_ptr<RefundObserver> observer_;
    uint64_t quoteEpoch_ = 0;
    std::shared_ptr<CancelToken> quoteCancelToken_;
    std::shared_ptr<CancelToken> loadCancelToken_;
};

}  // namespace unicxx::mod::refund
