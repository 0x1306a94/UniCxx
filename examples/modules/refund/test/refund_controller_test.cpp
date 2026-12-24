#include "refund_controller.h"

#include "http_refund_repository.h"
#include "refund/refund_json.h"
#include "refund/refund_observer.h"
#include "unicxx/biz_network/biz_http_client.h"
#include "unicxx/network/http_pipeline.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <vector>

namespace unicxx::mod::refund {
namespace {

class InlineMainDispatcher final : public IMainDispatcher {
  public:
    void post(std::function<void()> task) override {
        if (task) {
            task();
        }
    }
    bool isMainThread() const override {
        return true;
    }
};

class MockHttpEngine final : public network::IHttpEngine {
  public:
    using Handler = std::function<void(const network::HttpRequest &, network::HttpCallback)>;

    void setHandler(Handler handler) {
        std::lock_guard<std::mutex> lock(mutex_);
        handler_ = std::move(handler);
    }

    network::RequestId send(const network::HttpRequest &request,
                            network::HttpCallback callback) override {
        const network::RequestId id = nextId_.fetch_add(1);
        Handler handlerCopy;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            handlerCopy = handler_;
        }
        if (handlerCopy) {
            handlerCopy(request, std::move(callback));
        }
        return id;
    }

    void cancel(network::RequestId requestId) override {
        std::lock_guard<std::mutex> lock(mutex_);
        cancelledIds_.push_back(requestId);
    }

    std::vector<network::RequestId> cancelledIds() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return cancelledIds_;
    }

  private:
    std::atomic<network::RequestId> nextId_{1};
    mutable std::mutex mutex_;
    Handler handler_;
    std::vector<network::RequestId> cancelledIds_;
};

class RecordingRefundObserver final : public RefundObserver {
  public:
    void onStateChanged(const RefundState &state) override {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            states_.push_back(state);
        }
        cv_.notify_all();
    }

    void onToast(const std::string &message) override {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            toasts_.push_back(message);
        }
        cv_.notify_all();
    }

    void onSubmitSucceeded(const std::string &refundNo) override {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            submittedRefundNos_.push_back(refundNo);
        }
        cv_.notify_all();
    }

    bool waitState(std::function<bool(const RefundState &)> predicate) {
        std::unique_lock<std::mutex> lock(mutex_);
        return cv_.wait_for(lock, std::chrono::seconds(2), [&]() {
            return !states_.empty() && predicate(states_.back());
        });
    }

    bool waitToastCount(size_t expected) {
        std::unique_lock<std::mutex> lock(mutex_);
        return cv_.wait_for(lock, std::chrono::seconds(2), [&]() {
            return toasts_.size() >= expected;
        });
    }

    bool waitSubmitted() {
        std::unique_lock<std::mutex> lock(mutex_);
        return cv_.wait_for(lock, std::chrono::seconds(2), [&]() {
            return !submittedRefundNos_.empty();
        });
    }

    RefundState latestState() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return states_.back();
    }

    std::vector<std::string> submittedRefundNos() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return submittedRefundNos_;
    }

  private:
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::vector<RefundState> states_;
    std::vector<std::string> toasts_;
    std::vector<std::string> submittedRefundNos_;
};

std::string sampleDetailJson() {
    return R"({
      "tickets": [
        {"ticket_id":"TK-1","passenger_name":"Alice","seat_label":"05A","paid_cents":20000,"refundable":true},
        {"ticket_id":"TK-2","passenger_name":"Bob","seat_label":"05B","paid_cents":10000,"refundable":true},
        {"ticket_id":"TK-3","passenger_name":"Carl","seat_label":"05C","paid_cents":5000,"refundable":false}
      ],
      "reasons": [
        {"code":"schedule","label":"Schedule Change","fee_rate_percent":10},
        {"code":"delay","label":"Train Delay","fee_rate_percent":0}
      ]
    })";
}

void flushQueue(const std::shared_ptr<SerialQueue> &queue) {
    std::mutex mutex;
    std::condition_variable cv;
    bool flushed = false;
    queue->dispatch([&]() {
        {
            std::lock_guard<std::mutex> lock(mutex);
            flushed = true;
        }
        cv.notify_all();
    });
    std::unique_lock<std::mutex> lock(mutex);
    ASSERT_TRUE(cv.wait_for(lock, std::chrono::seconds(2), [&]() {
        return flushed;
    }));
}

