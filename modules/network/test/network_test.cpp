#include "unicxx/network/http_pipeline.h"
#include "unicxx/runtime/serial_queue.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <vector>

namespace unicxx::network {
namespace {

class MockHttpEngine final : public IHttpEngine {
  public:
    using Handler = std::function<void(const HttpRequest &, HttpCallback)>;

    void setHandler(Handler handler) {
        std::lock_guard<std::mutex> lock(mutex_);
        handler_ = std::move(handler);
    }

    RequestId send(const HttpRequest &request, HttpCallback callback) override {
        const RequestId requestId = nextId_.fetch_add(1);
        Handler handlerCopy;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            handlerCopy = handler_;
        }
        if (handlerCopy) {
            handlerCopy(request, std::move(callback));
        }
        return requestId;
    }

    void cancel(RequestId requestId) override {
        std::lock_guard<std::mutex> lock(mutex_);
        cancelledIds_.push_back(requestId);
    }

    std::vector<RequestId> cancelledIds() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return cancelledIds_;
    }

  private:
    std::atomic<RequestId> nextId_{1};
    mutable std::mutex mutex_;
    Handler handler_;
    std::vector<RequestId> cancelledIds_;
};

TEST(NetworkModuleTest, InterceptorsRunInOrderAndAllowRetryThroughDownstream) {
    auto pool = std::make_shared<ThreadPool>(2);
    auto httpEngine = std::make_shared<MockHttpEngine>();

    class RetryOnceInterceptor final : public IHttpInterceptor {
      public:
        void intercept(HttpRequest request,
                       Next next,
                       HttpCallback callback,
                       std::shared_ptr<CancelToken> cancelToken) override {
            (void)cancelToken;
            HttpRequest rawCopy = request;
            next(std::move(request),
                 [rawCopy = std::move(rawCopy), next, callback = std::move(callback)](
                     HttpResponse response) mutable {
                     if (response.statusCode == 503) {
                         rawCopy.headers["X-Retry"] = "1";
                         next(std::move(rawCopy), std::move(callback));
                         return;
                     }
                     callback(std::move(response));
                 });
        }
    };

    class HeaderTransformInterceptor final : public IHttpInterceptor {
      public:
        void intercept(HttpRequest request,
                       Next next,
                       HttpCallback callback,
                       std::shared_ptr<CancelToken> cancelToken) override {
            (void)cancelToken;
            // Must receive clean downstream request without duplicate transform
            EXPECT_EQ(request.headers.count("X-Signed"), 0u);
            request.headers["X-Signed"] = "yes:" + request.headers["X-Retry"];
            transformCount_.fetch_add(1);
            next(std::move(request), std::move(callback));
        }
        int transformCount() const {
            return transformCount_.load();
        }

      private:
        std::atomic<int> transformCount_{0};
    };

    auto retryInterceptor = std::make_shared<RetryOnceInterceptor>();
    auto signInterceptor = std::make_shared<HeaderTransformInterceptor>();

    std::atomic<int> attempts{0};
    httpEngine->setHandler([&](const HttpRequest &request, HttpCallback callback) {
        const int attempt = attempts.fetch_add(1) + 1;
        pool->submit([attempt, request, callback = std::move(callback)]() {
            HttpResponse response;
            if (attempt == 1) {
                EXPECT_EQ(request.headers.at("X-Signed"), "yes:");
                response.statusCode = 503;
            } else {
                EXPECT_EQ(request.headers.at("X-Signed"), "yes:1");
                response.statusCode = 200;
                response.body = R"({"ok":true})";
            }
            callback(std::move(response));
        });
    });

    auto pipeline = std::make_shared<HttpPipeline>(httpEngine);
    EXPECT_EQ(pipeline->engine(), httpEngine);
    pipeline->addInterceptor(retryInterceptor);
    pipeline->addInterceptor(signInterceptor);

    std::mutex mutex;
    std::condition_variable cv;
    bool done = false;
    HttpResponse finalResponse;

    HttpRequest request;
    request.method = "GET";
    request.url = "/api/ping";
    const RequestId requestId = pipeline->send(std::move(request), [&](HttpResponse response) {
        {
            std::lock_guard<std::mutex> lock(mutex);
            finalResponse = std::move(response);
            done = true;
        }
        cv.notify_all();
    });

    {
        std::unique_lock<std::mutex> lock(mutex);
        ASSERT_TRUE(cv.wait_for(lock, std::chrono::seconds(2), [&]() {
            return done;
        }));
    }

    EXPECT_NE(requestId, kInvalidRequestId);
    EXPECT_EQ(finalResponse.statusCode, 200);
    EXPECT_EQ(attempts.load(), 2);
    EXPECT_EQ(signInterceptor->transformCount(), 2);

    pool->shutdown();
}

