#include "unicxx/biz_network/biz_http_client.h"
#include "unicxx/biz_network/token_interceptor.h"
#include "unicxx/runtime/serial_queue.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <vector>

namespace unicxx::biz_network {
namespace {

class MockHttpEngine final : public network::IHttpEngine {
  public:
    using Handler = std::function<void(const network::HttpRequest &, network::HttpCallback)>;

    void setHandler(Handler handler) {
        std::lock_guard<std::mutex> lock(mutex_);
        handler_ = std::move(handler);
    }

    network::RequestId send(const network::HttpRequest &request,
                            network::HttpCallback callback) override {
        const network::RequestId requestId = nextId_.fetch_add(1);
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

    void cancel(network::RequestId requestId) override {
        std::lock_guard<std::mutex> lock(mutex_);
        cancelledIds_.push_back(requestId);
    }

  private:
    std::atomic<network::RequestId> nextId_{1};
    mutable std::mutex mutex_;
    Handler handler_;
    std::vector<network::RequestId> cancelledIds_;
};

TEST(BizNetworkTest, FetchesTokenOnceCachesItAndInjectsAuthorizationHeader) {
    auto engine = std::make_shared<MockHttpEngine>();
    std::atomic<int> tokenRequests{0};
    std::vector<std::string> observedAuthHeaders;
    std::vector<std::string> observedClientHeaders;

    engine->setHandler([&](const network::HttpRequest &request, network::HttpCallback callback) {
        network::HttpResponse response;
        if (request.url == kDefaultTokenUrl) {
            tokenRequests.fetch_add(1);
            response.statusCode = 200;
            response.body = R"({"uuid":"11111111-2222-3333-4444-555555555555"})";
            callback(std::move(response));
            return;
        }
        observedAuthHeaders.push_back(request.headers.at("Authorization"));
        observedClientHeaders.push_back(request.headers.at("X-Client-Framework"));
        response.statusCode = 200;
        response.body = R"({"ok":true})";
        callback(std::move(response));
    });

    auto pipeline = createBizHttpPipeline(engine);

    network::HttpResponse firstResponse;
    pipeline->send(network::HttpRequest{"GET", "https://api.test/orders/1", {}, "", 1000},
                   [&](network::HttpResponse response) {
                       firstResponse = std::move(response);
                   });

    network::HttpResponse secondResponse;
    pipeline->send(network::HttpRequest{"GET", "https://api.test/orders/2", {}, "", 1000},
                   [&](network::HttpResponse response) {
                       secondResponse = std::move(response);
                   });

    EXPECT_EQ(tokenRequests.load(), 1);
    EXPECT_EQ(firstResponse.statusCode, 200);
    EXPECT_EQ(secondResponse.statusCode, 200);
    ASSERT_EQ(observedAuthHeaders.size(), 2u);
    EXPECT_EQ(observedAuthHeaders[0], "Bearer 11111111-2222-3333-4444-555555555555");
    EXPECT_EQ(observedAuthHeaders[1], "Bearer 11111111-2222-3333-4444-555555555555");
    EXPECT_EQ(observedClientHeaders[0], "UniCxx");
    EXPECT_EQ(observedClientHeaders[1], "UniCxx");
}

TEST(BizNetworkTest, CoalescesConcurrentTokenFetchesAndAllowsCancellingOneWaiter) {
    auto engine = std::make_shared<MockHttpEngine>();
    std::atomic<int> tokenRequests{0};
    std::atomic<int> businessRequests{0};
    network::HttpCallback heldTokenCallback;

    engine->setHandler([&](const network::HttpRequest &request, network::HttpCallback callback) {
        if (request.url == kDefaultTokenUrl) {
            tokenRequests.fetch_add(1);
            heldTokenCallback = std::move(callback);
            return;
        }
        businessRequests.fetch_add(1);
        network::HttpResponse response;
        response.statusCode = 200;
        response.body = request.headers.at("Authorization");
        callback(std::move(response));
    });

    auto pipeline = createBizHttpPipeline(engine);

    network::HttpResponse firstResponse;
    network::HttpResponse secondResponse;
    network::HttpResponse thirdResponse;

    const network::RequestId firstId =
        pipeline->send(network::HttpRequest{"GET", "https://api.test/a", {}, "", 1000},
                       [&](network::HttpResponse response) {
                           firstResponse = std::move(response);
                       });
    pipeline->send(network::HttpRequest{"GET", "https://api.test/b", {}, "", 1000},
                   [&](network::HttpResponse response) {
                       secondResponse = std::move(response);
                   });
    pipeline->send(network::HttpRequest{"GET", "https://api.test/c", {}, "", 1000},
                   [&](network::HttpResponse response) {
                       thirdResponse = std::move(response);
                   });

    EXPECT_EQ(tokenRequests.load(), 1);
    EXPECT_EQ(businessRequests.load(), 0);
    ASSERT_TRUE(static_cast<bool>(heldTokenCallback));

    // Cancelling the first waiter must not cancel the shared token fetch for other waiters.
    pipeline->cancel(firstId);
    EXPECT_FALSE(firstResponse.isTransportOk());
    EXPECT_EQ(businessRequests.load(), 0);

    heldTokenCallback(network::HttpResponse{200, {}, R"({"uuid":"shared-token-uuid"})", ""});

    EXPECT_EQ(businessRequests.load(), 2);
    EXPECT_EQ(secondResponse.statusCode, 200);
    EXPECT_EQ(secondResponse.body, "Bearer shared-token-uuid");
    EXPECT_EQ(thirdResponse.statusCode, 200);
    EXPECT_EQ(thirdResponse.body, "Bearer shared-token-uuid");
}

TEST(BizNetworkTest, FailsOriginalRequestWhenTokenFetchFails) {
    auto engine = std::make_shared<MockHttpEngine>();
    std::atomic<int> businessRequests{0};

    engine->setHandler([&](const network::HttpRequest &request, network::HttpCallback callback) {
        if (request.url == kDefaultTokenUrl) {
            callback(network::HttpResponse{503, {}, "", ""});
            return;
        }
        businessRequests.fetch_add(1);
        callback(network::HttpResponse{200, {}, R"({"ok":true})", ""});
    });

    auto pipeline = createBizHttpPipeline(engine);

    network::HttpResponse captured;
    pipeline->send(network::HttpRequest{"POST", "https://api.test/submit", {}, "{}", 1000},
                   [&](network::HttpResponse response) {
                       captured = std::move(response);
                   });

    EXPECT_EQ(businessRequests.load(), 0);
    EXPECT_FALSE(captured.isTransportOk());
    EXPECT_NE(captured.transportError.find("Token fetch failed"), std::string::npos);
}

TEST(BizNetworkTest, RefreshesTokenOn401AndReplaysOriginalRequestOnce) {
    auto engine = std::make_shared<MockHttpEngine>();
    std::atomic<int> tokenFetchCount{0};
    std::vector<std::string> observedTokens;

    engine->setHandler([&](const network::HttpRequest &request, network::HttpCallback callback) {
        if (request.url == kDefaultTokenUrl) {
            const int seq = tokenFetchCount.fetch_add(1) + 1;
            const std::string uuid = (seq == 1) ? "expired-uuid-1" : "fresh-uuid-2";
            callback(network::HttpResponse{200, {}, R"({"uuid":")" + uuid + R"("})", ""});
            return;
        }

        const std::string auth = request.headers.at("Authorization");
        observedTokens.push_back(auth);
        if (auth == "Bearer expired-uuid-1") {
            callback(network::HttpResponse{401, {}, R"({"error":"token expired"})", ""});
            return;
        }
        callback(network::HttpResponse{200, {}, R"({"result":"ok"})", ""});
    });

    auto pipeline = createBizHttpPipeline(engine);

    network::HttpResponse captured;
    pipeline->send(network::HttpRequest{"POST", "https://api.test/protected", {}, "{}", 1000},
                   [&](network::HttpResponse response) {
                       captured = std::move(response);
                   });

    EXPECT_EQ(tokenFetchCount.load(), 2);
    ASSERT_EQ(observedTokens.size(), 2u);
    EXPECT_EQ(observedTokens[0], "Bearer expired-uuid-1");
    EXPECT_EQ(observedTokens[1], "Bearer fresh-uuid-2");
    EXPECT_EQ(captured.statusCode, 200);
    EXPECT_EQ(captured.body, R"({"result":"ok"})");
}

TEST(BizNetworkTest, FailsOverallWhen401TokenRefreshFails) {
    auto engine = std::make_shared<MockHttpEngine>();
    std::atomic<int> tokenFetchCount{0};
    std::atomic<int> businessRequests{0};

    engine->setHandler([&](const network::HttpRequest &request, network::HttpCallback callback) {
        if (request.url == kDefaultTokenUrl) {
            const int seq = tokenFetchCount.fetch_add(1) + 1;
            if (seq == 1) {
                callback(network::HttpResponse{200, {}, R"({"uuid":"initial-uuid"})", ""});
            } else {
                callback(network::HttpResponse{0, {}, "", "network unreachable"});
            }
            return;
        }
        businessRequests.fetch_add(1);
        callback(network::HttpResponse{401, {}, "", ""});
    });

    auto pipeline = createBizHttpPipeline(engine);

    network::HttpResponse captured;
    pipeline->send(network::HttpRequest{"GET", "https://api.test/protected", {}, "", 1000},
                   [&](network::HttpResponse response) {
                       captured = std::move(response);
                   });

    EXPECT_EQ(tokenFetchCount.load(), 2);
    EXPECT_EQ(businessRequests.load(), 1);
    EXPECT_FALSE(captured.isTransportOk());
    EXPECT_NE(captured.transportError.find("network unreachable"), std::string::npos);
}

TEST(BizNetworkTest, DISABLED_LiveHttpbinUuidTokenFlow) {
    auto pipeline = createBizHttpPipeline(network::createPlatformHttpEngine());
    auto pool = std::make_shared<ThreadPool>(1);
    auto queue = std::make_shared<SerialQueue>(pool);

    std::mutex mutex;
    std::condition_variable cv;
    bool done = false;
    network::HttpResponse captured;

    network::HttpRequest request;
    request.method = "POST";
    request.url = "https://httpbin.org/post";
    request.headers["Content-Type"] = "application/json";
    request.body = R"({"ping":"pong"})";

    pipeline->send(std::move(request), [&](network::HttpResponse response) {
        {
            std::lock_guard<std::mutex> lock(mutex);
            captured = std::move(response);
            done = true;
        }
        cv.notify_all();
    });

    {
        std::unique_lock<std::mutex> lock(mutex);
        ASSERT_TRUE(cv.wait_for(lock, std::chrono::seconds(15), [&]() {
            return done;
        }));
    }

    EXPECT_TRUE(captured.isHttpSuccess()) << captured.transportError;
    EXPECT_NE(captured.body.find("\"Authorization\": \"Bearer "), std::string::npos);
    pool->shutdown();
}

}  // namespace
}  // namespace unicxx::biz_network
