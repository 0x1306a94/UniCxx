#include "unicxx/network/http_engine.h"

#include <RemoteCommunicationKit/rcp.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

namespace unicxx::network {
namespace {

class HarmonyHttpEngine final : public IHttpEngine,
                                public std::enable_shared_from_this<HarmonyHttpEngine> {
  public:
    HarmonyHttpEngine() {
        uint32_t errCode = 0;
        session_ = HMS_Rcp_CreateSession(nullptr, &errCode);
    }

    ~HarmonyHttpEngine() override {
        if (session_) {
            HMS_Rcp_CancelSession(session_);
            HMS_Rcp_CloseSession(&session_);
        }
    }

    RequestId send(const HttpRequest &request, HttpCallback callback) override {
        if (!session_) {
            if (callback) {
                HttpResponse resp;
                resp.transportError = "RCP session initialization failed";
                callback(std::move(resp));
            }
            return kInvalidRequestId;
        }

        Rcp_Request *rcpReq = HMS_Rcp_CreateRequest(request.url.c_str());
        if (!rcpReq) {
            if (callback) {
                HttpResponse resp;
                resp.transportError = "HMS_Rcp_CreateRequest failed";
                callback(std::move(resp));
            }
            return kInvalidRequestId;
        }

        auto pending = std::make_shared<PendingRequest>();
        pending->id = nextId_.fetch_add(1, std::memory_order_relaxed);
        pending->engine = weak_from_this();
        pending->callback = std::move(callback);
        pending->method = request.method.empty() ? RCP_METHOD_GET : request.method;
        pending->body = request.body;
        pending->rcpReq = rcpReq;

        rcpReq->method = pending->method.c_str();

        if (!request.headers.empty()) {
            pending->headers = HMS_Rcp_CreateHeaders();
            if (pending->headers) {
                for (const auto &[key, value] : request.headers) {
                    HMS_Rcp_SetHeaderValue(pending->headers, key.c_str(), value.c_str());
                }
                rcpReq->headers = pending->headers;
            }
        }

        if (!pending->body.empty()) {
            pending->content.type = RCP_CONTENT_TYPE_STRING;
            pending->content.data.contentStr.buffer = pending->body.data();
            pending->content.data.contentStr.length = static_cast<uint32_t>(pending->body.size());
            rcpReq->content = &pending->content;
        }

        if (request.timeoutMs > 0) {
            pending->config.transferConfiguration.autoRedirect = true;
            const uint32_t timeout = static_cast<uint32_t>(request.timeoutMs);
            pending->config.transferConfiguration.timeout.connectMs = timeout;
            pending->config.transferConfiguration.timeout.transferMs = timeout;
            rcpReq->configuration = &pending->config;
        }

        {
            std::lock_guard<std::mutex> lock(mutex_);
            inFlight_[pending->id] = pending;
        }

        auto *ctxHolder = new std::shared_ptr<PendingRequest>(pending);
        Rcp_ResponseCallbackObject cbObj{};
        cbObj.callback = &HarmonyHttpEngine::onResponse;
        cbObj.usrCtx = ctxHolder;

        const uint32_t rc = HMS_Rcp_Fetch(session_, rcpReq, &cbObj);
        if (rc != 0) {
            {
                std::lock_guard<std::mutex> lock(mutex_);
                inFlight_.erase(pending->id);
            }
            HttpCallback failedCallback = std::move(pending->callback);
            delete ctxHolder;
            if (failedCallback) {
                HttpResponse resp;
                resp.transportError = "HMS_Rcp_Fetch failed with code " + std::to_string(rc);
                failedCallback(std::move(resp));
            }
            return kInvalidRequestId;
        }

        return pending->id;
    }

    void cancel(RequestId requestId) override {
        std::shared_ptr<PendingRequest> pending;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            auto it = inFlight_.find(requestId);
            if (it != inFlight_.end()) {
                pending = it->second;
            }
        }
        if (pending && session_ && pending->rcpReq) {
            HMS_Rcp_CancelRequest(session_, pending->rcpReq);
        }
    }

  private:
    struct PendingRequest {
        RequestId id = kInvalidRequestId;
        std::weak_ptr<HarmonyHttpEngine> engine;
        HttpCallback callback;
        std::string method;
        std::string body;
        Rcp_RequestContent content{};
        Rcp_Configuration config{};
        Rcp_Headers *headers = nullptr;
        Rcp_Request *rcpReq = nullptr;

        ~PendingRequest() {
            if (rcpReq) {
                rcpReq->headers = nullptr;
                rcpReq->content = nullptr;
                rcpReq->configuration = nullptr;
                HMS_Rcp_DestroyRequest(rcpReq);
                rcpReq = nullptr;
            }
            if (headers) {
                HMS_Rcp_DestroyHeaders(headers);
                headers = nullptr;
            }
        }
    };

    static void onResponse(void *usrCtx, Rcp_Response *response, uint32_t errCode) {
        std::unique_ptr<std::shared_ptr<PendingRequest>> holder(static_cast<std::shared_ptr<PendingRequest> *>(usrCtx));
        if (!holder || !(*holder)) {
            if (response && response->destroyResponse) {
                response->destroyResponse(response);
            }
            return;
        }

        std::shared_ptr<PendingRequest> pending = *holder;
        if (auto self = pending->engine.lock()) {
            std::lock_guard<std::mutex> lock(self->mutex_);
            self->inFlight_.erase(pending->id);
        }

        HttpResponse result;
        if (errCode != 0) {
            result.transportError = "RCP error code " + std::to_string(errCode);
        } else if (response) {
            result.statusCode = static_cast<int32_t>(response->statusCode);
            if (response->body.buffer && response->body.length > 0) {
                result.body.assign(response->body.buffer, response->body.length);
            }
            if (response->headers) {
                Rcp_HeaderEntry *entries = HMS_Rcp_GetHeaderEntries(response->headers);
                for (Rcp_HeaderEntry *entry = entries; entry != nullptr; entry = entry->next) {
                    if (entry->key && entry->value && entry->value->value) {
                        result.headers[entry->key] = entry->value->value;
                    }
                }
                if (entries) {
                    HMS_Rcp_DestroyHeaderEntries(entries);
                }
            }
        } else {
            result.transportError = "Empty RCP response";
        }

        if (response && response->destroyResponse) {
            response->destroyResponse(response);
        }

        HttpCallback cb = std::move(pending->callback);
        // Release RCP request resources before invoking user callback.
        pending.reset();
        holder.reset();

        if (cb) {
            cb(std::move(result));
        }
    }

    Rcp_Session *session_ = nullptr;
    std::atomic<RequestId> nextId_{1};
    std::mutex mutex_;
    std::unordered_map<RequestId, std::shared_ptr<PendingRequest>> inFlight_;
};

}  // namespace

std::shared_ptr<IHttpEngine> createPlatformHttpEngine() {
    return std::make_shared<HarmonyHttpEngine>();
}

}  // namespace unicxx::network