TEST(NetworkModuleTest, RequestAndResponseConvenienceInterceptorsFollowOnionOrder) {
    auto httpEngine = std::make_shared<MockHttpEngine>();
    std::vector<std::string> events;

    httpEngine->setHandler([&](const HttpRequest &request, HttpCallback callback) {
        events.push_back("engine:" + request.headers.at("X-Order"));
        HttpResponse response;
        response.statusCode = 200;
        response.body = "raw";
        callback(std::move(response));
    });

    auto pipeline = std::make_shared<HttpPipeline>(httpEngine);
    pipeline->addRequestInterceptor([&](HttpRequest &request) {
        request.headers["X-Order"] = "1";
        events.push_back("req1");
    });
    pipeline->addResponseInterceptor([&](const HttpRequest &request, HttpResponse &response) {
        events.push_back("resp1:" + request.url);
        response.body += ":resp1";
    });
    pipeline->addRequestInterceptor([&](HttpRequest &request) {
        request.headers["X-Order"] += "->2";
        events.push_back("req2");
    });
    pipeline->addResponseInterceptor([&](const HttpRequest &request, HttpResponse &response) {
        events.push_back("resp2:" + request.url);
        response.body += ":resp2";
    });

    HttpResponse captured;
    pipeline->send(HttpRequest{"GET", "/api/order", {}, "", 1000}, [&](HttpResponse response) {
        captured = std::move(response);
    });

    const std::vector<std::string> expected = {
        "req1",
        "req2",
        "engine:1->2",
        "resp2:/api/order",
        "resp1:/api/order",
    };
    EXPECT_EQ(events, expected);
    EXPECT_EQ(captured.body, "raw:resp2:resp1");
}

TEST(NetworkModuleTest, CancelReachesRetriedEngineRequest) {
    auto httpEngine = std::make_shared<MockHttpEngine>();

    class RetryOnceInterceptor final : public IHttpInterceptor {
      public:
        void intercept(HttpRequest request,
                       Next next,
                       HttpCallback callback,
                       std::shared_ptr<CancelToken> cancelToken) override {
            (void)cancelToken;
            HttpRequest rawCopy = request;
            next(std::move(request),
                 [rawCopy = std::move(rawCopy), next, callback = std::move(callback)](
                     HttpResponse response) mutable {
                     if (response.statusCode == 503) {
                         next(std::move(rawCopy), std::move(callback));
                         return;
                     }
                     callback(std::move(response));
                 });
        }
    };

    std::atomic<int> attempts{0};
    HttpCallback heldSecondCallback;
    httpEngine->setHandler([&](const HttpRequest &request, HttpCallback callback) {
        (void)request;
        const int attempt = attempts.fetch_add(1) + 1;
        if (attempt == 1) {
            HttpResponse response;
            response.statusCode = 503;
            callback(std::move(response));
            return;
        }
        heldSecondCallback = std::move(callback);
    });

    auto pipeline = std::make_shared<HttpPipeline>(httpEngine);
    pipeline->addInterceptor(std::make_shared<RetryOnceInterceptor>());

    const RequestId requestId =
        pipeline->send(HttpRequest{"GET", "/api/retry-cancel", {}, "", 1000}, [](HttpResponse) {
        });

    ASSERT_EQ(attempts.load(), 2);
    pipeline->cancel(requestId);

    const auto cancelled = httpEngine->cancelledIds();
    ASSERT_EQ(cancelled.size(), 1u);
    // First attempt was engine id 1; retry was engine id 2.
    EXPECT_EQ(cancelled[0], 2u);
}

TEST(NetworkModuleTest, CancelDuringAsyncInterceptorStopsDownstream) {
    auto httpEngine = std::make_shared<MockHttpEngine>();
    std::atomic<int> engineCalls{0};
    httpEngine->setHandler([&](const HttpRequest &, HttpCallback) {
        engineCalls.fetch_add(1);
    });

    class HoldingAsyncInterceptor final : public IHttpInterceptor {
      public:
        void intercept(HttpRequest request,
                       Next next,
                       HttpCallback callback,
                       std::shared_ptr<CancelToken> cancelToken) override {
            (void)request;
            (void)next;
            auto sharedCallback = std::make_shared<HttpCallback>(std::move(callback));
            cancelToken->setCancelHandler([sharedCallback, this]() {
                cancelHandlerCalled_.store(true);
                HttpResponse response;
                response.transportError = "Cancelled in async interceptor";
                (*sharedCallback)(std::move(response));
            });
        }

        bool cancelHandlerCalled() const {
            return cancelHandlerCalled_.load();
        }

      private:
        std::atomic<bool> cancelHandlerCalled_{false};
    };

    auto asyncInterceptor = std::make_shared<HoldingAsyncInterceptor>();
    auto pipeline = std::make_shared<HttpPipeline>(httpEngine);
    pipeline->addInterceptor(asyncInterceptor);

    int callbackCount = 0;
    HttpResponse captured;
    const RequestId requestId =
        pipeline->send(HttpRequest{"GET", "/api/async", {}, "", 1000}, [&](HttpResponse response) {
            ++callbackCount;
            captured = std::move(response);
        });

    EXPECT_EQ(engineCalls.load(), 0);
    pipeline->cancel(requestId);

    EXPECT_TRUE(asyncInterceptor->cancelHandlerCalled());
    EXPECT_EQ(callbackCount, 1);
    EXPECT_FALSE(captured.isTransportOk());
    EXPECT_EQ(engineCalls.load(), 0);
}