TEST(RefundControllerTest, LoadDetailAutoQuoteToggleAndSubmitFlow) {
    auto pool = std::make_shared<ThreadPool>(2);
    auto queue = std::make_shared<SerialQueue>(pool);
    auto dispatcher = std::make_shared<InlineMainDispatcher>();
    auto engine = std::make_shared<MockHttpEngine>();

    std::string submittedRemark;
    engine->setHandler([pool, &submittedRemark](const network::HttpRequest &req, network::HttpCallback cb) {
        pool->submit([req, cb = std::move(cb), &submittedRemark]() {
            network::HttpResponse resp;
            resp.statusCode = 200;
            if (req.url.find("refund_detail") != std::string::npos) {
                resp.body = sampleDetailJson();
            } else if (req.url.find("refund_quote") != std::string::npos) {
                auto parsed = fromJsonString<RefundQuoteRequest>(req.body);
                ASSERT_TRUE(parsed.isOk()) << parsed.error().message;
                int64_t paid = parsed.value().paidCents;
                int32_t rate = parsed.value().feeRatePercent;
                int64_t fee = (paid * rate) / 100;
                RefundQuoteResponse quoteResp;
                quoteResp.feeCents = fee;
                quoteResp.refundAmountCents = paid - fee;
                resp.body = toJsonString(quoteResp);
            } else if (req.url.find("refund_submit") != std::string::npos) {
                auto parsed = fromJsonString<RefundSubmitRequest>(req.body);
                ASSERT_TRUE(parsed.isOk()) << parsed.error().message;
                submittedRemark = parsed.value().remark;
                resp.body = R"({"refund_no":"RF-ORD99-001"})";
            }
            cb(std::move(resp));
        });
    });

    auto pipeline = std::make_shared<network::HttpPipeline>(engine);
    auto repository = std::make_shared<HttpRefundRepository>(pipeline);
    auto controller = RefundControllerImpl::create("ORD-99", queue, dispatcher, repository);
    auto observer = std::make_shared<RecordingRefundObserver>();
    controller->subscribe(observer);

    controller->load();
    ASSERT_TRUE(observer->waitState([](const RefundState &s) {
        return s.pageStatus == RefundPageStatus::Ready && !s.isQuoting &&
            s.refundAmountCents.has_value();
    }));
    EXPECT_EQ(observer->latestState().orderId, "ORD-99");
    EXPECT_EQ(*observer->latestState().feeCents, 2000);
    EXPECT_EQ(*observer->latestState().refundAmountCents, 18000);
    EXPECT_TRUE(observer->latestState().canSubmit);

    controller->toggleTicket("TK-3");
    ASSERT_TRUE(observer->waitToastCount(1));

    controller->toggleTicket("TK-2");
    ASSERT_TRUE(observer->waitState([](const RefundState &s) {
        return s.selectedTicketIds.size() == 2 && !s.isQuoting && s.refundAmountCents.has_value() &&
            *s.refundAmountCents == 27000;
    }));

    controller->selectReason("delay");
    ASSERT_TRUE(observer->waitState([](const RefundState &s) {
        return s.selectedReasonCode == "delay" && !s.isQuoting && s.refundAmountCents.has_value() &&
            *s.refundAmountCents == 30000;
    }));
    EXPECT_EQ(*observer->latestState().feeCents, 0);

    controller->submit("Train delayed 2h");
    ASSERT_TRUE(observer->waitSubmitted());
    EXPECT_EQ(submittedRemark, "Train delayed 2h");
    ASSERT_EQ(observer->submittedRefundNos().size(), 1u);
    EXPECT_EQ(observer->submittedRefundNos()[0], "RF-ORD99-001");
    EXPECT_FALSE(observer->latestState().canSubmit);

    // Dropping controller automatically triggers RAII dispose (no manual destroy() needed).
    controller.reset();
    flushQueue(queue);
    pool->shutdown();
}

