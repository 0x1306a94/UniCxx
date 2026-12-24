#include "unicxx/biz_network/token_interceptor.h"

#include "unicxx/logger/logger.h"

#include <yyjson.h>

#include <algorithm>
#include <utility>

namespace unicxx::biz_network {

namespace {

std::optional<std::string> parseUuidToken(const std::string &body) {
    yyjson_doc *document = yyjson_read(body.data(), body.size(), 0);
    if (!document) {
        return std::nullopt;
    }

    std::optional<std::string> token;
    yyjson_val *root = yyjson_doc_get_root(document);
    if (yyjson_is_obj(root)) {
        yyjson_val *uuidValue = yyjson_obj_get(root, "uuid");
        if (yyjson_is_str(uuidValue)) {
            const char *text = yyjson_get_str(uuidValue);
            const size_t length = yyjson_get_len(uuidValue);
            if (text && length > 0) {
                token.emplace(text, length);
            }
        }
    }

    yyjson_doc_free(document);
    return token;
}

network::HttpResponse makeTokenFailureResponse(const network::HttpResponse &tokenResponse,
                                               const std::string &reason) {
    network::HttpResponse failure;
    failure.statusCode = tokenResponse.statusCode;
    failure.transportError = "Token fetch failed: " + reason;
    return failure;
}

network::HttpResponse makeCancelledResponse() {
    network::HttpResponse response;
    response.transportError = "Request cancelled";
    return response;
}

}  // namespace

TokenInterceptor::TokenInterceptor(std::shared_ptr<network::IHttpEngine> engine,
                                   std::string tokenUrl,
                                   std::shared_ptr<logger::ILogger> logger)
    : engine_(std::move(engine))
    , tokenUrl_(std::move(tokenUrl))
    , logger_(std::move(logger)) {
}

void TokenInterceptor::clearCachedToken() {
    std::lock_guard<std::mutex> lock(mutex_);
    cachedToken_.reset();
}

std::optional<std::string> TokenInterceptor::cachedToken() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return cachedToken_;
}

void TokenInterceptor::intercept(network::HttpRequest request,
                                 Next next,
                                 network::HttpCallback callback,
                                 std::shared_ptr<network::CancelToken> cancelToken) {
    if (cancelToken && cancelToken->isCancelled()) {
        if (callback) {
            callback(makeCancelledResponse());
        }
        return;
    }

    std::optional<std::string> token;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        token = cachedToken_;
    }

    if (token.has_value()) {
        sendWithToken(std::move(request), *token, std::move(next), std::move(callback),
                      std::move(cancelToken), /*allowRefresh=*/true);
        return;
    }

    enqueueAndFetchToken(std::move(request), std::move(next), std::move(callback),
                         std::move(cancelToken), /*allowRefresh=*/true);
}

void TokenInterceptor::sendWithToken(network::HttpRequest request,
                                     const std::string &token,
                                     Next next,
                                     network::HttpCallback callback,
                                     std::shared_ptr<network::CancelToken> cancelToken,
                                     bool allowRefresh) {
    if (cancelToken && cancelToken->isCancelled()) {
        if (callback) {
            callback(makeCancelledResponse());
        }
        return;
    }

    network::HttpRequest originalRequest = request;
    request.headers["Authorization"] = "Bearer " + token;

    if (!allowRefresh) {
        next(std::move(request), std::move(callback));
        return;
    }

    auto weakSelf = weak_from_this();
    next(std::move(request),
         [weakSelf, originalRequest = std::move(originalRequest), usedToken = token, next,
          callback = std::move(callback),
          cancelToken = std::move(cancelToken)](network::HttpResponse response) mutable {
             if (response.statusCode != 401 || (cancelToken && cancelToken->isCancelled())) {
                 if (callback) {
                     callback(std::move(response));
                 }
                 return;
             }

             auto self = weakSelf.lock();
             if (!self) {
                 if (callback) {
                     callback(std::move(response));
                 }
                 return;
             }

             std::optional<std::string> refreshedToken;
             {
                 std::lock_guard<std::mutex> lock(self->mutex_);
                 if (self->cachedToken_.has_value()) {
                     if (*self->cachedToken_ == usedToken) {
                         self->cachedToken_.reset();
                     } else {
                         refreshedToken = self->cachedToken_;
                     }
                 }
             }

             if (refreshedToken.has_value()) {
                 self->sendWithToken(std::move(originalRequest), *refreshedToken, std::move(next),
                                     std::move(callback), std::move(cancelToken),
                                     /*allowRefresh=*/false);
                 return;
             }

             self->enqueueAndFetchToken(std::move(originalRequest), std::move(next),
                                        std::move(callback), std::move(cancelToken),
                                        /*allowRefresh=*/false);
         });
}

