#include "unicxx/network/http_pipeline.h"

#include "unicxx/logger/logger.h"

namespace unicxx::network {

namespace {

std::mutex &defaultNetworkMutex() {
    static std::mutex mutex;
    return mutex;
}

std::shared_ptr<IHttpEngine> &defaultEngineSlot() {
    static std::shared_ptr<IHttpEngine> instance;
    return instance;
}

std::shared_ptr<HttpPipeline> &defaultPipelineSlot() {
    static std::shared_ptr<HttpPipeline> instance;
    return instance;
}

}  // namespace

std::shared_ptr<IHttpEngine> defaultHttpEngine() {
    std::lock_guard<std::mutex> lock(defaultNetworkMutex());
    auto &slot = defaultEngineSlot();
    if (!slot) {
        slot = createPlatformHttpEngine();
    }
    return slot;
}

void setDefaultHttpEngine(std::shared_ptr<IHttpEngine> engine) {
    std::lock_guard<std::mutex> lock(defaultNetworkMutex());
    defaultEngineSlot() = std::move(engine);
    defaultPipelineSlot().reset();
}

std::shared_ptr<HttpPipeline> defaultHttpPipeline() {
    std::lock_guard<std::mutex> lock(defaultNetworkMutex());
    auto &pipelineSlot = defaultPipelineSlot();
    if (!pipelineSlot) {
        auto &engineSlot = defaultEngineSlot();
        if (!engineSlot) {
            engineSlot = createPlatformHttpEngine();
        }
        pipelineSlot = std::make_shared<HttpPipeline>(engineSlot, logger::defaultLogger());
    }
    return pipelineSlot;
}

void setDefaultHttpPipeline(std::shared_ptr<HttpPipeline> pipeline) {
    std::lock_guard<std::mutex> lock(defaultNetworkMutex());
    defaultPipelineSlot() = std::move(pipeline);
}

HttpPipeline::HttpPipeline(std::shared_ptr<IHttpEngine> engine,
                           std::shared_ptr<logger::ILogger> logSink)
    : engine_(std::move(engine))
    , logger_(std::move(logSink)) {
}

void HttpPipeline::addInterceptor(std::shared_ptr<IHttpInterceptor> interceptor) {
    if (interceptor) {
        std::lock_guard<std::mutex> lock(interceptorsMutex_);
        interceptors_.push_back(std::move(interceptor));
    }
}

RequestId HttpPipeline::send(HttpRequest request, HttpCallback callback) {
    if (!engine_) {
        if (callback) {
            HttpResponse resp;
            resp.transportError = "HttpEngine is not configured";
            callback(std::move(resp));
        }
        return kInvalidRequestId;
    }
    return proceed(0, std::move(request), std::move(callback));
}

Task<HttpResponse> HttpPipeline::sendAsync(HttpRequest request,
                                           std::shared_ptr<SerialQueue> resumeQueue,
                                           RequestId *outRequestId) {
    auto self = shared_from_this();
    co_return co_await makeCallbackAwaiter<HttpResponse>(
        [self, req = std::move(request), outRequestId](HttpCallback cb) mutable {
            const RequestId id = self->send(std::move(req), std::move(cb));
            if (outRequestId) {
                *outRequestId = id;
            }
        },
        std::move(resumeQueue));
}

void HttpPipeline::cancel(RequestId requestId) {
    if (engine_ && requestId != kInvalidRequestId) {
        engine_->cancel(requestId);
    }
}

RequestId HttpPipeline::proceed(size_t index, HttpRequest request, HttpCallback callback) {
    std::shared_ptr<IHttpInterceptor> interceptor;
    {
        std::lock_guard<std::mutex> lock(interceptorsMutex_);
        if (index < interceptors_.size()) {
            interceptor = interceptors_[index];
        }
    }
    if (interceptor) {
        auto self = shared_from_this();
        auto nextFn = [self, index](HttpRequest nextReq, HttpCallback nextCb) -> RequestId {
            return self->proceed(index + 1, std::move(nextReq), std::move(nextCb));
        };
        return interceptor->intercept(std::move(request), std::move(nextFn), std::move(callback));
    }

    if (logger_) {
        logger_->log(logger::LogLevel::Debug, "HttpPipeline", request.method + " " + request.url);
    }
    return engine_->send(request, std::move(callback));
}

}  // namespace unicxx::network
