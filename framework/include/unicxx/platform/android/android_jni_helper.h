#pragma once

#include <jni.h>
#include <string>

namespace unicxx::bridge {

class JniRuntime {
  public:
    static void init(JavaVM *vm) {
        javaVm_ = vm;
    }
    static JavaVM *javaVm() {
        return javaVm_;
    }

  private:
    static inline JavaVM *javaVm_ = nullptr;
};

// Attaches native worker threads to JVM once per thread via RAII.
class ScopedJniEnv {
  public:
    ScopedJniEnv() {
        JavaVM *vm = JniRuntime::javaVm();
        if (vm == nullptr)
            return;
        jint status = vm->GetEnv(reinterpret_cast<void **>(&env_), JNI_VERSION_1_6);
        if (status == JNI_EDETACHED) {
            if (vm->AttachCurrentThread(&env_, nullptr) == JNI_OK) {
                attached_ = true;
            }
        }
    }

    ~ScopedJniEnv() {
        if (attached_ && JniRuntime::javaVm() != nullptr) {
            JniRuntime::javaVm()->DetachCurrentThread();
        }
    }

    ScopedJniEnv(const ScopedJniEnv &) = delete;
    ScopedJniEnv &operator=(const ScopedJniEnv &) = delete;

    JNIEnv *get() const {
        return env_;
    }
    explicit operator bool() const {
        return env_ != nullptr;
    }

  private:
    JNIEnv *env_ = nullptr;
    bool attached_ = false;
};

class GlobalRef {
  public:
    GlobalRef() = default;
    GlobalRef(JNIEnv *env, jobject localObj) {
        if (env != nullptr && localObj != nullptr) {
            ref_ = env->NewGlobalRef(localObj);
        }
    }

    ~GlobalRef() {
        reset();
    }

    GlobalRef(const GlobalRef &) = delete;
    GlobalRef &operator=(const GlobalRef &) = delete;

    GlobalRef(GlobalRef &&other) noexcept
        : ref_(other.ref_) {
        other.ref_ = nullptr;
    }
    GlobalRef &operator=(GlobalRef &&other) noexcept {
        if (this != &other) {
            reset();
            ref_ = other.ref_;
            other.ref_ = nullptr;
        }
        return *this;
    }

    void reset() {
        if (ref_ != nullptr) {
            ScopedJniEnv env;
            if (env) {
                env.get()->DeleteGlobalRef(ref_);
            }
            ref_ = nullptr;
        }
    }

    jobject get() const {
        return ref_;
    }

  private:
    jobject ref_ = nullptr;
};

inline std::string fromJString(JNIEnv *env, jstring jstr) {
    if (env == nullptr || jstr == nullptr)
        return {};
    const char *chars = env->GetStringUTFChars(jstr, nullptr);
    if (chars == nullptr)
        return {};
    std::string result(chars);
    env->ReleaseStringUTFChars(jstr, chars);
    return result;
}

inline jstring toJString(JNIEnv *env, const std::string &str) {
    if (env == nullptr)
        return nullptr;
    return env->NewStringUTF(str.c_str());
}

}  // namespace unicxx::bridge
