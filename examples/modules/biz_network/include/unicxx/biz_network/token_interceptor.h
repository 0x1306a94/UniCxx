#pragma once

#include "unicxx/network/http_pipeline.h"

#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace unicxx::logger {
class ILogger;
}

namespace unicxx::biz_network {

constexpr const char *kDefaultTokenUrl = "https://httpbin.org/uuid";

// Fetches and caches a bearer token using the shared IHttpEngine without re-entering
// the HttpPipeline interceptor chain. Concurrent callers share a single token request,
// and 401 responses trigger a single token refresh and request replay.
class TokenInterceptor final : public network::IHttpInterceptor,
                               public std::enable_shared_from_this<TokenInterceptor> {
  public:
    explicit TokenInterceptor(std::shared_ptr<network::IHttpEngine> engine,
                              std::string tokenUrl = kDefaultTokenUrl,
                              std::shared_ptr<logger::ILogger> logger = nullptr);

    void intercept(network::HttpRequest request,
                   Next next,
                   network::HttpCallback callback,
                   std::shared_ptr<network::CancelToken> cancelToken) override;

    void clearCachedToken();
    std::optional<std::string> cachedToken() const;

  private:
    struct PendingRequest {
        uint64_t pendingId = 0;
        network::HttpRequest request;
        Next next;
        network::HttpCallback callback;
        std::shared_ptr<network::CancelToken> cancelToken;
        bool allowRefresh = true;
    };

    void sendWithToken(network::HttpRequest request,
                       const std::string &token,
                       Next next,
                       network::HttpCallback callback,
                       std::shared_ptr<network::CancelToken> cancelToken,
                       bool allowRefresh);

    void enqueueAndFetchToken(network::HttpRequest request,
                              Next next,
                              network::HttpCallback callback,
                              std::shared_ptr<network::CancelToken> cancelToken,
                              bool allowRefresh);

    void handleTokenResponse(network::HttpResponse tokenResponse);
    void cancelPendingRequest(uint64_t pendingId);

    std::shared_ptr<network::IHttpEngine> engine_;
    std::string tokenUrl_;
    std::shared_ptr<logger::ILogger> logger_;

    mutable std::mutex mutex_;
    std::optional<std::string> cachedToken_;
    bool fetchingToken_ = false;
    uint64_t nextPendingId_ = 1;
    std::vector<PendingRequest> pendingRequests_;
};

}  // namespace unicxx::biz_network
