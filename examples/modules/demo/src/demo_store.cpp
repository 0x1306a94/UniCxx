#include "demo_store.h"

#include "demo/demo_observer.h"
#include "unicxx/logger/logger.h"
#include "unicxx/network/http_pipeline.h"
#include "unicxx/runtime/result.h"

#include <nlohmann/json.hpp>

#include <string>

namespace unicxx::mod::demo {

namespace {

constexpr const char *kUuidUrl = "https://httpbin.org/uuid";

Result<std::string> parseUuidResponse(const network::HttpResponse &response) {
    if (!response.isTransportOk()) {
        return Result<std::string>::err(BizError{-1, response.transportError});
    }
    if (!response.isHttpSuccess()) {
        return Result<std::string>::err(
            BizError{response.statusCode, "HTTP " + std::to_string(response.statusCode)});
    }
    auto doc = nlohmann::json::parse(response.body, nullptr, /*allow_exceptions=*/false);
    if (doc.is_discarded() || !doc.is_object() || !doc.contains("uuid") || !doc["uuid"].is_string()) {
        return Result<std::string>::err(BizError{-2, "Invalid UUID JSON response"});
    }
    std::string uuid = doc["uuid"].get<std::string>();
    if (uuid.empty()) {
        return Result<std::string>::err(BizError{-3, "Empty UUID"});
    }
    return Result<std::string>::ok(std::move(uuid));
}

}  // namespace

std::shared_ptr<DemoStoreImpl> DemoStoreImpl::create(std::shared_ptr<SerialQueue> queue,
                                                     std::shared_ptr<IMainDispatcher> mainDispatcher,
                                                     std::shared_ptr<network::HttpPipeline> pipeline,
                                                     std::shared_ptr<logger::ILogger> logger) {
    return std::shared_ptr<DemoStoreImpl>(new DemoStoreImpl(
        std::move(queue), std::move(mainDispatcher), std::move(pipeline), std::move(logger)));
}

DemoStoreImpl::DemoStoreImpl(std::shared_ptr<SerialQueue> queue,
                             std::shared_ptr<IMainDispatcher> mainDispatcher,
                             std::shared_ptr<network::HttpPipeline> pipeline,
                             std::shared_ptr<logger::ILogger> logger)
    : BaseStore(std::move(queue), std::move(mainDispatcher))
    , pipeline_(std::move(pipeline))
    , logger_(std::move(logger)) {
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

void DemoStoreImpl::fetchUuid() {
    launch(fetchUuidAsync());
}

Task<void> DemoStoreImpl::fetchUuidAsync() {
    if (currentState().status == DemoStatus::Loading) {
        co_return;
    }
    const uint64_t epoch = nextRefreshEpoch();

    DemoState loading = currentState();
    loading.status = DemoStatus::Loading;
    loading.errorMessage = std::nullopt;
    updateState(std::move(loading));

    network::HttpRequest request;
    request.method = "GET";
    request.url = kUuidUrl;

    network::HttpResponse response = co_await pipeline_->sendAsync(std::move(request), queue());
    if (isDestroyed() || !isEpochCurrent(epoch)) {
        co_return;
    }

    auto parsed = parseUuidResponse(response);
    DemoState updated = currentState();
    if (parsed.isOk()) {
        updated.status = DemoStatus::Ready;
        updated.uuid = parsed.takeValue();
        updated.errorMessage = std::nullopt;
        if (logger_) {
            logger_->log(logger::LogLevel::Info, "demo", "Fetched UUID: " + *updated.uuid);
        }
    } else {
        updated.status = DemoStatus::Error;
        updated.errorMessage = parsed.error().message;
        if (logger_) {
            logger_->log(logger::LogLevel::Error, "demo", "Fetch UUID failed: " + parsed.error().message);
        }
    }
    updateState(std::move(updated));
}

void DemoStoreImpl::destroy() {
    destroyStore();
}

std::shared_ptr<DemoStore> DemoStore::create() {
    auto queue = std::make_shared<SerialQueue>(ThreadPool::shared());
    return DemoStoreImpl::create(std::move(queue), IMainDispatcher::current(),
                                 network::defaultHttpPipeline(), logger::defaultLogger());
}

}  // namespace unicxx::mod::demo
