#pragma once

#include "refund_repository.h"

#include <memory>
#include <string>

namespace unicxx::network {
class HttpPipeline;
}

namespace unicxx::mod::refund {

// IRefundRepository backed by HttpPipeline; owns URLs, request DTOs and response parsing.
class HttpRefundRepository final : public IRefundRepository {
  public:
    explicit HttpRefundRepository(std::shared_ptr<network::HttpPipeline> pipeline);

    Task<Result<RefundDetailPayload>> fetchDetail(
        const std::string &orderId,
        std::shared_ptr<SerialQueue> resumeQueue,
        std::shared_ptr<CancelToken> cancelToken) override;

    Task<Result<RefundQuotePayload>> quote(
        const RefundQuoteParams &params,
        std::shared_ptr<SerialQueue> resumeQueue,
        std::shared_ptr<CancelToken> cancelToken) override;

    Task<Result<std::string>> submit(
        const RefundSubmitParams &params,
        std::shared_ptr<SerialQueue> resumeQueue) override;

  private:
    std::shared_ptr<network::HttpPipeline> pipeline_;
};

}  // namespace unicxx::mod::refund
