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

class RequestInterceptorAdapter final : public IHttpInterceptor {
  public:
    explicit RequestInterceptorAdapter(RequestInterceptor interceptor)
        : interceptor_(std::move(interceptor)) {
    }

    void intercept(HttpRequest request,
                   Next next,
                   HttpCallback callback,
                   std::shared_ptr<CancelToken> cancelToken) override {
        (void)cancelToken;
        interceptor_(request);
        next(std::move(request), std::move(callback));
    }

  private:
    RequestInterceptor interceptor_;
};

class ResponseInterceptorAdapter final : public IHttpInterceptor {
  public:
    explicit ResponseInterceptorAdapter(ResponseInterceptor interceptor)
        : interceptor_(std::move(interceptor)) {
    }

    void intercept(HttpRequest request,
                   Next next,
                   HttpCallback callback,
                   std::shared_ptr<CancelToken> cancelToken) override {
        (void)cancelToken;
        HttpRequest requestSnapshot = request;
        next(std::move(request),
             [interceptor = interceptor_, requestSnapshot = std::move(requestSnapshot),
              callback = std::move(callback)](HttpResponse response) mutable {
                 interceptor(requestSnapshot, response);
                 if (callback) {
                     callback(std::move(response));
                 }
             });
    }

  private:
    ResponseInterceptor interceptor_;
};

HttpResponse makeCancelledResponse() {
    HttpResponse response;
    response.transportError = "Request cancelled";
    return response;
}

}  // namespace

bool CancelToken::isCancelled() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return cancelled_;
}

void CancelToken::setCancelHandler(std::function<void()> handler) {
    std::function<void()> immediateHandler;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (cancelled_) {
            immediateHandler = std::move(handler);
        } else {
            cancelHandler_ = std::move(handler);
        }
    }
    if (immediateHandler) {
        immediateHandler();
    }
}

void CancelToken::clearCancelHandler() {
    std::lock_guard<std::mutex> lock(mutex_);
    cancelHandler_ = nullptr;
}

void CancelToken::cancel() {
    std::function<void()> handlerToRun;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (cancelled_) {
            return;
        }
        cancelled_ = true;
        handlerToRun = std::move(cancelHandler_);
    }
    if (handlerToRun) {
        handlerToRun();
    }
}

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

std::shared_ptr<IHttpEngine> HttpPipeline::engine() const {
    return engine_;
}

void HttpPipeline::addInterceptor(std::shared_ptr<IHttpInterceptor> interceptor) {
    if (interceptor) {
        std::lock_guard<std::mutex> lock(interceptorsMutex_);
        interceptors_.push_back(std::move(interceptor));
    }
}

void HttpPipeline::addRequestInterceptor(RequestInterceptor interceptor) {
    if (interceptor) {
        addInterceptor(std::make_shared<RequestInterceptorAdapter>(std::move(interceptor)));
    }
}

void HttpPipeline::addResponseInterceptor(ResponseInterceptor interceptor) {
    if (interceptor) {
        addInterceptor(std::make_shared<ResponseInterceptorAdapter>(std::move(interceptor)));
    }
}

RequestId HttpPipeline::send(HttpRequest request, HttpCallback callback) {
    if (!engine_) {
        if (callback) {
            HttpResponse response;
            response.transportError = "HttpEngine is not configured";
            callback(std::move(response));
        }
        return kInvalidRequestId;
    }

    const RequestId requestId = nextRequestId_.fetch_add(1, std::memory_order_relaxed);
    auto cancelToken = std::make_shared<CancelToken>();
    auto completed = std::make_shared<std::atomic<bool>>(false);
    std::shared_ptr<InterceptorList> interceptorsSnapshot;
    {
        std::lock_guard<std::mutex> lock(interceptorsMutex_);
        interceptorsSnapshot = std::make_shared<InterceptorList>(interceptors_);
    }
    {
        std::lock_guard<std::mutex> lock(inFlightMutex_);
        inFlightTokens_.emplace(requestId, cancelToken);
    }

    auto self = shared_from_this();
    HttpCallback finalCallback = [self, requestId, cancelToken, completed,
                                  callback = std::move(callback)](HttpResponse response) mutable {
        if (completed->exchange(true, std::memory_order_acq_rel)) {
            return;
        }
        cancelToken->clearCancelHandler();
        self->unregisterInFlight(requestId);
        if (callback) {
            callback(std::move(response));
        }
    };

    proceed(std::move(interceptorsSnapshot), 0, std::move(request), std::move(finalCallback),
            std::move(cancelToken), std::move(completed));
    return requestId;
}

Task<HttpResponse> HttpPipeline::sendAsync(HttpRequest request,
                                           std::shared_ptr<SerialQueue> resumeQueue,
                                           RequestId *outRequestId) {
    auto self = shared_from_this();
    co_return co_await makeCallbackAwaiter<HttpResponse>(
        [self, request = std::move(request), outRequestId](HttpCallback callback) mutable {
            const RequestId requestId = self->send(std::move(request), std::move(callback));
            if (outRequestId) {
                *outRequestId = requestId;
            }
        },
        std::move(resumeQueue));
}

void HttpPipeline::cancel(RequestId requestId) {
    if (requestId == kInvalidRequestId) {
        return;
    }
    std::shared_ptr<CancelToken> cancelToken;
    {
        std::lock_guard<std::mutex> lock(inFlightMutex_);
        auto it = inFlightTokens_.find(requestId);
        if (it != inFlightTokens_.end()) {
            cancelToken = std::move(it->second);
            inFlightTokens_.erase(it);
        }
    }
    if (cancelToken) {
        cancelToken->cancel();
    }
}

void HttpPipeline::unregisterInFlight(RequestId requestId) {
    std::lock_guard<std::mutex> lock(inFlightMutex_);
    inFlightTokens_.erase(requestId);
}

void HttpPipeline::proceed(std::shared_ptr<InterceptorList> interceptors,
                           size_t index,
                           HttpRequest request,
                           HttpCallback callback,
                           std::shared_ptr<CancelToken> cancelToken,
                           std::shared_ptr<std::atomic<bool>> completed) {
    if (cancelToken->isCancelled()) {
        if (callback) {
            callback(makeCancelledResponse());
        }
        return;
    }

    if (index < interceptors->size()) {
        auto self = shared_from_this();
        auto interceptor = (*interceptors)[index];
        IHttpInterceptor::Next next = [self, interceptors, index, cancelToken, completed](
                                          HttpRequest nextRequest,
                                          HttpCallback nextCallback) {
            self->proceed(interceptors, index + 1, std::move(nextRequest), std::move(nextCallback),
                          cancelToken, completed);
        };
        interceptor->intercept(std::move(request), std::move(next), std::move(callback),
                               std::move(cancelToken));
        return;
    }

    if (logger_) {
        logger_->log(logger::LogLevel::Debug, "HttpPipeline", request.method + " " + request.url);
    }

    auto attemptDone = std::make_shared<std::atomic<bool>>(false);
    HttpCallback engineCallback = [attemptDone, callback = std::move(callback)](
                                      HttpResponse response) mutable {
        attemptDone->store(true, std::memory_order_release);
        if (callback) {
            callback(std::move(response));
        }
    };

    const RequestId engineRequestId = engine_->send(request, std::move(engineCallback));
    if (!attemptDone->load(std::memory_order_acquire) &&
        !completed->load(std::memory_order_acquire) && engineRequestId != kInvalidRequestId) {
        cancelToken->setCancelHandler([engine = engine_, engineRequestId]() {
            engine->cancel(engineRequestId);
        });
    }
}

}  // namespace unicxx::network
