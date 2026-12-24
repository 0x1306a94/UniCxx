#include "unicxx/network/http_engine.h"

#include "unicxx/platform/android/android_jni_helper.h"
#include "unicxx/runtime/serial_queue.h"

#include <jni.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

namespace unicxx::network {
namespace {

struct AndroidHttpJniCache {
    jclass bridgeCls = nullptr;
    jclass stringCls = nullptr;
    jmethodID sendMid = nullptr;
    jmethodID cancelMid = nullptr;
    bool ready = false;
};

AndroidHttpJniCache gHttpJni;

std::mutex &pendingMutex() {
    static std::mutex mutex;
    return mutex;
}

std::unordered_map<RequestId, HttpCallback> &pendingCallbacks() {
    static std::unordered_map<RequestId, HttpCallback> callbacks;
    return callbacks;
}

void nativeOnResponse(JNIEnv *env,
                      jclass /*clazz*/,
                      jlong requestId,
                      jint statusCode,
                      jobjectArray headerKeys,
                      jobjectArray headerValues,
                      jbyteArray body,
                      jstring transportError) {
    HttpCallback callback;
    {
        std::lock_guard<std::mutex> lock(pendingMutex());
        auto &map = pendingCallbacks();
        auto it = map.find(static_cast<RequestId>(requestId));
        if (it == map.end()) {
            return;
        }
        callback = std::move(it->second);
        map.erase(it);
    }

    HttpResponse response;
    response.statusCode = static_cast<int32_t>(statusCode);
    if (transportError != nullptr) {
        response.transportError = unicxx::bridge::fromJString(env, transportError);
    }
    if (body != nullptr) {
        auto bytes = unicxx::bridge::fromJByteArray(env, body);
        response.body.assign(reinterpret_cast<const char *>(bytes.data()), bytes.size());
    }
    if (headerKeys != nullptr && headerValues != nullptr) {
        const jsize keyCount = env->GetArrayLength(headerKeys);
        const jsize valCount = env->GetArrayLength(headerValues);
        const jsize count = keyCount < valCount ? keyCount : valCount;
        for (jsize i = 0; i < count; ++i) {
            auto jKey = static_cast<jstring>(env->GetObjectArrayElement(headerKeys, i));
            auto jVal = static_cast<jstring>(env->GetObjectArrayElement(headerValues, i));
            if (jKey != nullptr && jVal != nullptr) {
                response.headers[unicxx::bridge::fromJString(env, jKey)] =
                    unicxx::bridge::fromJString(env, jVal);
            }
            if (jKey != nullptr)
                env->DeleteLocalRef(jKey);
            if (jVal != nullptr)
                env->DeleteLocalRef(jVal);
        }
    }

    if (callback) {
        callback(std::move(response));
    }
}

void initAndroidHttpBridge(JNIEnv *env) {
    if (env == nullptr || gHttpJni.ready) {
        return;
    }
    jclass bridgeCls = unicxx::bridge::findGlobalClass(env, "io/libunicxx/AndroidHttpBridge");
    if (bridgeCls == nullptr) {
        return;
    }
    jclass stringCls = unicxx::bridge::findGlobalClass(env, "java/lang/String");
    if (stringCls == nullptr) {
        return;
    }
    jmethodID sendMid = env->GetStaticMethodID(
        bridgeCls, "send",
        "(JLjava/lang/String;Ljava/lang/String;[Ljava/lang/String;[Ljava/lang/String;[BI)V");
    jmethodID cancelMid = env->GetStaticMethodID(bridgeCls, "cancel", "(J)V");
    if (!sendMid || !cancelMid) {
        unicxx::bridge::clearException(env);
        return;
    }

    const JNINativeMethod method = {
        "nativeOnResponse",
        "(JI[Ljava/lang/String;[Ljava/lang/String;[BLjava/lang/String;)V",
        reinterpret_cast<void *>(&nativeOnResponse),
    };
    if (env->RegisterNatives(bridgeCls, &method, 1) != JNI_OK) {
        unicxx::bridge::clearException(env);
        return;
    }

    gHttpJni.bridgeCls = bridgeCls;
    gHttpJni.stringCls = stringCls;
    gHttpJni.sendMid = sendMid;
    gHttpJni.cancelMid = cancelMid;
    gHttpJni.ready = true;
}

__attribute__((constructor, used)) void registerAndroidHttpBridgeHook() {
    unicxx::bridge::JniRuntime::addOnLoadHook(&initAndroidHttpBridge);
}

class AndroidHttpEngine final : public IHttpEngine {
  public:
    RequestId send(const HttpRequest &request, HttpCallback callback) override {
        unicxx::bridge::ScopedJniEnv scoped;
        JNIEnv *env = scoped.get();
        if (env == nullptr || !gHttpJni.ready) {
            if (callback) {
                HttpResponse resp;
                resp.transportError = "AndroidHttpBridge is not initialized";
                callback(std::move(resp));
            }
            return kInvalidRequestId;
        }

        const RequestId reqId = nextId_.fetch_add(1, std::memory_order_relaxed);
        {
            std::lock_guard<std::mutex> lock(pendingMutex());
            pendingCallbacks()[reqId] = std::move(callback);
        }

        if (env->PushLocalFrame(32) != 0) {
            completeWithError(reqId, "JNI PushLocalFrame failed");
            return kInvalidRequestId;
        }

        jstring jMethod = unicxx::bridge::toJString(env, request.method);
        jstring jUrl = unicxx::bridge::toJString(env, request.url);
        const jsize headerCount = static_cast<jsize>(request.headers.size());
        jobjectArray jKeys = env->NewObjectArray(headerCount, gHttpJni.stringCls, nullptr);
        jobjectArray jVals = env->NewObjectArray(headerCount, gHttpJni.stringCls, nullptr);
        jsize idx = 0;
        for (const auto &[key, value] : request.headers) {
            jstring jKey = unicxx::bridge::toJString(env, key);
            jstring jVal = unicxx::bridge::toJString(env, value);
            env->SetObjectArrayElement(jKeys, idx, jKey);
            env->SetObjectArrayElement(jVals, idx, jVal);
            env->DeleteLocalRef(jKey);
            env->DeleteLocalRef(jVal);
            ++idx;
        }

        jbyteArray jBody = nullptr;
        if (!request.body.empty()) {
            const jsize bodyLen = static_cast<jsize>(request.body.size());
            jBody = env->NewByteArray(bodyLen);
            if (jBody != nullptr) {
                env->SetByteArrayRegion(
                    jBody, 0, bodyLen, reinterpret_cast<const jbyte *>(request.body.data()));
            }
        }

        env->CallStaticVoidMethod(gHttpJni.bridgeCls, gHttpJni.sendMid, static_cast<jlong>(reqId),
                                  jMethod, jUrl, jKeys, jVals, jBody,
                                  static_cast<jint>(request.timeoutMs));
        const bool hadException = unicxx::bridge::clearException(env);
        env->PopLocalFrame(nullptr);

        if (hadException) {
            completeWithError(reqId, "AndroidHttpBridge.send threw an exception");
            return kInvalidRequestId;
        }
        return reqId;
    }