TEST(NetworkModuleTest, CancelDeliversCallbackWhenEngineSwallowsIt) {
    // Engine never calls back, even on cancel.
    auto httpEngine = std::make_shared<MockHttpEngine>();
    auto pipeline = std::make_shared<HttpPipeline>(httpEngine);

    int callbackCount = 0;
    HttpResponse captured;
    const RequestId requestId =
        pipeline->send(HttpRequest{"GET", "/api/silent", {}, "", 1000}, [&](HttpResponse response) {
            ++callbackCount;
            captured = std::move(response);
        });

    EXPECT_EQ(callbackCount, 0);
    pipeline->cancel(requestId);
    pipeline->cancel(requestId);

    EXPECT_EQ(callbackCount, 1);
    EXPECT_FALSE(captured.isTransportOk());
    EXPECT_EQ(httpEngine->cancelledIds().size(), 1u);
}

TEST(NetworkModuleTest, DuplicateCallbackDeliveryIsIgnored) {
    auto httpEngine = std::make_shared<MockHttpEngine>();
    httpEngine->setHandler([](const HttpRequest &, HttpCallback callback) {
        HttpResponse first;
        first.statusCode = 200;
        first.body = "first";
        callback(first);

        HttpResponse second;
        second.statusCode = 500;
        second.body = "second";
        callback(second);
    });

    auto pipeline = std::make_shared<HttpPipeline>(httpEngine);
    int callbackCount = 0;
    HttpResponse captured;
    pipeline->send(HttpRequest{"GET", "/api/once", {}, "", 1000}, [&](HttpResponse response) {
        ++callbackCount;
        captured = std::move(response);
    });

    EXPECT_EQ(callbackCount, 1);
    EXPECT_EQ(captured.statusCode, 200);
    EXPECT_EQ(captured.body, "first");
}

TEST(NetworkModuleTest, MissingEngineReportsTransportError) {
    auto pipeline = std::make_shared<HttpPipeline>(nullptr);
    HttpResponse captured;
    const RequestId requestId =
        pipeline->send(HttpRequest{"GET", "/api/fail", {}, "", 1000}, [&](HttpResponse response) {
            captured = std::move(response);
        });
    EXPECT_EQ(requestId, kInvalidRequestId);
    EXPECT_FALSE(captured.isTransportOk());
}

Task<void> runSendAsyncTest(std::shared_ptr<HttpPipeline> pipeline,
                            std::shared_ptr<SerialQueue> queue,
                            std::shared_ptr<HttpResponse> output,
                            std::shared_ptr<std::mutex> mutex,
                            std::shared_ptr<std::condition_variable> cv,
                            std::shared_ptr<bool> done) {
    HttpRequest request;
    request.method = "GET";
    request.url = "/api/coro";
    HttpResponse response = co_await pipeline->sendAsync(std::move(request), queue);
    {
        std::lock_guard<std::mutex> lock(*mutex);
        *output = std::move(response);
        *done = true;
    }
    cv->notify_all();
}

TEST(NetworkModuleTest, SendAsyncWorksWithInterceptorsAndResumesOnSerialQueue) {
    auto pool = std::make_shared<ThreadPool>(2);
    auto queue = std::make_shared<SerialQueue>(pool);
    auto httpEngine = std::make_shared<MockHttpEngine>();

    httpEngine->setHandler([pool](const HttpRequest &request, HttpCallback callback) {
        pool->submit([request, callback = std::move(callback)]() {
            HttpResponse response;
            response.statusCode =
                (request.headers.count("X-Coro") && request.headers.at("X-Coro") == "true") ? 200
                                                                                            : 400;
            response.body = R"({"coro":true})";
            callback(std::move(response));
        });
    });

    auto pipeline = std::make_shared<HttpPipeline>(httpEngine);
    pipeline->addRequestInterceptor([](HttpRequest &request) {
        request.headers["X-Coro"] = "true";
    });

    auto output = std::make_shared<HttpResponse>();
    auto mutex = std::make_shared<std::mutex>();
    auto cv = std::make_shared<std::condition_variable>();
    auto done = std::make_shared<bool>(false);

    spawn(queue, runSendAsyncTest(pipeline, queue, output, mutex, cv, done));

    {
        std::unique_lock<std::mutex> lock(*mutex);
        ASSERT_TRUE(cv->wait_for(lock, std::chrono::seconds(2), [&]() {
            return *done;
        }));
    }

    EXPECT_EQ(output->statusCode, 200);
    EXPECT_EQ(output->body, R"({"coro":true})");
    pool->shutdown();
}

}  // namespace
}  // namespace unicxx::network