TEST(RefundControllerTest, RapidChangeCancelsAndDiscardsStaleQuoteByEpoch) {
    auto pool = std::make_shared<ThreadPool>(2);
    auto queue = std::make_shared<SerialQueue>(pool);
    auto dispatcher = std::make_shared<InlineMainDispatcher>();
    auto engine = std::make_shared<MockHttpEngine>();

    std::mutex heldMutex;
    std::condition_variable heldCv;
    network::HttpCallback heldFirstQuote;
    std::atomic<int> quoteCount{0};

    engine->setHandler([&](const network::HttpRequest &req, network::HttpCallback cb) {
        if (req.url.find("refund_detail") != std::string::npos) {
            pool->submit([cb = std::move(cb)]() {
                cb(network::HttpResponse{200, {}, sampleDetailJson(), ""});
            });
            return;
        }
        if (req.url.find("refund_quote") != std::string::npos) {
            const int seq = quoteCount.fetch_add(1) + 1;
            if (seq == 1) {
                {
                    std::lock_guard<std::mutex> lock(heldMutex);
                    heldFirstQuote = std::move(cb);
                }
                heldCv.notify_all();
                return;
            }
            pool->submit([cb = std::move(cb)]() {
                cb(network::HttpResponse{200, {}, R"({"fee_cents":0,"refund_amount_cents":20000})", ""});
            });
        }
    });

    auto pipeline = std::make_shared<network::HttpPipeline>(engine);
    auto repository = std::make_shared<HttpRefundRepository>(pipeline);
    auto controller = RefundControllerImpl::create("ORD-100", queue, dispatcher, repository);
    auto observer = std::make_shared<RecordingRefundObserver>();
    controller->subscribe(observer);

    controller->load();
    {
        std::unique_lock<std::mutex> lock(heldMutex);
        ASSERT_TRUE(heldCv.wait_for(lock, std::chrono::seconds(2), [&]() {
            return static_cast<bool>(heldFirstQuote);
        }));
    }

    controller->selectReason("delay");
    ASSERT_TRUE(observer->waitState([](const RefundState &s) {
        return s.selectedReasonCode == "delay" && !s.isQuoting && s.refundAmountCents.has_value();
    }));
    EXPECT_EQ(*observer->latestState().refundAmountCents, 20000);
    EXPECT_FALSE(engine->cancelledIds().empty());

    heldFirstQuote(network::HttpResponse{200, {}, R"({"fee_cents":9999,"refund_amount_cents":1})", ""});
    flushQueue(queue);

    ASSERT_TRUE(observer->latestState().refundAmountCents.has_value());
    EXPECT_EQ(*observer->latestState().refundAmountCents, 20000);

    controller.reset();
    flushQueue(queue);
    pool->shutdown();
}

TEST(RefundControllerTest, ReleaseAutomaticallyCancelsInFlightQuoteAndIgnoresLateResponse) {
    auto pool = std::make_shared<ThreadPool>(2);
    auto queue = std::make_shared<SerialQueue>(pool);
    auto dispatcher = std::make_shared<InlineMainDispatcher>();
    auto engine = std::make_shared<MockHttpEngine>();

    std::mutex heldMutex;
    std::condition_variable heldCv;
    network::HttpCallback heldQuote;

    engine->setHandler([&](const network::HttpRequest &req, network::HttpCallback cb) {
        if (req.url.find("refund_detail") != std::string::npos) {
            pool->submit([cb = std::move(cb)]() {
                cb(network::HttpResponse{200, {}, sampleDetailJson(), ""});
            });
            return;
        }
        if (req.url.find("refund_quote") != std::string::npos) {
            {
                std::lock_guard<std::mutex> lock(heldMutex);
                heldQuote = std::move(cb);
            }
            heldCv.notify_all();
        }
    });

    auto pipeline = std::make_shared<network::HttpPipeline>(engine);
    auto repository = std::make_shared<HttpRefundRepository>(pipeline);
    auto controller = RefundControllerImpl::create("ORD-102", queue, dispatcher, repository);
    auto observer = std::make_shared<RecordingRefundObserver>();
    controller->subscribe(observer);

    controller->load();
    {
        std::unique_lock<std::mutex> lock(heldMutex);
        ASSERT_TRUE(heldCv.wait_for(lock, std::chrono::seconds(2), [&]() {
            return static_cast<bool>(heldQuote);
        }));
    }

    // Releasing the external handle immediately triggers dispose() & cancels in-flight quote.
    controller.reset();
    flushQueue(queue);
    EXPECT_FALSE(engine->cancelledIds().empty());

    // Delivering the late response after release must be safely ignored without UAF or state update.
    heldQuote(network::HttpResponse{200, {}, R"({"fee_cents":100,"refund_amount_cents":19900})", ""});
    flushQueue(queue);
    EXPECT_FALSE(observer->latestState().refundAmountCents.has_value());

    pool->shutdown();
}

