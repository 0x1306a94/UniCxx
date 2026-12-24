#include "http_refund_repository.h"

#include "refund/refund_detail_request.h"
#include "refund/refund_detail_response.h"
#include "refund/refund_quote_request.h"
#include "refund/refund_quote_response.h"
#include "refund/refund_submit_request.h"
#include "refund/refund_submit_response.h"
#include "unicxx/biz_network/biz_http_client.h"
#include "unicxx/network/http_pipeline.h"

#include <algorithm>
#include <utility>

namespace unicxx::mod::refund {

namespace {

constexpr const char *kRefundDetailUrl = "https://httpbin.org/post?action=refund_detail";
constexpr const char *kRefundQuoteUrl = "https://httpbin.org/post?action=refund_quote";
constexpr const char *kRefundSubmitUrl = "https://httpbin.org/post?action=refund_submit";

Result<RefundDetailPayload> parseDetailResponse(const network::HttpResponse &response) {
    auto parsed = biz_network::parseHttpJsonResponse(response, [](const std::string &body) {
        return RefundDetailResponse::fromJson(body);
    });
    if (!parsed.isOk()) {
        return Result<RefundDetailPayload>::err(parsed.error());
    }
    auto document = parsed.takeValue();
    RefundDetailPayload payload;

    if (document.tickets.has_value() && document.reasons.has_value()) {
        for (auto &item : *document.tickets) {
            if (!item.ticketId.empty()) {
                payload.tickets.push_back(std::move(item));
            }
        }
        for (auto &option : *document.reasons) {
            if (!option.code.empty()) {
                payload.reasons.push_back(std::move(option));
            }
        }
        return Result<RefundDetailPayload>::ok(std::move(payload));
    }

    if (document.json.has_value()) {
        payload.tickets = {
            RefundTicketItem{"TK-001", "张三", "05车 03A · 二等座", 19900, true},
            RefundTicketItem{"TK-002", "李四", "05车 03B · 二等座", 19900, true},
            RefundTicketItem{"TK-003", "王五（已检票）", "05车 03C · 二等座", 9950, false},
        };
        payload.reasons = {
            RefundReasonOption{"schedule_change", "行程变更（10% 手续费）", 10},
            RefundReasonOption{"personal", "个人原因（20% 手续费）", 20},
            RefundReasonOption{"train_delay", "列车晚点 / 停运（免手续费）", 0},
        };
        return Result<RefundDetailPayload>::ok(std::move(payload));
    }

    return Result<RefundDetailPayload>::err(BizError{-3, "Missing detail fields in response"});
}

Result<RefundQuotePayload> parseQuoteResponse(const network::HttpResponse &response) {
    auto parsed = biz_network::parseHttpJsonResponse(response, [](const std::string &body) {
        return RefundQuoteResponse::fromJson(body);
    });
    if (!parsed.isOk()) {
        return Result<RefundQuotePayload>::err(parsed.error());
    }
    const auto &document = parsed.value();

    if (document.refundAmountCents.has_value() && document.feeCents.has_value()) {
        return Result<RefundQuotePayload>::ok(
            RefundQuotePayload{*document.feeCents, *document.refundAmountCents});
    }

    if (document.json.has_value()) {
        const int64_t paidCents = document.json->paidCents;
        const int32_t feeRate = document.json->feeRatePercent;
        RefundQuotePayload payload;
        payload.feeCents = (paidCents * feeRate) / 100;
        payload.refundAmountCents = std::max<int64_t>(0, paidCents - payload.feeCents);
        return Result<RefundQuotePayload>::ok(payload);
    }

    return Result<RefundQuotePayload>::err(BizError{-3, "Missing quote fields in response"});
}

Result<std::string> parseSubmitResponse(const network::HttpResponse &response,
                                        const std::string &orderId) {
    auto parsed = biz_network::parseHttpJsonResponse(response, [](const std::string &body) {
        return RefundSubmitResponse::fromJson(body);
    });
    if (!parsed.isOk()) {
        return Result<std::string>::err(parsed.error());
    }
    auto document = parsed.takeValue();

    if (document.refundNo.has_value() && !document.refundNo->empty()) {
        return Result<std::string>::ok(std::move(*document.refundNo));
    }

    if (document.json.has_value()) {
        std::string suffix = "0001";
        if (document.headers.has_value()) {
            if (auto it = document.headers->find("X-Amzn-Trace-Id");
                it != document.headers->end() && it->second.size() >= 6) {
                suffix = it->second.substr(it->second.size() - 6);
            }
        }
        return Result<std::string>::ok("RF-" + orderId + "-" + suffix);
    }

    return Result<std::string>::err(BizError{-3, "Missing refund_no in response"});
}

}  // namespace

HttpRefundRepository::HttpRefundRepository(std::shared_ptr<network::HttpPipeline> pipeline)
    : pipeline_(std::move(pipeline)) {
}

Task<Result<RefundDetailPayload>> HttpRefundRepository::fetchDetail(
    const std::string &orderId,
    std::shared_ptr<SerialQueue> resumeQueue,
    std::shared_ptr<CancelToken> cancelToken) {
    RefundDetailRequest body;
    body.action = "refund_detail";
    body.orderId = orderId;
    network::HttpResponse response = co_await pipeline_->sendAsync(
        biz_network::makeJsonPostRequest(kRefundDetailUrl, body.toJson()),
        std::move(resumeQueue), std::move(cancelToken));
    co_return parseDetailResponse(response);
}

Task<Result<RefundQuotePayload>> HttpRefundRepository::quote(
    const RefundQuoteParams &params,
    std::shared_ptr<SerialQueue> resumeQueue,
    std::shared_ptr<CancelToken> cancelToken) {
    RefundQuoteRequest body;
    body.action = "refund_quote";
    body.orderId = params.orderId;
    body.ticketIds = params.ticketIds;
    body.reasonCode = params.reasonCode;
    body.paidCents = params.paidCents;
    body.feeRatePercent = params.feeRatePercent;
    network::HttpResponse response = co_await pipeline_->sendAsync(
        biz_network::makeJsonPostRequest(kRefundQuoteUrl, body.toJson()),
        std::move(resumeQueue), std::move(cancelToken));
    co_return parseQuoteResponse(response);
}

Task<Result<std::string>> HttpRefundRepository::submit(
    const RefundSubmitParams &params,
    std::shared_ptr<SerialQueue> resumeQueue) {
    RefundSubmitRequest body;
    body.action = "refund_submit";
    body.orderId = params.orderId;
    body.ticketIds = params.ticketIds;
    body.reasonCode = params.reasonCode;
    body.remark = params.remark;
    body.refundAmountCents = params.refundAmountCents;
    body.feeCents = params.feeCents;
    network::HttpResponse response = co_await pipeline_->sendAsync(
        biz_network::makeJsonPostRequest(kRefundSubmitUrl, body.toJson()),
        std::move(resumeQueue));
    co_return parseSubmitResponse(response, params.orderId);
}

}  // namespace unicxx::mod::refund
