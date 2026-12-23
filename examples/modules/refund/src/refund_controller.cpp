#include "refund_controller.h"

#include "refund/refund_observer.h"
#include "unicxx/logger/logger.h"
#include "unicxx/network/http_pipeline.h"
#include "unicxx/runtime/result.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <string>
#include <vector>

namespace unicxx::mod::refund {

namespace {

constexpr const char *kRefundDetailUrl = "https://httpbin.org/post?action=refund_detail";
constexpr const char *kRefundQuoteUrl = "https://httpbin.org/post?action=refund_quote";
constexpr const char *kRefundSubmitUrl = "https://httpbin.org/post?action=refund_submit";

struct RefundDetailPayload {
    std::vector<RefundTicketItem> tickets;
    std::vector<RefundReasonOption> reasons;
};

struct RefundQuotePayload {
    int64_t feeCents = 0;
    int64_t refundAmountCents = 0;
};

network::HttpRequest makeJsonPostRequest(const std::string &url, const nlohmann::json &body) {
    network::HttpRequest request;
    request.method = "POST";
    request.url = url;
    request.headers["Content-Type"] = "application/json";
    request.body = body.dump();
    return request;
}

Result<nlohmann::json> parseHttpJson(const network::HttpResponse &response) {
    if (!response.isTransportOk()) {
        return Result<nlohmann::json>::err(BizError{-1, response.transportError});
    }
    if (!response.isHttpSuccess()) {
        return Result<nlohmann::json>::err(
            BizError{response.statusCode, "HTTP " + std::to_string(response.statusCode)});
    }
    auto doc = nlohmann::json::parse(response.body, nullptr, /*allow_exceptions=*/false);
    if (doc.is_discarded() || !doc.is_object()) {
        return Result<nlohmann::json>::err(BizError{-2, "Invalid JSON response"});
    }
    return Result<nlohmann::json>::ok(std::move(doc));
}

Result<RefundDetailPayload> parseDetailResponse(const network::HttpResponse &response) {
    auto docResult = parseHttpJson(response);
    if (!docResult.isOk()) {
        return Result<RefundDetailPayload>::err(docResult.error());
    }
    const auto &doc = docResult.value();
    RefundDetailPayload payload;

    if (doc.contains("tickets") && doc["tickets"].is_array() && doc.contains("reasons") &&
        doc["reasons"].is_array()) {
        for (const auto &entry : doc["tickets"]) {
            if (!entry.is_object()) {
                continue;
            }
            RefundTicketItem item;
            item.ticketId = entry.value("ticket_id", "");
            item.passengerName = entry.value("passenger_name", "");
            item.seatLabel = entry.value("seat_label", "");
            item.paidCents = entry.value("paid_cents", static_cast<int64_t>(0));
            item.refundable = entry.value("refundable", true);
            if (!item.ticketId.empty()) {
                payload.tickets.push_back(std::move(item));
            }
        }
        for (const auto &entry : doc["reasons"]) {
            if (!entry.is_object()) {
                continue;
            }
            RefundReasonOption option;
            option.code = entry.value("code", "");
            option.label = entry.value("label", "");
            option.feeRatePercent = entry.value("fee_rate_percent", 0);
            if (!option.code.empty()) {
                payload.reasons.push_back(std::move(option));
            }
        }
        return Result<RefundDetailPayload>::ok(std::move(payload));
    }

    if (doc.contains("json") && doc["json"].is_object()) {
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
    auto docResult = parseHttpJson(response);
    if (!docResult.isOk()) {
        return Result<RefundQuotePayload>::err(docResult.error());
    }
    const auto &doc = docResult.value();

    if (doc.contains("refund_amount_cents") && doc["refund_amount_cents"].is_number_integer() &&
        doc.contains("fee_cents") && doc["fee_cents"].is_number_integer()) {
        RefundQuotePayload payload;
        payload.feeCents = doc["fee_cents"].get<int64_t>();
        payload.refundAmountCents = doc["refund_amount_cents"].get<int64_t>();
        return Result<RefundQuotePayload>::ok(payload);
    }

    if (doc.contains("json") && doc["json"].is_object()) {
        const auto &echo = doc["json"];
        const int64_t paidCents = echo.value("paid_cents", static_cast<int64_t>(0));
        const int32_t feeRate = echo.value("fee_rate_percent", 0);
        RefundQuotePayload payload;
        payload.feeCents = (paidCents * feeRate) / 100;
        payload.refundAmountCents = std::max<int64_t>(0, paidCents - payload.feeCents);
        return Result<RefundQuotePayload>::ok(payload);
    }

    return Result<RefundQuotePayload>::err(BizError{-3, "Missing quote fields in response"});
}

Result<std::string> parseSubmitResponse(const network::HttpResponse &response,
                                        const std::string &orderId) {
    auto docResult = parseHttpJson(response);
    if (!docResult.isOk()) {
        return Result<std::string>::err(docResult.error());
    }
    const auto &doc = docResult.value();

    if (doc.contains("refund_no") && doc["refund_no"].is_string()) {
        std::string refundNo = doc["refund_no"].get<std::string>();
        if (!refundNo.empty()) {
            return Result<std::string>::ok(std::move(refundNo));
        }
    }

    if (doc.contains("json") && doc["json"].is_object()) {
        std::string suffix = "0001";
        if (doc.contains("headers") && doc["headers"].is_object() &&
            doc["headers"].contains("X-Amzn-Trace-Id") &&
            doc["headers"]["X-Amzn-Trace-Id"].is_string()) {
            const std::string traceId = doc["headers"]["X-Amzn-Trace-Id"].get<std::string>();
            if (traceId.size() >= 6) {
                suffix = traceId.substr(traceId.size() - 6);
            }
        }
        return Result<std::string>::ok("RF-" + orderId + "-" + suffix);
    }

    return Result<std::string>::err(BizError{-3, "Missing refund_no in response"});
}

}  // namespace

std::shared_ptr<RefundControllerImpl> RefundControllerImpl::create(
    std::string orderId,
    std::shared_ptr<SerialQueue> queue,
    std::shared_ptr<IMainDispatcher> mainDispatcher,
    std::shared_ptr<network::HttpPipeline> pipeline,
    std::shared_ptr<logger::ILogger> logger) {
    auto impl = std::shared_ptr<RefundControllerImpl>(new RefundControllerImpl(
        std::move(orderId), std::move(queue), std::move(mainDispatcher), std::move(pipeline),
        std::move(logger)));
    return wrapLifetime(std::move(impl));
}

RefundControllerImpl::RefundControllerImpl(std::string orderId,
                                           std::shared_ptr<SerialQueue> queue,
                                           std::shared_ptr<IMainDispatcher> mainDispatcher,
                                           std::shared_ptr<network::HttpPipeline> pipeline,
                                           std::shared_ptr<logger::ILogger> logger)
    : StateController(std::move(queue), std::move(mainDispatcher))
    , orderId_(std::move(orderId))
    , pipeline_(std::move(pipeline))
    , logger_(std::move(logger)) {
    mutableState().orderId = orderId_;
}

void RefundControllerImpl::onDispose() {
    cancelInFlightQuoteLocked();
    observer_.reset();
}

void RefundControllerImpl::subscribe(std::shared_ptr<RefundObserver> observer) {
    runOnQueue([obs = observer](RefundControllerImpl &self) mutable {
        self.observer_ = std::move(obs);
    });
    if (!observer) {
        setStateListener(nullptr);
        return;
    }
    setStateListener([obs = std::move(observer)](const RefundState &state) {
        obs->onStateChanged(state);
    });
}

void RefundControllerImpl::load() {
    launch(loadAsync());
}

Task<void> RefundControllerImpl::loadAsync() {
    if (currentState().pageStatus == RefundPageStatus::Loading) {
        co_return;
    }
    const uint64_t epoch = nextRefreshEpoch();
    cancelInFlightQuoteLocked();

    RefundState loading = currentState();
    loading.pageStatus = RefundPageStatus::Loading;
    loading.loadErrorMessage = std::nullopt;
    loading.isQuoting = false;
    loading.refundAmountCents = std::nullopt;
    loading.feeCents = std::nullopt;
    recomputeCanSubmitLocked(loading);
    updateState(std::move(loading));

    nlohmann::json body{
        {"action", "refund_detail"},
        {"order_id", orderId_},
    };
    network::HttpResponse response =
        co_await pipeline_->sendAsync(makeJsonPostRequest(kRefundDetailUrl, body), queue());
    if (isDisposed() || !isEpochCurrent(epoch)) {
        co_return;
    }

    auto parsed = parseDetailResponse(response);
    if (!parsed.isOk()) {
        if (logger_) {
            logger_->log(logger::LogLevel::Error, "refund",
                         "Load detail failed: " + parsed.error().message);
        }
        RefundState failed = currentState();
        failed.pageStatus = RefundPageStatus::LoadError;
        failed.loadErrorMessage = parsed.error().message;
        recomputeCanSubmitLocked(failed);
        updateState(std::move(failed));
        co_return;
    }

    auto detail = parsed.takeValue();
    RefundState ready = currentState();
    ready.pageStatus = RefundPageStatus::Ready;
    ready.loadErrorMessage = std::nullopt;
    ready.tickets = std::move(detail.tickets);
    ready.reasons = std::move(detail.reasons);
    ready.selectedTicketIds.clear();
    ready.selectedReasonCode.clear();
    ready.refundAmountCents = std::nullopt;
    ready.feeCents = std::nullopt;
    ready.submittedRefundNo = std::nullopt;

    for (const auto &ticket : ready.tickets) {
        if (ticket.refundable) {
            ready.selectedTicketIds.push_back(ticket.ticketId);
            break;
        }
    }
    if (!ready.reasons.empty()) {
        ready.selectedReasonCode = ready.reasons.front().code;
    }

    recomputeCanSubmitLocked(ready);
    updateState(std::move(ready));
    triggerQuoteLocked();
}

void RefundControllerImpl::toggleTicket(const std::string &ticketId) {
    runOnQueue([ticketId](RefundControllerImpl &self) {
        const auto &state = self.currentState();
        if (state.pageStatus != RefundPageStatus::Ready || state.isSubmitting ||
            state.submittedRefundNo.has_value()) {
            return;
        }

        auto ticketIt = std::find_if(state.tickets.begin(), state.tickets.end(),
                                     [&](const RefundTicketItem &t) { return t.ticketId == ticketId; });
        if (ticketIt == state.tickets.end()) {
            return;
        }
        if (!ticketIt->refundable) {
            self.emitToastLocked("该车票不可退票");
            return;
        }

        RefundState next = state;
        auto selIt = std::find(next.selectedTicketIds.begin(), next.selectedTicketIds.end(), ticketId);
        if (selIt != next.selectedTicketIds.end()) {
            next.selectedTicketIds.erase(selIt);
        } else {
            next.selectedTicketIds.push_back(ticketId);
        }
        next.refundAmountCents = std::nullopt;
        next.feeCents = std::nullopt;
        self.recomputeCanSubmitLocked(next);
        self.updateState(std::move(next));
        self.triggerQuoteLocked();
    });
}

void RefundControllerImpl::selectReason(const std::string &reasonCode) {
    runOnQueue([reasonCode](RefundControllerImpl &self) {
        const auto &state = self.currentState();
        if (state.pageStatus != RefundPageStatus::Ready || state.isSubmitting ||
            state.submittedRefundNo.has_value()) {
            return;
        }
        if (state.selectedReasonCode == reasonCode) {
            return;
        }
        const bool exists =
            std::any_of(state.reasons.begin(), state.reasons.end(),
                        [&](const RefundReasonOption &r) { return r.code == reasonCode; });
        if (!exists) {
            return;
        }

        RefundState next = state;
        next.selectedReasonCode = reasonCode;
        next.refundAmountCents = std::nullopt;
        next.feeCents = std::nullopt;
        self.recomputeCanSubmitLocked(next);
        self.updateState(std::move(next));
        self.triggerQuoteLocked();
    });
}

void RefundControllerImpl::triggerQuoteLocked() {
    cancelInFlightQuoteLocked();
    const uint64_t quoteEpoch = ++quoteEpoch_;

    const auto &state = currentState();
    if (state.selectedTicketIds.empty() || state.selectedReasonCode.empty()) {
        RefundState cleared = state;
        cleared.isQuoting = false;
        cleared.refundAmountCents = std::nullopt;
        cleared.feeCents = std::nullopt;
        recomputeCanSubmitLocked(cleared);
        updateState(std::move(cleared));
        return;
    }

    launch(quoteAsync(quoteEpoch));
}

Task<void> RefundControllerImpl::quoteAsync(uint64_t quoteEpoch) {
    if (isDisposed() || quoteEpoch != quoteEpoch_) {
        co_return;
    }

    const int64_t paidCents = selectedPaidCentsLocked();
    const int32_t feeRatePercent = selectedFeeRatePercentLocked();

    RefundState quoting = currentState();
    quoting.isQuoting = true;
    quoting.refundAmountCents = std::nullopt;
    quoting.feeCents = std::nullopt;
    recomputeCanSubmitLocked(quoting);
    updateState(std::move(quoting));

    nlohmann::json body{
        {"action", "refund_quote"},
        {"order_id", orderId_},
        {"ticket_ids", currentState().selectedTicketIds},
        {"reason_code", currentState().selectedReasonCode},
        {"paid_cents", paidCents},
        {"fee_rate_percent", feeRatePercent},
    };

    network::HttpResponse response = co_await pipeline_->sendAsync(
        makeJsonPostRequest(kRefundQuoteUrl, body), queue(), &inFlightQuoteReqId_);
    if (isDisposed() || quoteEpoch != quoteEpoch_) {
        co_return;
    }
    inFlightQuoteReqId_ = network::kInvalidRequestId;

    auto parsed = parseQuoteResponse(response);
    RefundState next = currentState();
    next.isQuoting = false;
    if (parsed.isOk()) {
        next.feeCents = parsed.value().feeCents;
        next.refundAmountCents = parsed.value().refundAmountCents;
    } else {
        next.feeCents = std::nullopt;
        next.refundAmountCents = std::nullopt;
        if (logger_) {
            logger_->log(logger::LogLevel::Error, "refund",
                         "Quote failed: " + parsed.error().message);
        }
        emitToastLocked("试算失败：" + parsed.error().message);
    }
    recomputeCanSubmitLocked(next);
    updateState(std::move(next));
}

void RefundControllerImpl::submit(const std::string &remark) {
    launch(submitAsync(remark));
}

Task<void> RefundControllerImpl::submitAsync(std::string remark) {
    const auto &state = currentState();
    if (state.isSubmitting || state.submittedRefundNo.has_value()) {
        co_return;
    }
    if (state.pageStatus != RefundPageStatus::Ready) {
        emitToastLocked("订单信息尚未加载完成");
        co_return;
    }
    if (state.selectedTicketIds.empty()) {
        emitToastLocked("请至少选择一张需要退票的车票");
        co_return;
    }
    if (state.selectedReasonCode.empty()) {
        emitToastLocked("请选择退票原因");
        co_return;
    }
    if (state.isQuoting || !state.refundAmountCents.has_value()) {
        emitToastLocked("正在试算退款金额，请稍候");
        co_return;
    }

    RefundState submitting = state;
    submitting.isSubmitting = true;
    recomputeCanSubmitLocked(submitting);
    updateState(std::move(submitting));

    nlohmann::json body{
        {"action", "refund_submit"},
        {"order_id", orderId_},
        {"ticket_ids", currentState().selectedTicketIds},
        {"reason_code", currentState().selectedReasonCode},
        {"remark", remark},
        {"refund_amount_cents", *currentState().refundAmountCents},
        {"fee_cents", currentState().feeCents.value_or(0)},
    };

    network::HttpResponse response =
        co_await pipeline_->sendAsync(makeJsonPostRequest(kRefundSubmitUrl, body), queue());
    if (isDisposed()) {
        co_return;
    }

    auto parsed = parseSubmitResponse(response, orderId_);
    RefundState next = currentState();
    next.isSubmitting = false;
    if (parsed.isOk()) {
        std::string refundNo = parsed.takeValue();
        next.submittedRefundNo = refundNo;
        recomputeCanSubmitLocked(next);
        updateState(std::move(next));
        if (logger_) {
            logger_->log(logger::LogLevel::Info, "refund", "Submitted refund: " + refundNo);
        }
        emitSubmitSucceededLocked(std::move(refundNo));
    } else {
        recomputeCanSubmitLocked(next);
        updateState(std::move(next));
        if (logger_) {
            logger_->log(logger::LogLevel::Error, "refund",
                         "Submit failed: " + parsed.error().message);
        }
        emitToastLocked("提交失败：" + parsed.error().message);
    }
}

void RefundControllerImpl::cancelInFlightQuoteLocked() {
    if (inFlightQuoteReqId_ != network::kInvalidRequestId) {
        pipeline_->cancel(inFlightQuoteReqId_);
        inFlightQuoteReqId_ = network::kInvalidRequestId;
    }
}

void RefundControllerImpl::recomputeCanSubmitLocked(RefundState &state) const {
    state.canSubmit = state.pageStatus == RefundPageStatus::Ready &&
                      !state.selectedTicketIds.empty() && !state.selectedReasonCode.empty() &&
                      !state.isQuoting && state.refundAmountCents.has_value() &&
                      !state.isSubmitting && !state.submittedRefundNo.has_value();
}

int64_t RefundControllerImpl::selectedPaidCentsLocked() const {
    const auto &state = currentState();
    int64_t total = 0;
    for (const auto &ticket : state.tickets) {
        if (std::find(state.selectedTicketIds.begin(), state.selectedTicketIds.end(),
                      ticket.ticketId) != state.selectedTicketIds.end()) {
            total += ticket.paidCents;
        }
    }
    return total;
}

int32_t RefundControllerImpl::selectedFeeRatePercentLocked() const {
    const auto &state = currentState();
    for (const auto &reason : state.reasons) {
        if (reason.code == state.selectedReasonCode) {
            return reason.feeRatePercent;
        }
    }
    return 0;
}

void RefundControllerImpl::emitToastLocked(std::string message) {
    auto obs = observer_;
    if (!obs) {
        return;
    }
    postToMain([obs = std::move(obs), msg = std::move(message)]() {
        obs->onToast(msg);
    });
}

void RefundControllerImpl::emitSubmitSucceededLocked(std::string refundNo) {
    auto obs = observer_;
    if (!obs) {
        return;
    }
    postToMain([obs = std::move(obs), id = std::move(refundNo)]() {
        obs->onSubmitSucceeded(id);
    });
}

std::shared_ptr<RefundController> RefundController::create(const std::string &orderId) {
    auto queue = std::make_shared<SerialQueue>(ThreadPool::shared());
    return RefundControllerImpl::create(orderId, std::move(queue), IMainDispatcher::current(),
                                        network::defaultHttpPipeline(), logger::defaultLogger());
}

}  // namespace unicxx::mod::refund