TEST(RefundControllerTest, ReleaseDuringLoadCancelsRequestAndFreesController) {
    auto pool = std::make_shared<ThreadPool>(2);
    auto queue = std::make_shared<SerialQueue>(pool);
    auto dispatcher = std::make_shared<InlineMainDispatcher>();
    auto engine = std::make_shared<MockHttpEngine>();

    // Engine holds the detail request forever and never calls back, even on cancel.
    std::mutex heldMutex;
    std::condition_variable heldCv;
    bool detailSent = false;
    engine->setHandler([&](const network::HttpRequest &, network::HttpCallback) {
        {
            std::lock_guard<std::mutex> lock(heldMutex);
            detailSent = true;
        }
        heldCv.notify_all();
    });

    auto pipeline = std::make_shared<network::HttpPipeline>(engine);
    auto repository = std::make_shared<HttpRefundRepository>(pipeline);
    auto controller = RefundControllerImpl::create("ORD-103", queue, dispatcher, repository);
    auto observer = std::make_shared<RecordingRefundObserver>();
    controller->subscribe(observer);

    controller->load();
    {
        std::unique_lock<std::mutex> lock(heldMutex);
        ASSERT_TRUE(heldCv.wait_for(lock, std::chrono::seconds(2), [&]() {
            return detailSent;
        }));
    }

    controller.reset();
    flushQueue(queue);  // runs onDispose() -> cancel -> schedules coroutine resume
    flushQueue(queue);  // runs coroutine resume -> frame and controller released
    EXPECT_EQ(engine->cancelledIds().size(), 1u);
    EXPECT_EQ(observer.use_count(), 1);

    pool->shutdown();
}

TEST(RefundControllerTest, SubmitFailurePreservesFormAndAllowsRetry) {
    auto pool = std::make_shared<ThreadPool>(2);
    auto queue = std::make_shared<SerialQueue>(pool);
    auto dispatcher = std::make_shared<InlineMainDispatcher>();
    auto engine = std::make_shared<MockHttpEngine>();

    std::atomic<int> submitAttempt{0};
    engine->setHandler([pool, &submitAttempt](const network::HttpRequest &req, network::HttpCallback cb) {
        pool->submit([req, cb = std::move(cb), &submitAttempt]() {
            network::HttpResponse resp;
            if (req.url.find("refund_detail") != std::string::npos) {
                resp.statusCode = 200;
                resp.body = sampleDetailJson();
            } else if (req.url.find("refund_quote") != std::string::npos) {
                resp.statusCode = 200;
                resp.body = R"({"fee_cents":2000,"refund_amount_cents":18000})";
            } else if (req.url.find("refund_submit") != std::string::npos) {
                const int attempt = submitAttempt.fetch_add(1) + 1;
                if (attempt == 1) {
                    resp.statusCode = 500;
                } else {
                    resp.statusCode = 200;
                    resp.body = R"({"refund_no":"RF-RETRY-OK"})";
                }
            }
            cb(std::move(resp));
        });
    });

    auto pipeline = std::make_shared<network::HttpPipeline>(engine);
    auto repository = std::make_shared<HttpRefundRepository>(pipeline);
    auto controller = RefundControllerImpl::create("ORD-101", queue, dispatcher, repository);
    auto observer = std::make_shared<RecordingRefundObserver>();
    controller->subscribe(observer);

    controller->load();
    ASSERT_TRUE(observer->waitState([](const RefundState &s) {
        return s.canSubmit;
    }));

    controller->toggleTicket("TK-1");
    ASSERT_TRUE(observer->waitState([](const RefundState &s) {
        return s.selectedTicketIds.empty() && !s.canSubmit;
    }));
    controller->submit("empty");
    ASSERT_TRUE(observer->waitToastCount(1));

    controller->toggleTicket("TK-1");
    ASSERT_TRUE(observer->waitState([](const RefundState &s) {
        return s.canSubmit;
    }));

    controller->submit("retry note");
    ASSERT_TRUE(observer->waitToastCount(2));
    EXPECT_EQ(observer->latestState().pageStatus, RefundPageStatus::Ready);
    EXPECT_TRUE(observer->latestState().canSubmit);

    controller->submit("retry note");
    ASSERT_TRUE(observer->waitSubmitted());
    EXPECT_EQ(observer->submittedRefundNos()[0], "RF-RETRY-OK");

    controller.reset();
    flushQueue(queue);
    pool->shutdown();
}

