#include "demo_store.h"

#include "demo/demo_observer.h"
#include "unicxx/network/http_pipeline.h"
#include "unicxx/storage/secure_storage.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <vector>

namespace unicxx::mod::demo {
namespace {

class InlineMainDispatcher final : public IMainDispatcher {
  public:
    void post(std::function<void()> task) override {
        if (task)
            task();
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

  private:
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::vector<DemoState> states_;
};

TEST(DemoStoreTest, RefreshAndLoadMorePagination) {
    auto pool = std::make_shared<ThreadPool>(2);
    auto queue = std::make_shared<SerialQueue>(pool);
    auto dispatcher = std::make_shared<InlineMainDispatcher>();
    auto eventBus = std::make_shared<EventBus>();
    auto storage = std::make_shared<storage::MemorySecureStorage>();
    auto engine = std::make_shared<MockHttpEngine>();

    engine->setHandler([pool](const network::HttpRequest &req, network::HttpCallback cb) {
        pool->submit([url = req.url, cb = std::move(cb)]() {
            network::HttpResponse resp;
            resp.statusCode = 200;
            if (url.find("page=1") != std::string::npos) {
                resp.body = R"({"has_more":true,"items":[{"id":"1","title":"Alpha"},{"id":"2","title":"Beta"}]})";
            } else {
                resp.body = R"({"has_more":false,"items":[{"id":"3","title":"Gamma"}]})";
            }
            cb(std::move(resp));
        });
    });

    auto pipeline = std::make_shared<network::HttpPipeline>(engine);
    auto store = DemoStoreImpl::create(queue, dispatcher, pipeline, storage, eventBus);
    auto observer = std::make_shared<RecordingDemoObserver>();
    store->subscribe(observer);

    store->refresh();
    ASSERT_TRUE(observer->waitUntil([](const DemoState &s) {
        return s.status == DemoStatus::Ready && s.items.size() == 2;
    }));
    EXPECT_TRUE(observer->latest().hasMore);

    store->loadMore();
    ASSERT_TRUE(observer->waitUntil([](const DemoState &s) {
        return s.items.size() == 3 && !s.hasMore;
    }));
    EXPECT_EQ(observer->latest().items[2].title, "Gamma");

    store->destroy();
    pool->shutdown();
}

TEST(DemoStoreTest, RefreshDiscardsStaleLoadMoreByEpoch) {
    auto pool = std::make_shared<ThreadPool>(2);
    auto queue = std::make_shared<SerialQueue>(pool);
    auto dispatcher = std::make_shared<InlineMainDispatcher>();
    auto eventBus = std::make_shared<EventBus>();
    auto storage = std::make_shared<storage::MemorySecureStorage>();
    auto engine = std::make_shared<MockHttpEngine>();

    std::mutex heldMutex;
    std::condition_variable heldCv;
    network::HttpCallback heldLoadMore;
    std::atomic<int> refreshSeq{0};

    engine->setHandler([&](const network::HttpRequest &req, network::HttpCallback cb) {
        if (req.url.find("page=2") != std::string::npos) {
            {
                std::lock_guard<std::mutex> lock(heldMutex);
                heldLoadMore = std::move(cb);
            }
            heldCv.notify_all();
            return;
        }
        const int seq = refreshSeq.fetch_add(1) + 1;
        pool->submit([seq, cb = std::move(cb)]() {
            network::HttpResponse resp;
            resp.statusCode = 200;
            resp.body = (seq == 1)
                ? R"({"has_more":true,"items":[{"id":"old-1","title":"Old"}]})"
                : R"({"has_more":true,"items":[{"id":"new-1","title":"Fresh"}]})";
            cb(std::move(resp));
        });
    });

    auto pipeline = std::make_shared<network::HttpPipeline>(engine);
    auto store = DemoStoreImpl::create(queue, dispatcher, pipeline, storage, eventBus);
    auto observer = std::make_shared<RecordingDemoObserver>();
    store->subscribe(observer);

    store->refresh();
    ASSERT_TRUE(observer->waitUntil([](const DemoState &s) {
        return s.status == DemoStatus::Ready && s.items.size() == 1 && s.items[0].id == "old-1";
    }));

    store->loadMore();
    {
        std::unique_lock<std::mutex> lock(heldMutex);
        ASSERT_TRUE(heldCv.wait_for(lock, std::chrono::seconds(2), [&]() {
            return static_cast<bool>(heldLoadMore);
        }));
    }

    store->refresh();
    ASSERT_TRUE(observer->waitUntil([](const DemoState &s) {
        return s.status == DemoStatus::Ready && s.items.size() == 1 && s.items[0].id == "new-1";
    }));

    network::HttpResponse staleResp;
    staleResp.statusCode = 200;
    staleResp.body = R"({"has_more":false,"items":[{"id":"stale-2","title":"Stale"}]})";
    heldLoadMore(std::move(staleResp));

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

    ASSERT_EQ(observer->latest().items.size(), 1u);
    EXPECT_EQ(observer->latest().items[0].id, "new-1");

    store->destroy();
    pool->shutdown();
}

TEST(DemoStoreTest, SaveNotePersistsToStorageAndSyncsAcrossStores) {
    auto pool = std::make_shared<ThreadPool>(2);
    auto queueA = std::make_shared<SerialQueue>(pool);
    auto queueB = std::make_shared<SerialQueue>(pool);
    auto dispatcher = std::make_shared<InlineMainDispatcher>();
    auto eventBus = std::make_shared<EventBus>();
    auto storage = std::make_shared<storage::MemorySecureStorage>();
    auto pipeline = std::make_shared<network::HttpPipeline>(std::make_shared<MockHttpEngine>());

    auto storeA = DemoStoreImpl::create(queueA, dispatcher, pipeline, storage, eventBus);
    auto storeB = DemoStoreImpl::create(queueB, dispatcher, pipeline, storage, eventBus);
    auto obsB = std::make_shared<RecordingDemoObserver>();
    storeB->subscribe(obsB);

    storeA->saveNote("hello-unicxx");
    ASSERT_TRUE(obsB->waitUntil([](const DemoState &s) {
        return s.lastSyncedNote.has_value() && *s.lastSyncedNote == "hello-unicxx";
    }));

    auto stored = storage->get("demo.note");
    ASSERT_TRUE(stored.isOk());
    EXPECT_EQ(stored.value(), "hello-unicxx");

    storeA->destroy();
    storeB->destroy();
    pool->shutdown();
}

}  // namespace
}  // namespace unicxx::mod::demo
