#pragma once

#include "refund/refund_detail_request.h"
#include "refund/refund_quote_request.h"
#include "refund/refund_reason_option.h"
#include "refund/refund_submit_request.h"
#include "refund/refund_ticket_item.h"
#include "unicxx/network/http_engine.h"
#include "unicxx/runtime/result.h"
#include "unicxx/runtime/task.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace unicxx {
class SerialQueue;
}

namespace unicxx::network {
class HttpPipeline;
}

namespace unicxx::mod::refund {

struct RefundDetailPayload {
    std::vector<RefundTicketItem> tickets;
    std::vector<RefundReasonOption> reasons;
};

struct RefundQuotePayload {
    int64_t feeCents = 0;
    int64_t refundAmountCents = 0;
};

class IRefundRepository {
  public:
    virtual ~IRefundRepository() = default;

    virtual Task<Result<RefundDetailPayload>> fetchDetail(
        const std::string &orderId,
        std::shared_ptr<SerialQueue> resumeQueue) = 0;

    virtual Task<Result<RefundQuotePayload>> quote(
        const RefundQuoteRequest &request,
        std::shared_ptr<SerialQueue> resumeQueue,
        network::RequestId *outRequestId) = 0;

    virtual Task<Result<std::string>> submit(
        const RefundSubmitRequest &request,
        std::shared_ptr<SerialQueue> resumeQueue) = 0;

    virtual void cancel(network::RequestId requestId) = 0;
};

class HttpRefundRepository final : public IRefundRepository {
  public:
    explicit HttpRefundRepository(std::shared_ptr<network::HttpPipeline> pipeline);

    Task<Result<RefundDetailPayload>> fetchDetail(
        const std::string &orderId,
        std::shared_ptr<SerialQueue> resumeQueue) override;

    Task<Result<RefundQuotePayload>> quote(
        const RefundQuoteRequest &request,
        std::shared_ptr<SerialQueue> resumeQueue,
        network::RequestId *outRequestId) override;

    Task<Result<std::string>> submit(
        const RefundSubmitRequest &request,
        std::shared_ptr<SerialQueue> resumeQueue) override;

    void cancel(network::RequestId requestId) override;

  private:
    std::shared_ptr<network::HttpPipeline> pipeline_;
};

}  // namespace unicxx::mod::refund
