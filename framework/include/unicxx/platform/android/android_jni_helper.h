#pragma once

#include <jni.h>

#include <cstdint>
#include <string>
#include <vector>

namespace unicxx::bridge {

class JniRuntime {
  public:
    using OnLoadHook = void (*)(JNIEnv *);

    static void init(JavaVM *vm) {
        javaVm_ = vm;
    }
    static JavaVM *javaVm() {
        return javaVm_;
    }

    static void addOnLoadHook(OnLoadHook hook) {
        if (hook != nullptr) {
            onLoadHooks().push_back(hook);
        }
    }

    static void runOnLoadHooks(JNIEnv *env) {
        if (env == nullptr)
            return;
        for (auto hook : onLoadHooks()) {
            hook(env);
        }
    }

  private:
    static std::vector<OnLoadHook> &onLoadHooks() {
        static std::vector<OnLoadHook> hooks;
        return hooks;
    }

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

inline bool clearException(JNIEnv *env) {
    if (env == nullptr || !env->ExceptionCheck()) {
        return false;
    }
    env->ExceptionDescribe();
    env->ExceptionClear();
    return true;
}

inline jclass findGlobalClass(JNIEnv *env, const char *name) {
    if (env == nullptr || name == nullptr) {
        return nullptr;
    }
    jclass local = env->FindClass(name);
    if (local == nullptr) {
        clearException(env);
        return nullptr;
    }
    jclass global = static_cast<jclass>(env->NewGlobalRef(local));
    env->DeleteLocalRef(local);
    return global;
}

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

inline std::vector<uint8_t> fromJByteArray(JNIEnv *env, jbyteArray arr) {
    if (env == nullptr || arr == nullptr)
        return {};
    const jsize len = env->GetArrayLength(arr);
    if (len <= 0)
        return {};
    std::vector<uint8_t> out(static_cast<size_t>(len));
    env->GetByteArrayRegion(arr, 0, len, reinterpret_cast<jbyte *>(out.data()));
    clearException(env);
    return out;
}

inline jbyteArray toJByteArray(JNIEnv *env, const std::vector<uint8_t> &bytes) {
    if (env == nullptr)
        return nullptr;
    const jsize len = static_cast<jsize>(bytes.size());
    jbyteArray arr = env->NewByteArray(len);
    if (arr != nullptr && len > 0) {
        env->SetByteArrayRegion(arr, 0, len, reinterpret_cast<const jbyte *>(bytes.data()));
    }
    return arr;
}

namespace detail {

struct JdkBridgeCache {
    jclass boolCls = nullptr;
    jmethodID boolValueOf = nullptr;
    jmethodID boolValue = nullptr;

    jclass intCls = nullptr;
    jmethodID intValueOf = nullptr;
    jmethodID intValue = nullptr;

    jclass longCls = nullptr;
    jmethodID longValueOf = nullptr;
    jmethodID longValue = nullptr;

    jclass doubleCls = nullptr;
    jmethodID doubleValueOf = nullptr;
    jmethodID doubleValue = nullptr;

    jclass arrayListCls = nullptr;
    jmethodID arrayListCtor = nullptr;
    jmethodID arrayListAdd = nullptr;

    jclass listCls = nullptr;
    jmethodID listSize = nullptr;
    jmethodID listGet = nullptr;

    jclass hashMapCls = nullptr;
    jmethodID hashMapCtor = nullptr;
    jmethodID hashMapPut = nullptr;

    jclass mapCls = nullptr;
    jmethodID mapEntrySet = nullptr;

    jclass setCls = nullptr;
    jmethodID setIterator = nullptr;

    jclass iteratorCls = nullptr;
    jmethodID iteratorHasNext = nullptr;
    jmethodID iteratorNext = nullptr;

    jclass mapEntryCls = nullptr;
    jmethodID mapEntryGetKey = nullptr;
    jmethodID mapEntryGetValue = nullptr;

