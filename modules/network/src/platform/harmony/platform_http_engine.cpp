#include "unicxx/network/http_engine.h"

#include "unicxx/platform/harmony/harmony_napi_helper.h"
#include "unicxx/runtime/serial_queue.h"

#include <RemoteCommunicationKit/rcp.h>
#include <napi/native_api.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

namespace unicxx::network {
namespace {

struct CustomPending {
    std::mutex mutex;
    HttpCallback callback;
    napi_ref jsCallRef = nullptr;  // Only accessed on the ArkTS main thread.
    std::atomic<bool> cancelled{false};
    std::atomic<bool> completed{false};
};

class ArkTsHttpClientProxy : public std::enable_shared_from_this<ArkTsHttpClientProxy> {
  public:
    ArkTsHttpClientProxy(napi_env env, napi_value jsClient) {
        if (napi_create_reference(env, jsClient, 1, &clientRef_) != napi_ok) {
            clientRef_ = nullptr;
            return;
        }
        napi_value resourceName = nullptr;
        if (napi_create_string_utf8(env, "UniCxxHttpClient", NAPI_AUTO_LENGTH, &resourceName) !=
            napi_ok) {
            napi_delete_reference(env, clientRef_);
            clientRef_ = nullptr;
            return;
        }
        if (napi_create_threadsafe_function(env, nullptr, nullptr, resourceName, 0, 1, nullptr,
                                            nullptr, nullptr, &onCallJs, &tsfn_) != napi_ok) {
            napi_delete_reference(env, clientRef_);
            clientRef_ = nullptr;
            tsfn_ = nullptr;
        }
    }

    bool valid() const {
        return clientRef_ != nullptr && tsfn_ != nullptr;
    }

    // Must be called on the ArkTS main thread when replacing or clearing the client.
    void closeOnJsThread(napi_env env) {
        closed_.store(true, std::memory_order_release);
        if (clientRef_ != nullptr) {
            napi_delete_reference(env, clientRef_);
            clientRef_ = nullptr;
        }
        if (tsfn_ != nullptr) {
            napi_release_threadsafe_function(tsfn_, napi_tsfn_release);
            tsfn_ = nullptr;
        }
    }

    bool dispatchSend(HttpRequest request, std::shared_ptr<CustomPending> pending) {
        if (closed_.load(std::memory_order_acquire) || tsfn_ == nullptr) {
            return false;
        }
        auto *op = new DispatchOp();
        op->kind = DispatchOp::Kind::Send;
        op->proxy = shared_from_this();
        op->request = std::move(request);
        op->pending = std::move(pending);
        if (napi_call_threadsafe_function(tsfn_, op, napi_tsfn_nonblocking) != napi_ok) {
            delete op;
            return false;
        }
        return true;
    }

    void dispatchCancel(std::shared_ptr<CustomPending> pending) {
        if (closed_.load(std::memory_order_acquire) || tsfn_ == nullptr) {
            return;
        }
        auto *op = new DispatchOp();
        op->kind = DispatchOp::Kind::Cancel;
        op->proxy = shared_from_this();
        op->pending = std::move(pending);
        if (napi_call_threadsafe_function(tsfn_, op, napi_tsfn_nonblocking) != napi_ok) {
            delete op;
        }
    }

  private:
    struct DispatchOp {
        enum class Kind { Send, Cancel };
        Kind kind = Kind::Send;
        std::shared_ptr<ArkTsHttpClientProxy> proxy;
        HttpRequest request;
        std::shared_ptr<CustomPending> pending;
    };

    static void completePending(const std::shared_ptr<CustomPending> &pending,
                                HttpResponse response) {
        if (!pending || pending->completed.exchange(true, std::memory_order_acq_rel)) {
            return;
        }
        HttpCallback cb;
        {
            std::lock_guard<std::mutex> lock(pending->mutex);
            cb = std::move(pending->callback);
        }
        if (cb) {
            cb(std::move(response));
        }
    }

    static void releaseJsCallRef(napi_env env, const std::shared_ptr<CustomPending> &pending) {
        if (env != nullptr && pending && pending->jsCallRef != nullptr) {
            napi_delete_reference(env, pending->jsCallRef);
            pending->jsCallRef = nullptr;
        }
    }

