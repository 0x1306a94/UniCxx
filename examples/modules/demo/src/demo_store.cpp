#include "demo_store.h"

#include "demo/demo_observer.h"
#include "unicxx/logger/logger.h"
#include "unicxx/network/http_pipeline.h"
#include "unicxx/storage/secure_storage.h"

#include <nlohmann/json.hpp>

namespace unicxx::mod::demo {

namespace {

constexpr const char *kNoteKey = "demo.note";

struct PagePayload {
    std::vector<DemoItem> items;
    bool hasMore = false;
};

Result<PagePayload> parsePageResponse(const network::HttpResponse &response) {
    if (!response.isTransportOk()) {
        return Result<PagePayload>::err(BizError{-1, response.transportError});
    }
    if (!response.isHttpSuccess()) {
        return Result<PagePayload>::err(BizError{response.statusCode, "HTTP " + std::to_string(response.statusCode)});
    }
    auto doc = nlohmann::json::parse(response.body, nullptr, /*allow_exceptions=*/false);
    if (doc.is_discarded() || !doc.is_object()) {
        return Result<PagePayload>::err(BizError{-2, "Invalid JSON"});
    }
    PagePayload payload;
    payload.hasMore = doc.contains("has_more") && doc["has_more"].is_boolean() ? doc["has_more"].get<bool>() : false;
    if (doc.contains("items") && doc["items"].is_array()) {
        for (const auto &entry : doc["items"]) {
            if (!entry.is_object())
                continue;
            DemoItem item;
            item.id = entry.contains("id") && entry["id"].is_string() ? entry["id"].get<std::string>() : "";
            item.title = entry.contains("title") && entry["title"].is_string() ? entry["title"].get<std::string>() : "";
            if (!item.id.empty()) {
                payload.items.push_back(std::move(item));
            }
        }
    }
    return Result<PagePayload>::ok(std::move(payload));
}

}  // namespace

std::shared_ptr<DemoStoreImpl>
DemoStoreImpl::create(std::shared_ptr<SerialQueue> queue, std::shared_ptr<IMainDispatcher> mainDispatcher,
                      std::shared_ptr<network::HttpPipeline> pipeline, std::shared_ptr<storage::ISecureStorage> storage,
                      std::shared_ptr<EventBus> eventBus, std::shared_ptr<logger::ILogger> logger) {
    auto store = std::shared_ptr<DemoStoreImpl>(new DemoStoreImpl(std::move(queue), std::move(mainDispatcher),
                                                                  std::move(pipeline), std::move(storage),
                                                                  std::move(eventBus), std::move(logger)));
    store->init();
    return store;
}

DemoStoreImpl::DemoStoreImpl(std::shared_ptr<SerialQueue> queue, std::shared_ptr<IMainDispatcher> mainDispatcher,
                             std::shared_ptr<network::HttpPipeline> pipeline,
                             std::shared_ptr<storage::ISecureStorage> storage, std::shared_ptr<EventBus> eventBus,
                             std::shared_ptr<logger::ILogger> logger)
    : BaseStore(std::move(queue), std::move(mainDispatcher))
    , pipeline_(std::move(pipeline))
    , storage_(std::move(storage))
    , eventBus_(std::move(eventBus))
    , logger_(std::move(logger)) {
}

void DemoStoreImpl::init() {
    if (storage_) {
        auto saved = storage_->get(kNoteKey);
        if (saved.isOk()) {
            mutableState().lastSyncedNote = saved.value();
        }
    }
    if (!eventBus_) {
        return;
    }
    std::weak_ptr<DemoStoreImpl> weakSelf = weak_from_this();
    noteSub_ = eventBus_->subscribe<DemoNoteUpdatedEvent>([weakSelf](const DemoNoteUpdatedEvent &ev) {
        auto self = weakSelf.lock();
        if (!self)
            return;
        self->runOnQueue([note = ev.note](DemoStoreImpl &s) {
            DemoState next = s.currentState();
            next.lastSyncedNote = note;
            s.updateState(std::move(next));
        });
    });
}

void DemoStoreImpl::subscribe(std::shared_ptr<DemoObserver> observer) {
    if (!observer) {
        setStateListener(nullptr);
        return;
    }
    setStateListener([obs = std::move(observer)](const DemoState &state) {
        obs->onStateChanged(state);
    });
}

void DemoStoreImpl::refresh() {
    launch(refreshAsync());
}

Task<void> DemoStoreImpl::refreshAsync() {
    if (logger_) {
        logger_->log(logger::LogLevel::Debug, "http", "call refresh");
    }
    if (currentState().status == DemoStatus::Loading) {
        co_return;
    }
    const uint64_t epoch = nextRefreshEpoch();
    isLoadingMore_ = false;

    DemoState loading = currentState();
    loading.status = DemoStatus::Loading;
    loading.errorMessage = std::nullopt;
    updateState(std::move(loading));

    network::HttpRequest req;
    req.method = "GET";
    req.url = "/api/demo/items?page=1";

    network::HttpResponse resp = co_await pipeline_->sendAsync(std::move(req), queue());
    if (isDestroyed() || !isEpochCurrent(epoch)) {
        co_return;
    }

    auto parsed = parsePageResponse(resp);
    DemoState updated = currentState();
    if (parsed.isOk()) {
        auto page = parsed.takeValue();
        updated.status = DemoStatus::Ready;
        updated.items = std::move(page.items);
        updated.hasMore = page.hasMore;
        updated.errorMessage = std::nullopt;
        currentPage_ = 1;
    } else {
        if (logger_) {
            logger_->log(logger::LogLevel::Error, "http", parsed.error().message);
        }
        updated.status = DemoStatus::Error;
        updated.errorMessage = parsed.error().message;
    }
    updateState(std::move(updated));
}

void DemoStoreImpl::loadMore() {
    launch(loadMoreAsync());
}

Task<void> DemoStoreImpl::loadMoreAsync() {
    const auto &state = currentState();
    if (state.status == DemoStatus::Loading || isLoadingMore_ || !state.hasMore || currentPage_ <= 0) {
        co_return;
    }

    const uint64_t epoch = currentRefreshEpoch();
    const int32_t nextPage = currentPage_ + 1;
    isLoadingMore_ = true;

    network::HttpRequest req;
    req.method = "GET";
    req.url = "/api/demo/items?page=" + std::to_string(nextPage);

    network::HttpResponse resp = co_await pipeline_->sendAsync(std::move(req), queue());
    if (isDestroyed() || !isEpochCurrent(epoch)) {
        co_return;
    }

    isLoadingMore_ = false;
    auto parsed = parsePageResponse(resp);
    DemoState updated = currentState();
    if (parsed.isOk()) {
        auto page = parsed.takeValue();
        updated.items.insert(updated.items.end(), std::make_move_iterator(page.items.begin()),
                             std::make_move_iterator(page.items.end()));
        updated.hasMore = page.hasMore;
        updated.errorMessage = std::nullopt;
        currentPage_ = nextPage;
    } else {
        if (logger_) {
            logger_->log(logger::LogLevel::Error, "http", parsed.error().message);
        }
        updated.errorMessage = parsed.error().message;
    }
    updateState(std::move(updated));
}

void DemoStoreImpl::saveNote(const std::string &note) {
    runOnQueue([note](DemoStoreImpl &self) {
        if (self.storage_) {
            self.storage_->set(kNoteKey, note);
        }
        if (self.eventBus_) {
            self.eventBus_->publish(DemoNoteUpdatedEvent{note});
        } else {
            DemoState next = self.currentState();
            next.lastSyncedNote = note;
            self.updateState(std::move(next));
        }
    });
}

void DemoStoreImpl::destroy() {
    destroyStore([](DemoStoreImpl &self) {
        self.noteSub_.reset();
    });
}

std::shared_ptr<DemoStore> DemoStore::create() {
    static auto sharedPool = std::make_shared<ThreadPool>(2);
    static auto sharedEventBus = std::make_shared<EventBus>();
    static auto sharedStorage = std::make_shared<storage::MemorySecureStorage>();
    auto queue = std::make_shared<SerialQueue>(sharedPool);
    auto pipeline = std::make_shared<network::HttpPipeline>(nullptr, logger::createPlatformLogger());
    return DemoStoreImpl::create(std::move(queue), IMainDispatcher::current(), std::move(pipeline), sharedStorage,
                                 sharedEventBus, logger::createPlatformLogger());
}

}  // namespace unicxx::mod::demo
