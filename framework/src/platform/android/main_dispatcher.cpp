#include "unicxx/platform/android/android_jni_helper.h"
#include "unicxx/platform/main_dispatcher.h"

#include <jni.h>

#include <atomic>
#include <memory>

namespace unicxx {
namespace {

jclass gBridgeCls = nullptr;
jmethodID gPostMid = nullptr;
jmethodID gIsMainThreadMid = nullptr;
std::atomic<bool> gReady{false};

void nativeRunTask(JNIEnv * /*env*/, jclass /*clazz*/, jlong taskPtr) {
    std::unique_ptr<std::function<void()>> task(
        reinterpret_cast<std::function<void()> *>(taskPtr));
    if (task && *task) {
        (*task)();
    }
}

void initAndroidMainDispatcher(JNIEnv *env) {
    if (env == nullptr || gReady.load(std::memory_order_acquire)) {
        return;
    }
    jclass cls = unicxx::bridge::findGlobalClass(env, "io/libunicxx/AndroidMainDispatcher");
    if (cls == nullptr) {
        return;
    }
    jmethodID postMid = env->GetStaticMethodID(cls, "post", "(J)Z");
    jmethodID isMainMid = env->GetStaticMethodID(cls, "isMainThread", "()Z");
    if (!postMid || !isMainMid) {
        unicxx::bridge::clearException(env);
        return;
    }
    const JNINativeMethod method = {
        "nativeRunTask",
        "(J)V",
        reinterpret_cast<void *>(&nativeRunTask),
    };
    if (env->RegisterNatives(cls, &method, 1) != JNI_OK) {
        unicxx::bridge::clearException(env);
        return;
    }

    gBridgeCls = cls;
    gPostMid = postMid;
    gIsMainThreadMid = isMainMid;
    gReady.store(true, std::memory_order_release);
}

__attribute__((constructor, used)) void registerAndroidMainDispatcherHook() {
    unicxx::bridge::JniRuntime::addOnLoadHook(&initAndroidMainDispatcher);
}

class AndroidMainDispatcher final : public IMainDispatcher {
  public:
    void post(std::function<void()> task) override {
        if (!task || !gReady.load(std::memory_order_acquire)) {
            return;
        }
        unicxx::bridge::ScopedJniEnv scoped;
        JNIEnv *env = scoped.get();
        if (env == nullptr) {
            return;
        }
        auto *taskPtr = new std::function<void()>(std::move(task));
        const jboolean posted =
            env->CallStaticBooleanMethod(gBridgeCls, gPostMid, reinterpret_cast<jlong>(taskPtr));
        if (unicxx::bridge::clearException(env) || posted == JNI_FALSE) {
            delete taskPtr;
        }
    }

    bool isMainThread() const override {
        if (!gReady.load(std::memory_order_acquire)) {
            return false;
        }
        unicxx::bridge::ScopedJniEnv scoped;
        JNIEnv *env = scoped.get();
        if (env == nullptr) {
            return false;
        }
        const jboolean res = env->CallStaticBooleanMethod(gBridgeCls, gIsMainThreadMid);
        if (unicxx::bridge::clearException(env)) {
            return false;
        }
        return res != JNI_FALSE;
    }
};

}  // namespace

std::shared_ptr<IMainDispatcher> createPlatformMainDispatcher() {
    return std::make_shared<AndroidMainDispatcher>();
}

}  // namespace unicxx