    static void invokeJsCallCancel(napi_env env, napi_value jsCall) {
        if (env == nullptr || jsCall == nullptr) {
            return;
        }
        napi_valuetype type = napi_undefined;
        if (napi_typeof(env, jsCall, &type) != napi_ok || type != napi_object) {
            return;
        }
        napi_value cancelFn = nullptr;
        if (napi_get_named_property(env, jsCall, "cancel", &cancelFn) != napi_ok) {
            return;
        }
        napi_valuetype fnType = napi_undefined;
        if (napi_typeof(env, cancelFn, &fnType) == napi_ok && fnType == napi_function) {
            napi_value ignored = nullptr;
            napi_call_function(env, jsCall, cancelFn, 0, nullptr, &ignored);
            bool hasException = false;
            if (napi_is_exception_pending(env, &hasException) == napi_ok && hasException) {
                napi_value err = nullptr;
                napi_get_and_clear_last_exception(env, &err);
            }
        }
    }

    static void finalizePendingHolder(napi_env env, void *data, void * /*hint*/) {
        auto *holder = static_cast<std::shared_ptr<CustomPending> *>(data);
        if (holder != nullptr) {
            if (*holder) {
                releaseJsCallRef(env, *holder);
            }
            delete holder;
        }
    }

    static napi_value jsResponseCallback(napi_env env, napi_callback_info info) {
        size_t argc = 1;
        napi_value argv[1] = {nullptr};
        void *rawData = nullptr;
        napi_get_cb_info(env, info, &argc, argv, nullptr, &rawData);

        auto *holder = static_cast<std::shared_ptr<CustomPending> *>(rawData);
        if (holder == nullptr || !(*holder)) {
            return nullptr;
        }
        std::shared_ptr<CustomPending> pending = *holder;
        releaseJsCallRef(env, pending);

        HttpResponse result;
        if (argc < 1 || argv[0] == nullptr) {
            result.transportError = "Empty UniCxxHttpResponse";
        } else {
            napi_value jsResp = argv[0];
            napi_valuetype objType = napi_undefined;
            if (napi_typeof(env, jsResp, &objType) != napi_ok || objType != napi_object) {
                result.transportError = "Invalid UniCxxHttpResponse";
            } else {
                napi_value statusVal = nullptr;
                if (napi_get_named_property(env, jsResp, "statusCode", &statusVal) == napi_ok) {
                    result.statusCode = unicxx::bridge::fromNapiInt32(env, statusVal);
                }

                napi_value errVal = nullptr;
                if (napi_get_named_property(env, jsResp, "transportError", &errVal) == napi_ok) {
                    napi_valuetype errType = napi_undefined;
                    if (napi_typeof(env, errVal, &errType) == napi_ok && errType == napi_string) {
                        result.transportError = unicxx::bridge::fromNapiString(env, errVal);
                    }
                }

                napi_value bodyVal = nullptr;
                if (napi_get_named_property(env, jsResp, "body", &bodyVal) == napi_ok) {
                    bool isArrayBuffer = false;
                    if (napi_is_arraybuffer(env, bodyVal, &isArrayBuffer) == napi_ok &&
                        isArrayBuffer) {
                        auto bytes = unicxx::bridge::fromNapiBytes(env, bodyVal);
                        result.body.assign(reinterpret_cast<const char *>(bytes.data()),
                                           bytes.size());
                    } else {
                        napi_valuetype bodyType = napi_undefined;
                        if (napi_typeof(env, bodyVal, &bodyType) == napi_ok &&
                            bodyType == napi_string) {
                            result.body = unicxx::bridge::fromNapiString(env, bodyVal);
                        }
                    }
                }

                napi_value headersVal = nullptr;
                if (napi_get_named_property(env, jsResp, "headers", &headersVal) == napi_ok) {
                    napi_valuetype hType = napi_undefined;
                    if (napi_typeof(env, headersVal, &hType) == napi_ok && hType == napi_object) {
                        napi_value propNames = nullptr;
                        if (napi_get_property_names(env, headersVal, &propNames) == napi_ok) {
                            uint32_t len = 0;
                            napi_get_array_length(env, propNames, &len);
                            for (uint32_t i = 0; i < len; ++i) {
                                napi_value kVal = nullptr;
                                if (napi_get_element(env, propNames, i, &kVal) != napi_ok)
                                    continue;
                                std::string key = unicxx::bridge::fromNapiString(env, kVal);
                                napi_value vVal = nullptr;
                                if (napi_get_property(env, headersVal, kVal, &vVal) == napi_ok) {
                                    result.headers[std::move(key)] =
                                        unicxx::bridge::fromNapiString(env, vVal);
                                }
                            }
                        }
                    }
                }
            }
        }

        completePending(pending, std::move(result));
        return nullptr;
    }

