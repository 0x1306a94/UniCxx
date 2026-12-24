#pragma once

#include "refund/refund_reason_option.h"
#include "refund/refund_ticket_item.h"
#include "unicxx/runtime/cancel_token.h"
#include "unicxx/runtime/result.h"
#include "unicxx/runtime/task.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace unicxx {
class SerialQueue;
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

struct RefundQuoteParams {
    std::string orderId;
    std::vector<std::string> ticketIds;
    std::string reasonCode;
    int64_t paidCents = 0;
    int32_t feeRatePercent = 0;
};

struct RefundSubmitParams {
    std::string orderId;
    std::vector<std::string> ticketIds;
    std::string reasonCode;
    std::string remark;
    int64_t refundAmountCents = 0;
    int64_t feeCents = 0;
};

// Business-level data access. Transport and wire formats stay inside implementations.
// Cancelling cancelToken resumes the awaiting coroutine with an error result.
class IRefundRepository {
  public:
    virtual ~IRefundRepository() = default;

    virtual Task<Result<RefundDetailPayload>> fetchDetail(
        const std::string &orderId,
        std::shared_ptr<SerialQueue> resumeQueue,
        std::shared_ptr<CancelToken> cancelToken) = 0;

    virtual Task<Result<RefundQuotePayload>> quote(
        const RefundQuoteParams &params,
        std::shared_ptr<SerialQueue> resumeQueue,
        std::shared_ptr<CancelToken> cancelToken) = 0;

    virtual Task<Result<std::string>> submit(
        const RefundSubmitParams &params,
        std::shared_ptr<SerialQueue> resumeQueue) = 0;
};

}  // namespace unicxx::mod::refund