    bool initialized = false;
};

inline const JdkBridgeCache &jdkCache(JNIEnv *env) {
    static JdkBridgeCache cache;
    if (!cache.initialized && env != nullptr) {
        cache.boolCls = findGlobalClass(env, "java/lang/Boolean");
        if (cache.boolCls) {
            cache.boolValueOf =
                env->GetStaticMethodID(cache.boolCls, "valueOf", "(Z)Ljava/lang/Boolean;");
            cache.boolValue = env->GetMethodID(cache.boolCls, "booleanValue", "()Z");
        }
        cache.intCls = findGlobalClass(env, "java/lang/Integer");
        if (cache.intCls) {
            cache.intValueOf =
                env->GetStaticMethodID(cache.intCls, "valueOf", "(I)Ljava/lang/Integer;");
            cache.intValue = env->GetMethodID(cache.intCls, "intValue", "()I");
        }
        cache.longCls = findGlobalClass(env, "java/lang/Long");
        if (cache.longCls) {
            cache.longValueOf =
                env->GetStaticMethodID(cache.longCls, "valueOf", "(J)Ljava/lang/Long;");
            cache.longValue = env->GetMethodID(cache.longCls, "longValue", "()J");
        }
        cache.doubleCls = findGlobalClass(env, "java/lang/Double");
        if (cache.doubleCls) {
            cache.doubleValueOf =
                env->GetStaticMethodID(cache.doubleCls, "valueOf", "(D)Ljava/lang/Double;");
            cache.doubleValue = env->GetMethodID(cache.doubleCls, "doubleValue", "()D");
        }
        cache.arrayListCls = findGlobalClass(env, "java/util/ArrayList");
        if (cache.arrayListCls) {
            cache.arrayListCtor = env->GetMethodID(cache.arrayListCls, "<init>", "(I)V");
            cache.arrayListAdd =
                env->GetMethodID(cache.arrayListCls, "add", "(Ljava/lang/Object;)Z");
        }
        cache.listCls = findGlobalClass(env, "java/util/List");
        if (cache.listCls) {
            cache.listSize = env->GetMethodID(cache.listCls, "size", "()I");
            cache.listGet = env->GetMethodID(cache.listCls, "get", "(I)Ljava/lang/Object;");
        }
        cache.hashMapCls = findGlobalClass(env, "java/util/HashMap");
        if (cache.hashMapCls) {
            cache.hashMapCtor = env->GetMethodID(cache.hashMapCls, "<init>", "()V");
            cache.hashMapPut = env->GetMethodID(
                cache.hashMapCls, "put", "(Ljava/lang/Object;Ljava/lang/Object;)Ljava/lang/Object;");
        }
        cache.mapCls = findGlobalClass(env, "java/util/Map");
        if (cache.mapCls) {
            cache.mapEntrySet = env->GetMethodID(cache.mapCls, "entrySet", "()Ljava/util/Set;");
        }
        cache.setCls = findGlobalClass(env, "java/util/Set");
        if (cache.setCls) {
            cache.setIterator =
                env->GetMethodID(cache.setCls, "iterator", "()Ljava/util/Iterator;");
        }
        cache.iteratorCls = findGlobalClass(env, "java/util/Iterator");
        if (cache.iteratorCls) {
            cache.iteratorHasNext = env->GetMethodID(cache.iteratorCls, "hasNext", "()Z");
            cache.iteratorNext =
                env->GetMethodID(cache.iteratorCls, "next", "()Ljava/lang/Object;");
        }
        cache.mapEntryCls = findGlobalClass(env, "java/util/Map$Entry");
        if (cache.mapEntryCls) {
            cache.mapEntryGetKey =
                env->GetMethodID(cache.mapEntryCls, "getKey", "()Ljava/lang/Object;");
            cache.mapEntryGetValue =
                env->GetMethodID(cache.mapEntryCls, "getValue", "()Ljava/lang/Object;");
        }
        clearException(env);
        cache.initialized = true;
    }
    return cache;
}

}  // namespace detail

inline jobject toJavaBoxedBool(JNIEnv *env, bool value) {
    const auto &c = detail::jdkCache(env);
    return c.boolCls ? env->CallStaticObjectMethod(c.boolCls, c.boolValueOf,
                                                   static_cast<jboolean>(value ? JNI_TRUE : JNI_FALSE))
                     : nullptr;
}

inline bool fromJavaBoxedBool(JNIEnv *env, jobject obj) {
    if (env == nullptr || obj == nullptr)
        return false;
    const auto &c = detail::jdkCache(env);
    return c.boolValue ? (env->CallBooleanMethod(obj, c.boolValue) != JNI_FALSE) : false;
}

inline jobject toJavaBoxedInt(JNIEnv *env, int32_t value) {
    const auto &c = detail::jdkCache(env);
    return c.intCls ? env->CallStaticObjectMethod(c.intCls, c.intValueOf, static_cast<jint>(value))
                    : nullptr;
}

inline int32_t fromJavaBoxedInt(JNIEnv *env, jobject obj) {
    if (env == nullptr || obj == nullptr)
        return 0;
    const auto &c = detail::jdkCache(env);
    return c.intValue ? static_cast<int32_t>(env->CallIntMethod(obj, c.intValue)) : 0;
}

inline jobject toJavaBoxedLong(JNIEnv *env, int64_t value) {
    const auto &c = detail::jdkCache(env);
    return c.longCls ? env->CallStaticObjectMethod(c.longCls, c.longValueOf,
                                                   static_cast<jlong>(value))
                     : nullptr;
}

inline int64_t fromJavaBoxedLong(JNIEnv *env, jobject obj) {
    if (env == nullptr || obj == nullptr)
        return 0;
    const auto &c = detail::jdkCache(env);
    return c.longValue ? static_cast<int64_t>(env->CallLongMethod(obj, c.longValue)) : 0;
}

inline jobject toJavaBoxedDouble(JNIEnv *env, double value) {
    const auto &c = detail::jdkCache(env);
    return c.doubleCls ? env->CallStaticObjectMethod(c.doubleCls, c.doubleValueOf,
                                                     static_cast<jdouble>(value))
                       : nullptr;
}

inline double fromJavaBoxedDouble(JNIEnv *env, jobject obj) {
    if (env == nullptr || obj == nullptr)
        return 0.0;
    const auto &c = detail::jdkCache(env);
    return c.doubleValue ? static_cast<double>(env->CallDoubleMethod(obj, c.doubleValue)) : 0.0;
}

inline jobject createArrayList(JNIEnv *env, jsize capacity) {
    const auto &c = detail::jdkCache(env);
    return c.arrayListCls ? env->NewObject(c.arrayListCls, c.arrayListCtor, capacity) : nullptr;
}

inline void arrayListAdd(JNIEnv *env, jobject list, jobject item) {
    if (env == nullptr || list == nullptr)
        return;
    const auto &c = detail::jdkCache(env);
    if (c.arrayListAdd) {
        env->CallBooleanMethod(list, c.arrayListAdd, item);
        clearException(env);
    }
}

template <typename Fn>
inline void forEachJavaList(JNIEnv *env, jobject list, Fn &&fn) {
    if (env == nullptr || list == nullptr)
        return;
    const auto &c = detail::jdkCache(env);
    if (!c.listSize || !c.listGet)
        return;
    const jint size = env->CallIntMethod(list, c.listSize);
    if (clearException(env))
        return;
    for (jint i = 0; i < size; ++i) {
        jobject item = env->CallObjectMethod(list, c.listGet, i);
        if (clearException(env))
            break;
        fn(item);
        if (item != nullptr) {
            env->DeleteLocalRef(item);
        }
    }
}

inline jobject createHashMap(JNIEnv *env) {
    const auto &c = detail::jdkCache(env);
    return c.hashMapCls ? env->NewObject(c.hashMapCls, c.hashMapCtor) : nullptr;
}

inline void hashMapPut(JNIEnv *env, jobject map, jobject key, jobject value) {
    if (env == nullptr || map == nullptr)
        return;
    const auto &c = detail::jdkCache(env);
    if (c.hashMapPut) {
        jobject prev = env->CallObjectMethod(map, c.hashMapPut, key, value);
        clearException(env);
        if (prev != nullptr) {
            env->DeleteLocalRef(prev);
        }
    }
}

template <typename Fn>
inline void forEachJavaMap(JNIEnv *env, jobject map, Fn &&fn) {
    if (env == nullptr || map == nullptr)
        return;
    const auto &c = detail::jdkCache(env);
    if (!c.mapEntrySet || !c.setIterator || !c.iteratorHasNext || !c.iteratorNext ||
        !c.mapEntryGetKey || !c.mapEntryGetValue)
        return;
    jobject entrySet = env->CallObjectMethod(map, c.mapEntrySet);
    if (clearException(env) || entrySet == nullptr)
        return;
    jobject iter = env->CallObjectMethod(entrySet, c.setIterator);
    env->DeleteLocalRef(entrySet);
    if (clearException(env) || iter == nullptr)
        return;
    while (env->CallBooleanMethod(iter, c.iteratorHasNext) != JNI_FALSE) {
        if (clearException(env))
            break;
        jobject entry = env->CallObjectMethod(iter, c.iteratorNext);
        if (clearException(env) || entry == nullptr)
            break;
        jobject key = env->CallObjectMethod(entry, c.mapEntryGetKey);
        jobject val = env->CallObjectMethod(entry, c.mapEntryGetValue);
        if (!clearException(env)) {
            fn(key, val);
        }
        if (key != nullptr)
            env->DeleteLocalRef(key);
        if (val != nullptr)
            env->DeleteLocalRef(val);
        env->DeleteLocalRef(entry);
    }
    env->DeleteLocalRef(iter);
}

}  // namespace unicxx::bridge