    static void onCallJs(napi_env env, napi_value /*jsCb*/, void * /*context*/, void *data) {
        std::unique_ptr<DispatchOp> op(static_cast<DispatchOp *>(data));
        if (!op || !op->pending) {
            return;
        }
        auto self = op->proxy;
        if (env == nullptr || !self || self->closed_.load(std::memory_order_acquire) ||
            self->clientRef_ == nullptr) {
            if (op->kind == DispatchOp::Kind::Send) {
                HttpResponse resp;
                resp.transportError = "Custom Harmony HttpClient is closed";
                completePending(op->pending, std::move(resp));
            }
            return;
        }

        if (op->kind == DispatchOp::Kind::Cancel) {
            if (op->pending->jsCallRef != nullptr) {
                napi_value jsCall = nullptr;
                if (napi_get_reference_value(env, op->pending->jsCallRef, &jsCall) == napi_ok &&
                    jsCall != nullptr) {
                    invokeJsCallCancel(env, jsCall);
                }
                releaseJsCallRef(env, op->pending);
            }
            return;
        }

        if (op->pending->cancelled.load(std::memory_order_acquire)) {
            return;
        }

        napi_value jsClient = nullptr;
        if (napi_get_reference_value(env, self->clientRef_, &jsClient) != napi_ok ||
            jsClient == nullptr) {
            HttpResponse resp;
            resp.transportError = "Failed to resolve custom Harmony HttpClient";
            completePending(op->pending, std::move(resp));
            return;
        }

        napi_value sendFn = nullptr;
        napi_valuetype fnType = napi_undefined;
        if (napi_get_named_property(env, jsClient, "send", &sendFn) != napi_ok ||
            napi_typeof(env, sendFn, &fnType) != napi_ok || fnType != napi_function) {
            HttpResponse resp;
            resp.transportError = "Custom Harmony HttpClient missing send() method";
            completePending(op->pending, std::move(resp));
            return;
        }

        // Build JS request object
        napi_value jsReq = nullptr;
        napi_create_object(env, &jsReq);
        napi_set_named_property(env, jsReq, "method",
                                unicxx::bridge::toNapi(env, op->request.method));
        napi_set_named_property(env, jsReq, "url", unicxx::bridge::toNapi(env, op->request.url));
        napi_set_named_property(env, jsReq, "timeoutMs",
                                unicxx::bridge::toNapi(env, op->request.timeoutMs));

        napi_value jsHeaders = nullptr;
        napi_create_object(env, &jsHeaders);
        for (const auto &[key, value] : op->request.headers) {
            napi_set_named_property(env, jsHeaders, key.c_str(),
                                    unicxx::bridge::toNapi(env, value));
        }
        napi_set_named_property(env, jsReq, "headers", jsHeaders);

        if (!op->request.body.empty()) {
            std::vector<uint8_t> bytes(op->request.body.begin(), op->request.body.end());
            napi_set_named_property(env, jsReq, "body", unicxx::bridge::toNapi(env, bytes));
        }

        auto *cbHolder = new std::shared_ptr<CustomPending>(op->pending);
        napi_value jsCb = nullptr;
        if (napi_create_function(env, "onHttpResponse", NAPI_AUTO_LENGTH, &jsResponseCallback,
                                 cbHolder, &jsCb) != napi_ok) {
            delete cbHolder;
            HttpResponse resp;
            resp.transportError = "Failed to create N-API HTTP callback";
            completePending(op->pending, std::move(resp));
            return;
        }
        napi_add_finalizer(env, jsCb, cbHolder, &finalizePendingHolder, nullptr, nullptr);

        napi_value argv[2] = {jsReq, jsCb};
        napi_value jsCall = nullptr;
        const napi_status rc = napi_call_function(env, jsClient, sendFn, 2, argv, &jsCall);
        bool hasException = false;
        if (napi_is_exception_pending(env, &hasException) == napi_ok && hasException) {
            napi_value err = nullptr;
            napi_get_and_clear_last_exception(env, &err);
            HttpResponse resp;
            resp.transportError = "Custom Harmony HttpClient.send threw an exception";
            completePending(op->pending, std::move(resp));
            return;
        }
        if (rc != napi_ok) {
            HttpResponse resp;
            resp.transportError = "Custom Harmony HttpClient.send failed";
            completePending(op->pending, std::move(resp));
            return;
        }

        if (jsCall != nullptr) {
            napi_valuetype callType = napi_undefined;
            if (napi_typeof(env, jsCall, &callType) == napi_ok && callType == napi_object) {
                if (op->pending->cancelled.load(std::memory_order_acquire)) {
                    invokeJsCallCancel(env, jsCall);
                } else if (!op->pending->completed.load(std::memory_order_acquire)) {
                    napi_create_reference(env, jsCall, 1, &op->pending->jsCallRef);
                }
            }
        }
    }

