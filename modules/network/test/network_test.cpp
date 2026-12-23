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
        const RequestId id = nextId_.fetch_add(1);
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

    void cancel(RequestId requestId) override {
        cancelledId_.store(requestId);
    }

    RequestId cancelledId() const {
        return cancelledId_.load();
    }

  private:
    std::atomic<RequestId> nextId_{1};
    std::atomic<RequestId> cancelledId_{kInvalidRequestId};
    std::mutex mutex_;
    Handler handler_;
};

TEST(NetworkModuleTest, InterceptorsRunInOrderAndAllowRetryThroughDownstream) {
    auto pool = std::make_shared<ThreadPool>(2);
    auto httpEngine = std::make_shared<MockHttpEngine>();

    class RetryOnceInterceptor final : public IHttpInterceptor {
      public:
        RequestId intercept(HttpRequest request, NextFn next, HttpCallback callback) override {
            HttpRequest rawCopy = request;
            return next(std::move(request),
                        [rawCopy = std::move(rawCopy), next, cb = std::move(callback)](
                            HttpResponse resp) mutable {
                            if (resp.statusCode == 503) {
                                rawCopy.headers["X-Retry"] = "1";
                                next(std::move(rawCopy), std::move(cb));
                                return;
                            }
                            cb(std::move(resp));
                        });
        }
    };

    class HeaderTransformInterceptor final : public IHttpInterceptor {
      public:
        RequestId intercept(HttpRequest request, NextFn next, HttpCallback callback) override {
            // Must receive clean downstream request without duplicate transform
            EXPECT_EQ(request.headers.count("X-Signed"), 0u);
            request.headers["X-Signed"] = "yes:" + request.headers["X-Retry"];
            transformCount_.fetch_add(1);
            return next(std::move(request), std::move(callback));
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
    httpEngine->setHandler([&](const HttpRequest &req, HttpCallback cb) {
        const int attempt = attempts.fetch_add(1) + 1;
        pool->submit([attempt, req, cb = std::move(cb)]() {
            HttpResponse resp;
            if (attempt == 1) {
                EXPECT_EQ(req.headers.at("X-Signed"), "yes:");
                resp.statusCode = 503;
            } else {
                EXPECT_EQ(req.headers.at("X-Signed"), "yes:1");
                resp.statusCode = 200;
                resp.body = R"({"ok":true})";
            }
            cb(std::move(resp));
        });
    });

    auto pipeline = std::make_shared<HttpPipeline>(httpEngine);
    pipeline->addInterceptor(retryInterceptor);
    pipeline->addInterceptor(signInterceptor);

    std::mutex mutex;
    std::condition_variable cv;
    bool done = false;
    HttpResponse finalResp;

    HttpRequest req;
    req.method = "GET";
    req.url = "/api/ping";
    const RequestId reqId = pipeline->send(std::move(req), [&](HttpResponse resp) {
        {
            std::lock_guard<std::mutex> lock(mutex);
            finalResp = std::move(resp);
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

    EXPECT_NE(reqId, kInvalidRequestId);
    EXPECT_EQ(finalResp.statusCode, 200);
    EXPECT_EQ(attempts.load(), 2);
    EXPECT_EQ(signInterceptor->transformCount(), 2);

    pipeline->cancel(reqId);
    EXPECT_EQ(httpEngine->cancelledId(), reqId);

    pool->shutdown();
}

TEST(NetworkModuleTest, MissingEngineReportsTransportError) {
    auto pipeline = std::make_shared<HttpPipeline>(nullptr);
    HttpResponse captured;
    const RequestId id =
        pipeline->send(HttpRequest{"GET", "/api/fail", {}, "", 1000}, [&](HttpResponse resp) {
            captured = std::move(resp);
        });
    EXPECT_EQ(id, kInvalidRequestId);
    EXPECT_FALSE(captured.isTransportOk());
}

Task<void> runSendAsyncTest(std::shared_ptr<HttpPipeline> pipeline,
                            std::shared_ptr<SerialQueue> queue,
                            std::shared_ptr<HttpResponse> output,
                            std::shared_ptr<std::mutex> mutex,
                            std::shared_ptr<std::condition_variable> cv,
                            std::shared_ptr<bool> done) {
    HttpRequest req;
    req.method = "GET";
    req.url = "/api/coro";
    HttpResponse resp = co_await pipeline->sendAsync(std::move(req), queue);
    {
        std::lock_guard<std::mutex> lock(*mutex);
        *output = std::move(resp);
        *done = true;
    }
    cv->notify_all();
}

TEST(NetworkModuleTest, SendAsyncWorksWithInterceptorsAndResumesOnSerialQueue) {
    auto pool = std::make_shared<ThreadPool>(2);
    auto queue = std::make_shared<SerialQueue>(pool);
    auto httpEngine = std::make_shared<MockHttpEngine>();

    class TagHeaderInterceptor final : public IHttpInterceptor {
      public:
        RequestId intercept(HttpRequest request, NextFn next, HttpCallback callback) override {
            request.headers["X-Coro"] = "true";
            return next(std::move(request), std::move(callback));
        }
    };

    httpEngine->setHandler([pool](const HttpRequest &req, HttpCallback cb) {
        pool->submit([req, cb = std::move(cb)]() {
            HttpResponse resp;
            resp.statusCode = (req.headers.count("X-Coro") && req.headers.at("X-Coro") == "true") ? 200 : 400;
            resp.body = R"({"coro":true})";
            cb(std::move(resp));
        });
    });

    auto pipeline = std::make_shared<HttpPipeline>(httpEngine);
    pipeline->addInterceptor(std::make_shared<TagHeaderInterceptor>());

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
