#include "unicxx/network/http_pipeline.h"

#include "unicxx/logger/logger.h"

namespace unicxx::network {

HttpPipeline::HttpPipeline(std::shared_ptr<IHttpEngine> engine,
                           std::shared_ptr<logger::ILogger> logSink)
    : engine_(std::move(engine))
    , logger_(std::move(logSink)) {
}

void HttpPipeline::addInterceptor(std::shared_ptr<IHttpInterceptor> interceptor) {
    if (interceptor) {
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
                                           std::shared_ptr<SerialQueue> resumeQueue) {
    auto self = shared_from_this();
    co_return co_await makeCallbackAwaiter<HttpResponse>(
        [self, req = std::move(request)](HttpCallback cb) mutable {
            self->send(std::move(req), std::move(cb));
        },
        std::move(resumeQueue));
}

void HttpPipeline::cancel(RequestId requestId) {
    if (engine_ && requestId != kInvalidRequestId) {
        engine_->cancel(requestId);
    }
}

RequestId HttpPipeline::proceed(size_t index, HttpRequest request, HttpCallback callback) {
    if (index < interceptors_.size()) {
        auto self = shared_from_this();
        auto nextFn = [self, index](HttpRequest nextReq, HttpCallback nextCb) -> RequestId {
            return self->proceed(index + 1, std::move(nextReq), std::move(nextCb));
        };
        return interceptors_[index]->intercept(std::move(request), std::move(nextFn), std::move(callback));
    }

    if (logger_) {
        logger_->log(logger::LogLevel::Debug, "HttpPipeline", request.method + " " + request.url);
    }
    return engine_->send(request, std::move(callback));
}

}  // namespace unicxx::network
