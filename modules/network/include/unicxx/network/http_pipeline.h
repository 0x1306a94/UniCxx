#pragma once

#include "unicxx/network/http_engine.h"
#include "unicxx/runtime/task.h"

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace unicxx {
class SerialQueue;
}

namespace unicxx::logger {
class ILogger;
}

namespace unicxx::network {

class CancelToken {
  public:
    bool isCancelled() const;
    void setCancelHandler(std::function<void()> handler);
    void clearCancelHandler();
    void cancel();

  private:
    mutable std::mutex mutex_;
    bool cancelled_ = false;
    std::function<void()> cancelHandler_;
};

class IHttpInterceptor {
  public:
    using Next = std::function<void(HttpRequest, HttpCallback)>;

    virtual ~IHttpInterceptor() = default;
    virtual void intercept(HttpRequest request,
                           Next next,
                           HttpCallback callback,
                           std::shared_ptr<CancelToken> cancelToken) = 0;
};

using RequestInterceptor = std::function<void(HttpRequest &)>;
using ResponseInterceptor = std::function<void(const HttpRequest &, HttpResponse &)>;

// Executes registered interceptors in order (onion model) before delegating to IHttpEngine.
class HttpPipeline : public std::enable_shared_from_this<HttpPipeline> {
  public:
    explicit HttpPipeline(std::shared_ptr<IHttpEngine> engine,
                          std::shared_ptr<logger::ILogger> logSink = nullptr);

    std::shared_ptr<IHttpEngine> engine() const;

    void addInterceptor(std::shared_ptr<IHttpInterceptor> interceptor);
    void addRequestInterceptor(RequestInterceptor interceptor);
    void addResponseInterceptor(ResponseInterceptor interceptor);

    RequestId send(HttpRequest request, HttpCallback callback);
    Task<HttpResponse> sendAsync(HttpRequest request,
                                 std::shared_ptr<SerialQueue> resumeQueue = nullptr,
                                 RequestId *outRequestId = nullptr);
    void cancel(RequestId requestId);

  private:
    using InterceptorList = std::vector<std::shared_ptr<IHttpInterceptor>>;

    void proceed(std::shared_ptr<InterceptorList> interceptors,
                 size_t index,
                 HttpRequest request,
                 HttpCallback callback,
                 std::shared_ptr<CancelToken> cancelToken,
                 std::shared_ptr<std::atomic<bool>> completed);

    void unregisterInFlight(RequestId requestId);

    std::shared_ptr<IHttpEngine> engine_;
    std::shared_ptr<logger::ILogger> logger_;
    mutable std::mutex interceptorsMutex_;
    InterceptorList interceptors_;

    std::atomic<RequestId> nextRequestId_{1};
    mutable std::mutex inFlightMutex_;
    std::unordered_map<RequestId, std::shared_ptr<CancelToken>> inFlightTokens_;
};

std::shared_ptr<HttpPipeline> defaultHttpPipeline();
void setDefaultHttpPipeline(std::shared_ptr<HttpPipeline> pipeline);

}  // namespace unicxx::network
