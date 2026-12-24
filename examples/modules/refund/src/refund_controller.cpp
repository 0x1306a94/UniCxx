#include "refund_controller.h"

#include "http_refund_repository.h"
#include "refund/refund_observer.h"
#include "unicxx/biz_network/biz_http_client.h"
#include "unicxx/logger/logger.h"

#include <algorithm>
#include <string>
#include <vector>

namespace unicxx::mod::refund {

std::shared_ptr<RefundControllerImpl> RefundControllerImpl::create(
    std::string orderId,
    std::shared_ptr<SerialQueue> queue,
    std::shared_ptr<IMainDispatcher> mainDispatcher,
    std::shared_ptr<IRefundRepository> repository,
    std::shared_ptr<logger::ILogger> logger) {
    auto impl = std::shared_ptr<RefundControllerImpl>(new RefundControllerImpl(
        std::move(orderId), std::move(queue), std::move(mainDispatcher), std::move(repository),
        std::move(logger)));
    return wrapLifetime(std::move(impl));
}

RefundControllerImpl::RefundControllerImpl(std::string orderId,
                                           std::shared_ptr<SerialQueue> queue,
                                           std::shared_ptr<IMainDispatcher> mainDispatcher,
                                           std::shared_ptr<IRefundRepository> repository,
                                           std::shared_ptr<logger::ILogger> logger)
    : StateController(std::move(queue), std::move(mainDispatcher))
    , orderId_(std::move(orderId))
    , repository_(std::move(repository))
    , logger_(std::move(logger)) {
    mutableState().orderId = orderId_;
}

void RefundControllerImpl::onDispose() {
    cancelInFlightLocked(quoteCancelToken_);
    // Submit is intentionally not cancelled: the server may already have accepted it.
    cancelInFlightLocked(loadCancelToken_);
    observer_.reset();
}

void RefundControllerImpl::subscribe(std::shared_ptr<RefundObserver> observer) {
    runOnQueue([observer](RefundControllerImpl &self) mutable {
        self.observer_ = std::move(observer);
    });
    if (!observer) {
        setStateListener(nullptr);
        return;
    }
    setStateListener([observer = std::move(observer)](const RefundState &state) {
        observer->onStateChanged(state);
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
    cancelInFlightLocked(quoteCancelToken_);

    RefundState loading = currentState();
    loading.pageStatus = RefundPageStatus::Loading;
    loading.loadErrorMessage = std::nullopt;
    loading.isQuoting = false;
    loading.refundAmountCents = std::nullopt;
    loading.feeCents = std::nullopt;
    recomputeCanSubmitLocked(loading);
    updateState(std::move(loading));

    loadCancelToken_ = std::make_shared<CancelToken>();
    Result<RefundDetailPayload> parsed =
        co_await repository_->fetchDetail(orderId_, queue(), loadCancelToken_);
    if (isDisposed() || !isEpochCurrent(epoch)) {
        co_return;
    }
    loadCancelToken_.reset();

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
                                     [&](const RefundTicketItem &ticket) {
                                         return ticket.ticketId == ticketId;
                                     });
        if (ticketIt == state.tickets.end()) {
            return;
        }
        if (!ticketIt->refundable) {
            self.emitToastLocked("该车票不可退票");
            return;
        }

        RefundState next = state;
        auto selectedIt =
            std::find(next.selectedTicketIds.begin(), next.selectedTicketIds.end(), ticketId);
        if (selectedIt != next.selectedTicketIds.end()) {
            next.selectedTicketIds.erase(selectedIt);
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
                        [&](const RefundReasonOption &reason) {
                            return reason.code == reasonCode;
                        });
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
    cancelInFlightLocked(quoteCancelToken_);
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

    RefundQuoteParams params;
    params.orderId = orderId_;
    params.ticketIds = currentState().selectedTicketIds;
    params.reasonCode = currentState().selectedReasonCode;
    params.paidCents = paidCents;
    params.feeRatePercent = feeRatePercent;

    quoteCancelToken_ = std::make_shared<CancelToken>();
    Result<RefundQuotePayload> parsed =
        co_await repository_->quote(params, queue(), quoteCancelToken_);
    if (isDisposed() || quoteEpoch != quoteEpoch_) {
        co_return;
    }
    quoteCancelToken_.reset();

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

    RefundSubmitParams params;
    params.orderId = orderId_;
    params.ticketIds = currentState().selectedTicketIds;
    params.reasonCode = currentState().selectedReasonCode;
    params.remark = remark;
    params.refundAmountCents = *currentState().refundAmountCents;
    params.feeCents = currentState().feeCents.value_or(0);

    Result<std::string> parsed = co_await repository_->submit(params, queue());
    if (isDisposed()) {
        co_return;
    }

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

void RefundControllerImpl::cancelInFlightLocked(std::shared_ptr<CancelToken> &cancelToken) {
    if (cancelToken) {
        cancelToken->cancel();
        cancelToken.reset();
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
    auto observer = observer_;
    if (!observer) {
        return;
    }
    postToMain([observer = std::move(observer), message = std::move(message)]() {
        observer->onToast(message);
    });
}

void RefundControllerImpl::emitSubmitSucceededLocked(std::string refundNo) {
    auto observer = observer_;
    if (!observer) {
        return;
    }
    postToMain([observer = std::move(observer), refundNo = std::move(refundNo)]() {
        observer->onSubmitSucceeded(refundNo);
    });
}

std::shared_ptr<RefundController> RefundController::create(const std::string &orderId) {
    auto queue = std::make_shared<SerialQueue>(ThreadPool::shared());
    auto repository =
        std::make_shared<HttpRefundRepository>(biz_network::defaultBizHttpPipeline());
    return RefundControllerImpl::create(orderId, std::move(queue), IMainDispatcher::current(),
                                        std::move(repository), logger::defaultLogger());
}

}  // namespace unicxx::mod::refund