void TokenInterceptor::enqueueAndFetchToken(network::HttpRequest request,
                                            Next next,
                                            network::HttpCallback callback,
                                            std::shared_ptr<network::CancelToken> cancelToken,
                                            bool allowRefresh) {
    if (!engine_) {
        if (callback) {
            network::HttpResponse failure;
            failure.transportError = "Token fetch failed: HttpEngine is not configured";
            callback(std::move(failure));
        }
        return;
    }

    uint64_t pendingId = 0;
    bool shouldStartFetch = false;
    std::optional<std::string> alreadyCachedToken;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (cachedToken_.has_value()) {
            alreadyCachedToken = cachedToken_;
        } else {
            pendingId = nextPendingId_++;
            pendingRequests_.push_back(PendingRequest{
                pendingId,
                std::move(request),
                std::move(next),
                std::move(callback),
                cancelToken,
                allowRefresh,
            });
            if (!fetchingToken_) {
                fetchingToken_ = true;
                shouldStartFetch = true;
            }
        }
    }

    if (alreadyCachedToken.has_value()) {
        sendWithToken(std::move(request), *alreadyCachedToken, std::move(next),
                      std::move(callback), std::move(cancelToken), allowRefresh);
        return;
    }

    if (cancelToken) {
        auto weakSelf = weak_from_this();
        cancelToken->setCancelHandler([weakSelf, pendingId]() {
            if (auto self = weakSelf.lock()) {
                self->cancelPendingRequest(pendingId);
            }
        });
    }

    if (!shouldStartFetch) {
        return;
    }

    // If the sole pending request was already cancelled before fetch started, skip network call.
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (pendingRequests_.empty()) {
            fetchingToken_ = false;
            return;
        }
    }

    if (logger_) {
        logger_->log(logger::LogLevel::Debug, "TokenInterceptor",
                     "Fetching token from " + tokenUrl_);
    }

    network::HttpRequest tokenRequest;
    tokenRequest.method = "GET";
    tokenRequest.url = tokenUrl_;
    tokenRequest.headers["Accept"] = "application/json";

    auto weakSelf = weak_from_this();
    engine_->send(tokenRequest, [weakSelf](network::HttpResponse tokenResponse) {
        if (auto self = weakSelf.lock()) {
            self->handleTokenResponse(std::move(tokenResponse));
        }
    });
}

void TokenInterceptor::handleTokenResponse(network::HttpResponse tokenResponse) {
    std::optional<std::string> newToken;
    network::HttpResponse failureResponse;

    if (!tokenResponse.isTransportOk()) {
        failureResponse = makeTokenFailureResponse(tokenResponse, tokenResponse.transportError);
    } else if (!tokenResponse.isHttpSuccess()) {
        failureResponse = makeTokenFailureResponse(
            tokenResponse, "HTTP " + std::to_string(tokenResponse.statusCode));
    } else {
        newToken = parseUuidToken(tokenResponse.body);
        if (!newToken.has_value()) {
            failureResponse = makeTokenFailureResponse(tokenResponse, "missing uuid field");
        }
    }

    std::vector<PendingRequest> pending;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        fetchingToken_ = false;
        if (newToken.has_value()) {
            cachedToken_ = *newToken;
        }
        pending = std::move(pendingRequests_);
        pendingRequests_.clear();
    }

    if (logger_) {
        if (newToken.has_value()) {
            logger_->log(logger::LogLevel::Debug, "TokenInterceptor", "Token acquired");
        } else {
            logger_->log(logger::LogLevel::Error, "TokenInterceptor",
                         failureResponse.transportError);
        }
    }

    for (auto &item : pending) {
        if (item.cancelToken) {
            item.cancelToken->clearCancelHandler();
            if (item.cancelToken->isCancelled()) {
                if (item.callback) {
                    item.callback(makeCancelledResponse());
                }
                continue;
            }
        }

        if (newToken.has_value()) {
            sendWithToken(std::move(item.request), *newToken, std::move(item.next),
                          std::move(item.callback), std::move(item.cancelToken), item.allowRefresh);
        } else if (item.callback) {
            item.callback(failureResponse);
        }
    }
}

void TokenInterceptor::cancelPendingRequest(uint64_t pendingId) {
    network::HttpCallback callbackToInvoke;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = std::find_if(pendingRequests_.begin(), pendingRequests_.end(),
                               [pendingId](const PendingRequest &item) {
                                   return item.pendingId == pendingId;
                               });
        if (it == pendingRequests_.end()) {
            return;
        }
        callbackToInvoke = std::move(it->callback);
        pendingRequests_.erase(it);
    }

    if (callbackToInvoke) {
        callbackToInvoke(makeCancelledResponse());
    }
}

}  // namespace unicxx::biz_network