    void cancel(RequestId requestId) override {
        if (requestId == kInvalidRequestId) {
            return;
        }
        HttpCallback cancelledCallback;
        {
            std::lock_guard<std::mutex> lock(pendingMutex());
            auto &map = pendingCallbacks();
            auto it = map.find(requestId);
            if (it != map.end()) {
                cancelledCallback = std::move(it->second);
                map.erase(it);
            }
        }

        unicxx::bridge::ScopedJniEnv scoped;
        JNIEnv *env = scoped.get();
        if (env != nullptr && gHttpJni.ready) {
            env->CallStaticVoidMethod(gHttpJni.bridgeCls, gHttpJni.cancelMid,
                                      static_cast<jlong>(requestId));
            unicxx::bridge::clearException(env);
        }

        if (cancelledCallback) {
            ThreadPool::shared()->submit([cb = std::move(cancelledCallback)]() mutable {
                HttpResponse resp;
                resp.transportError = "Request cancelled";
                cb(std::move(resp));
            });
        }
    }

  private:
    void completeWithError(RequestId requestId, const char *error) {
        HttpCallback callback;
        {
            std::lock_guard<std::mutex> lock(pendingMutex());
            auto &map = pendingCallbacks();
            auto it = map.find(requestId);
            if (it != map.end()) {
                callback = std::move(it->second);
                map.erase(it);
            }
        }
        if (callback) {
            HttpResponse resp;
            resp.transportError = error;
            callback(std::move(resp));
        }
    }

    std::atomic<RequestId> nextId_{1};
};

}  // namespace

std::shared_ptr<IHttpEngine> createPlatformHttpEngine() {
    return std::make_shared<AndroidHttpEngine>();
}

}  // namespace unicxx::network