    napi_ref clientRef_ = nullptr;
    napi_threadsafe_function tsfn_ = nullptr;
    std::atomic<bool> closed_{false};
};

std::mutex &customClientMutex() {
    static std::mutex mutex;
    return mutex;
}

std::shared_ptr<ArkTsHttpClientProxy> &customClientSlot() {
    static std::shared_ptr<ArkTsHttpClientProxy> slot;
    return slot;
}

std::shared_ptr<ArkTsHttpClientProxy> currentCustomClient() {
    std::lock_guard<std::mutex> lock(customClientMutex());
    return customClientSlot();
}

napi_value napiSetHttpClient(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value argv[1] = {nullptr};
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    std::shared_ptr<ArkTsHttpClientProxy> nextClient;
    if (argc >= 1 && argv[0] != nullptr) {
        napi_valuetype type = napi_undefined;
        if (napi_typeof(env, argv[0], &type) == napi_ok && type == napi_object) {
            auto proxy = std::make_shared<ArkTsHttpClientProxy>(env, argv[0]);
            if (proxy->valid()) {
                nextClient = std::move(proxy);
            }
        }
    }

    std::shared_ptr<ArkTsHttpClientProxy> prevClient;
    {
        std::lock_guard<std::mutex> lock(customClientMutex());
        prevClient = std::move(customClientSlot());
        customClientSlot() = std::move(nextClient);
    }
    if (prevClient) {
        prevClient->closeOnJsThread(env);
    }
    return nullptr;
}

void initHarmonyHttpNapi(napi_env env, napi_value exports) {
    napi_value fn = nullptr;
    if (napi_create_function(env, "setHttpClient", NAPI_AUTO_LENGTH, &napiSetHttpClient, nullptr,
                             &fn) == napi_ok &&
        fn != nullptr) {
        napi_set_named_property(env, exports, "setHttpClient", fn);
    }
}

__attribute__((constructor, used)) void registerHarmonyHttpNapiHook() {
    unicxx::bridge::NapiRuntime::addInitHook(&initHarmonyHttpNapi);
}

class HarmonyHttpEngine final : public IHttpEngine,
                                public std::enable_shared_from_this<HarmonyHttpEngine> {
  public:
    ~HarmonyHttpEngine() override {
        Rcp_Session *sessionToClose = nullptr;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            sessionToClose = session_;
            session_ = nullptr;
            inFlight_.clear();
            customInFlight_.clear();
        }
        if (sessionToClose) {
            HMS_Rcp_CancelSession(sessionToClose);
            HMS_Rcp_CloseSession(&sessionToClose);
        }
    }

    RequestId send(const HttpRequest &request, HttpCallback callback) override {
        if (auto custom = currentCustomClient()) {
            return sendWithCustomClient(std::move(custom), request, std::move(callback));
        }
        return sendWithRcp(request, std::move(callback));
    }