TEST(RefundControllerTest, BizNetworkPipelineInjectsTokenAcrossRefundRepositoryRequests) {
    auto pool = std::make_shared<ThreadPool>(2);
    auto queue = std::make_shared<SerialQueue>(pool);
    auto dispatcher = std::make_shared<InlineMainDispatcher>();
    auto engine = std::make_shared<MockHttpEngine>();

    std::atomic<int> tokenFetches{0};
    std::vector<std::string> authHeaders;
    std::mutex authMutex;

    engine->setHandler([&](const network::HttpRequest &request, network::HttpCallback callback) {
        pool->submit([&, request, callback = std::move(callback)]() {
            network::HttpResponse response;
            response.statusCode = 200;
            if (request.url == biz_network::kDefaultTokenUrl) {
                tokenFetches.fetch_add(1);
                response.body = R"({"uuid":"refund-demo-token-uuid"})";
            } else if (request.url.find("refund_detail") != std::string::npos) {
                {
                    std::lock_guard<std::mutex> lock(authMutex);
                    authHeaders.push_back(request.headers.at("Authorization"));
                }
                response.body = sampleDetailJson();
            } else if (request.url.find("refund_quote") != std::string::npos) {
                {
                    std::lock_guard<std::mutex> lock(authMutex);
                    authHeaders.push_back(request.headers.at("Authorization"));
                }
                response.body = R"({"fee_cents":2000,"refund_amount_cents":18000})";
            }
            callback(std::move(response));
        });
    });

    auto pipeline = biz_network::createBizHttpPipeline(engine);
    auto repository = std::make_shared<HttpRefundRepository>(pipeline);
    auto controller = RefundControllerImpl::create("ORD-200", queue, dispatcher, repository);
    auto observer = std::make_shared<RecordingRefundObserver>();
    controller->subscribe(observer);

    controller->load();
    ASSERT_TRUE(observer->waitState([](const RefundState &state) {
        return state.pageStatus == RefundPageStatus::Ready && !state.isQuoting &&
            state.refundAmountCents.has_value();
    }));

    EXPECT_EQ(tokenFetches.load(), 1);
    ASSERT_EQ(authHeaders.size(), 2u);
    EXPECT_EQ(authHeaders[0], "Bearer refund-demo-token-uuid");
    EXPECT_EQ(authHeaders[1], "Bearer refund-demo-token-uuid");

    controller.reset();
    flushQueue(queue);
    pool->shutdown();
}

TEST(RefundJsonTest, GeneratedJsonRoundTripAndExceptionFreeErrorHandling) {
    // 1. Enum round-trip & invalid enum error
    EXPECT_EQ(toJsonString(RefundPageStatus::Ready), "\"READY\"");
    auto statusOk = fromJsonString<RefundPageStatus>("\"LOAD_ERROR\"");
    ASSERT_TRUE(statusOk.isOk());
    EXPECT_EQ(statusOk.value(), RefundPageStatus::LoadError);
    auto statusBad = fromJsonString<RefundPageStatus>("\"UNKNOWN_STATUS\"");
    EXPECT_TRUE(statusBad.isErr());

    // 2. Nested struct + optional + map round-trip (nullopt omitted on serialize)
    RefundSubmitResponse original;
    original.refundNo = "RF-2026-01";
    original.headers = std::map<std::string, std::string>{{"X-Trace", "abc123"}};
    const std::string encoded = toJsonString(original);
    EXPECT_EQ(encoded.find("\"json\""), std::string::npos);
    auto decoded = fromJsonString<RefundSubmitResponse>(encoded);
    ASSERT_TRUE(decoded.isOk()) << decoded.error().message;
    EXPECT_EQ(decoded.value(), original);

    // 3. Lenient decoding: missing / null fields keep C++ defaults
    auto lenient = fromJsonString<RefundTicketItem>(R"({"ticket_id":"TK-9","paid_cents":null})");
    ASSERT_TRUE(lenient.isOk()) << lenient.error().message;
    EXPECT_EQ(lenient.value().ticketId, "TK-9");
    EXPECT_EQ(lenient.value().passengerName, "");
    EXPECT_EQ(lenient.value().paidCents, 0);
    EXPECT_FALSE(lenient.value().refundable);

    // 4. Exception-free error handling under -fno-exceptions
    EXPECT_TRUE(fromJsonString<RefundTicketItem>("{invalid json").isErr());
    EXPECT_TRUE(fromJsonString<RefundTicketItem>("[1,2,3]").isErr());
    EXPECT_TRUE(fromJsonString<RefundTicketItem>(R"({"paid_cents":"not_a_number"})").isErr());
    EXPECT_TRUE(fromJsonString<RefundReasonOption>(R"({"fee_rate_percent":999999999999})").isErr());
}

}  // namespace
}  // namespace unicxx::mod::refund
