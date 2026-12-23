#include "demo_store.h"

#include "demo/demo_observer.h"
#include "unicxx/network/http_pipeline.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <vector>

namespace unicxx::mod::demo {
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

    void cancel(network::RequestId /*requestId*/) override {
    }

  private:
    std::atomic<network::RequestId> nextId_{1};
    std::mutex mutex_;
    Handler handler_;
};

class RecordingDemoObserver final : public DemoObserver {
  public:
    void onStateChanged(const DemoState &state) override {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            states_.push_back(state);
        }
        cv_.notify_all();
    }

    bool waitUntil(std::function<bool(const DemoState &)> predicate) {
        std::unique_lock<std::mutex> lock(mutex_);
        return cv_.wait_for(lock, std::chrono::seconds(2), [&]() {
            return !states_.empty() && predicate(states_.back());
        });
    }

    DemoState latest() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return states_.back();
    }

    size_t count() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return states_.size();
    }

  private:
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::vector<DemoState> states_;
};

TEST(DemoStoreTest, FetchUuidSuccess) {
    auto pool = std::make_shared<ThreadPool>(2);
    auto queue = std::make_shared<SerialQueue>(pool);
    auto dispatcher = std::make_shared<InlineMainDispatcher>();
    auto engine = std::make_shared<MockHttpEngine>();

    std::string requestedUrl;
    engine->setHandler([pool, &requestedUrl](const network::HttpRequest &req, network::HttpCallback cb) {
        requestedUrl = req.url;
        pool->submit([cb = std::move(cb)]() {
            network::HttpResponse resp;
            resp.statusCode = 200;
            resp.body = R"({"uuid":"123e4567-e89b-12d3-a456-426614174000"})";
            cb(std::move(resp));
        });
    });

    auto pipeline = std::make_shared<network::HttpPipeline>(engine);
    auto store = DemoStoreImpl::create(queue, dispatcher, pipeline);
    auto observer = std::make_shared<RecordingDemoObserver>();
    store->subscribe(observer);

    store->fetchUuid();
    ASSERT_TRUE(observer->waitUntil([](const DemoState &s) {
        return s.status == DemoStatus::Ready && s.uuid.has_value();
    }));

    EXPECT_EQ(requestedUrl, "https://httpbin.org/uuid");
    EXPECT_EQ(*observer->latest().uuid, "123e4567-e89b-12d3-a456-426614174000");
    EXPECT_FALSE(observer->latest().errorMessage.has_value());

    store->destroy();
    pool->shutdown();
}

TEST(DemoStoreTest, FetchUuidHandlesErrorsAndRecoversOnRetry) {
    auto pool = std::make_shared<ThreadPool>(2);
    auto queue = std::make_shared<SerialQueue>(pool);
    auto dispatcher = std::make_shared<InlineMainDispatcher>();
    auto engine = std::make_shared<MockHttpEngine>();

    std::atomic<int> attempt{0};
    engine->setHandler([pool, &attempt](const network::HttpRequest & /*req*/, network::HttpCallback cb) {
        const int seq = attempt.fetch_add(1) + 1;
        pool->submit([seq, cb = std::move(cb)]() {
            network::HttpResponse resp;
            if (seq == 1) {
                resp.statusCode = 503;
            } else {
                resp.statusCode = 200;
                resp.body = R"({"uuid":"aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee"})";
            }
            cb(std::move(resp));
        });
    });

    auto pipeline = std::make_shared<network::HttpPipeline>(engine);
    auto store = DemoStoreImpl::create(queue, dispatcher, pipeline);
    auto observer = std::make_shared<RecordingDemoObserver>();
    store->subscribe(observer);

    store->fetchUuid();
    ASSERT_TRUE(observer->waitUntil([](const DemoState &s) {
        return s.status == DemoStatus::Error;
    }));
    ASSERT_TRUE(observer->latest().errorMessage.has_value());
    EXPECT_EQ(*observer->latest().errorMessage, "HTTP 503");

    store->fetchUuid();
    ASSERT_TRUE(observer->waitUntil([](const DemoState &s) {
        return s.status == DemoStatus::Ready && s.uuid.has_value();
    }));
    EXPECT_EQ(*observer->latest().uuid, "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee");
    EXPECT_FALSE(observer->latest().errorMessage.has_value());

    store->destroy();
    pool->shutdown();
}

TEST(DemoStoreTest, DestroyIgnoresInFlightResponse) {
    auto pool = std::make_shared<ThreadPool>(2);
    auto queue = std::make_shared<SerialQueue>(pool);
    auto dispatcher = std::make_shared<InlineMainDispatcher>();
    auto engine = std::make_shared<MockHttpEngine>();

    std::mutex heldMutex;
    std::condition_variable heldCv;
    network::HttpCallback heldCallback;

    engine->setHandler([&](const network::HttpRequest & /*req*/, network::HttpCallback cb) {
        {
            std::lock_guard<std::mutex> lock(heldMutex);
            heldCallback = std::move(cb);
        }
        heldCv.notify_all();
    });

    auto pipeline = std::make_shared<network::HttpPipeline>(engine);
    auto store = DemoStoreImpl::create(queue, dispatcher, pipeline);
    auto observer = std::make_shared<RecordingDemoObserver>();
    store->subscribe(observer);

    store->fetchUuid();
    {
        std::unique_lock<std::mutex> lock(heldMutex);
        ASSERT_TRUE(heldCv.wait_for(lock, std::chrono::seconds(2), [&]() {
            return static_cast<bool>(heldCallback);
        }));
    }

    store->destroy();

    network::HttpResponse lateResp;
    lateResp.statusCode = 200;
    lateResp.body = R"({"uuid":"late-uuid"})";
    heldCallback(std::move(lateResp));

    std::mutex flushMutex;
    std::condition_variable flushCv;
    bool flushed = false;
    queue->dispatch([&]() {
        {
            std::lock_guard<std::mutex> lock(flushMutex);
            flushed = true;
        }
        flushCv.notify_all();
    });
    {
        std::unique_lock<std::mutex> lock(flushMutex);
        ASSERT_TRUE(flushCv.wait_for(lock, std::chrono::seconds(2), [&]() {
            return flushed;
        }));
    }

    EXPECT_FALSE(observer->latest().uuid.has_value());
    pool->shutdown();
}

}  // namespace
}  // namespace unicxx::mod::demo