    void cancel(RequestId requestId) override {
        if (requestId == kInvalidRequestId) {
            return;
        }
        std::shared_ptr<PendingRequest> rcpPending;
        Rcp_Session *session = nullptr;
        std::pair<std::shared_ptr<ArkTsHttpClientProxy>, std::shared_ptr<CustomPending>>
            customEntry;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (auto it = inFlight_.find(requestId); it != inFlight_.end()) {
                rcpPending = it->second;
                session = session_;
            }
            if (auto it = customInFlight_.find(requestId); it != customInFlight_.end()) {
                customEntry = std::move(it->second);
                customInFlight_.erase(it);
            }
        }
        if (rcpPending && session && rcpPending->rcpReq) {
            HMS_Rcp_CancelRequest(session, rcpPending->rcpReq);
        }
        if (customEntry.second) {
            customEntry.second->cancelled.store(true, std::memory_order_release);
            if (customEntry.first) {
                customEntry.first->dispatchCancel(customEntry.second);
            }
            if (!customEntry.second->completed.exchange(true, std::memory_order_acq_rel)) {
                HttpCallback cb;
                {
                    std::lock_guard<std::mutex> lock(customEntry.second->mutex);
                    cb = std::move(customEntry.second->callback);
                }
                if (cb) {
                    ThreadPool::shared()->submit([fn = std::move(cb)]() mutable {
                        HttpResponse resp;
                        resp.transportError = "Request cancelled";
                        fn(std::move(resp));
                    });
                }
            }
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

    Rcp_Session *ensureRcpSession() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!session_) {
            uint32_t errCode = 0;
            session_ = HMS_Rcp_CreateSession(nullptr, &errCode);
        }
        return session_;
    }

    RequestId sendWithCustomClient(std::shared_ptr<ArkTsHttpClientProxy> custom,
                                   const HttpRequest &request,
                                   HttpCallback callback) {
        const RequestId reqId = nextId_.fetch_add(1, std::memory_order_relaxed);
        auto pending = std::make_shared<CustomPending>();
        std::weak_ptr<HarmonyHttpEngine> weakSelf = weak_from_this();
        pending->callback = [weakSelf, reqId, cb = std::move(callback)](HttpResponse resp) mutable {
            if (auto self = weakSelf.lock()) {
                std::lock_guard<std::mutex> lock(self->mutex_);
                self->customInFlight_.erase(reqId);
            }
            if (cb) {
                cb(std::move(resp));
            }
        };

        {
            std::lock_guard<std::mutex> lock(mutex_);
            customInFlight_[reqId] = {custom, pending};
        }

        if (!custom->dispatchSend(request, pending)) {
            {
                std::lock_guard<std::mutex> lock(mutex_);
                customInFlight_.erase(reqId);
            }
            if (!pending->completed.exchange(true, std::memory_order_acq_rel)) {
                HttpCallback cb;
                {
                    std::lock_guard<std::mutex> lock(pending->mutex);
                    cb = std::move(pending->callback);
                }
                if (cb) {
                    HttpResponse resp;
                    resp.transportError = "Failed to dispatch to custom Harmony HttpClient";
                    cb(std::move(resp));
                }
            }
            return kInvalidRequestId;
        }
        return reqId;
    }

    RequestId sendWithRcp(const HttpRequest &request, HttpCallback callback) {
        Rcp_Session *session = ensureRcpSession();
        if (!session) {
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

        const uint32_t rc = HMS_Rcp_Fetch(session, rcpReq, &cbObj);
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

    static void onResponse(void *usrCtx, Rcp_Response *response, uint32_t errCode) {
        std::unique_ptr<std::shared_ptr<PendingRequest>> holder(
            static_cast<std::shared_ptr<PendingRequest> *>(usrCtx));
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
    std::unordered_map<
        RequestId,
        std::pair<std::shared_ptr<ArkTsHttpClientProxy>, std::shared_ptr<CustomPending>>>
        customInFlight_;
};

}  // namespace

std::shared_ptr<IHttpEngine> createPlatformHttpEngine() {
    return std::make_shared<HarmonyHttpEngine>();
}

}  // namespace unicxx::network
