#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>

namespace unicxx::network {

using RequestId = uint64_t;
constexpr RequestId kInvalidRequestId = 0;

struct HttpRequest {
    std::string method = "GET";
    std::string url;
    std::unordered_map<std::string, std::string> headers;
    std::string body;
    int32_t timeoutMs = 15000;
};

struct HttpResponse {
    int32_t statusCode = 0;
    std::unordered_map<std::string, std::string> headers;
    std::string body;
    std::string transportError;

    bool isTransportOk() const {
        return transportError.empty();
    }
    bool isHttpSuccess() const {
        return isTransportOk() && statusCode >= 200 && statusCode < 300;
    }
};

using HttpCallback = std::function<void(HttpResponse)>;

class IHttpEngine {
  public:
    virtual ~IHttpEngine() = default;
    virtual RequestId send(const HttpRequest &request, HttpCallback callback) = 0;
    virtual void cancel(RequestId requestId) = 0;
};

std::shared_ptr<IHttpEngine> createPlatformHttpEngine();

std::shared_ptr<IHttpEngine> defaultHttpEngine();
void setDefaultHttpEngine(std::shared_ptr<IHttpEngine> engine);

}  // namespace unicxx::network
