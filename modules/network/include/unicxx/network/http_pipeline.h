#pragma once

#include "unicxx/network/http_engine.h"
#include "unicxx/runtime/task.h"

#include <functional>
#include <memory>
#include <mutex>
#include <vector>

namespace unicxx {
class SerialQueue;
}

namespace unicxx::logger {
class ILogger;
}

namespace unicxx::network {

class IHttpInterceptor {
  public:
    using NextFn = std::function<RequestId(HttpRequest, HttpCallback)>;

    virtual ~IHttpInterceptor() = default;
    virtual RequestId intercept(HttpRequest request, NextFn next, HttpCallback callback) = 0;
};

// Executes registered IHttpInterceptor instances in order before delegating to IHttpEngine.
class HttpPipeline : public std::enable_shared_from_this<HttpPipeline> {
  public:
    explicit HttpPipeline(std::shared_ptr<IHttpEngine> engine,
                          std::shared_ptr<logger::ILogger> logSink = nullptr);

    void addInterceptor(std::shared_ptr<IHttpInterceptor> interceptor);

    RequestId send(HttpRequest request, HttpCallback callback);
    Task<HttpResponse> sendAsync(HttpRequest request,
                                 std::shared_ptr<SerialQueue> resumeQueue = nullptr,
                                 RequestId *outRequestId = nullptr);
    void cancel(RequestId requestId);

  private:
    RequestId proceed(size_t index, HttpRequest request, HttpCallback callback);

    std::shared_ptr<IHttpEngine> engine_;
    std::shared_ptr<logger::ILogger> logger_;
    mutable std::mutex interceptorsMutex_;
    std::vector<std::shared_ptr<IHttpInterceptor>> interceptors_;
};

std::shared_ptr<HttpPipeline> defaultHttpPipeline();
void setDefaultHttpPipeline(std::shared_ptr<HttpPipeline> pipeline);

}  // namespace unicxx::network
