#pragma once

#include <napi/native_api.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace unicxx::bridge {

class NapiRuntime {
  public:
    using InitHook = void (*)(napi_env, napi_value);

    static void addInitHook(InitHook hook) {
        if (hook != nullptr) {
            initHooks().push_back(hook);
        }
    }

    static void runInitHooks(napi_env env, napi_value exports) {
        if (env == nullptr || exports == nullptr) {
            return;
        }
        for (auto hook : initHooks()) {
            hook(env, exports);
        }
    }

  private:
    static std::vector<InitHook> &initHooks() {
        static std::vector<InitHook> hooks;
        return hooks;
    }
};

inline napi_value toNapi(napi_env env, bool value) {
    napi_value out = nullptr;
    napi_get_boolean(env, value, &out);
    return out;
}

inline napi_value toNapi(napi_env env, int32_t value) {
    napi_value out = nullptr;
    napi_create_int32(env, value, &out);
    return out;
}

inline napi_value toNapi(napi_env env, int64_t value) {
    napi_value out = nullptr;
    napi_create_int64(env, value, &out);
    return out;
}

inline napi_value toNapi(napi_env env, double value) {
    napi_value out = nullptr;
    napi_create_double(env, value, &out);
    return out;
}

inline napi_value toNapi(napi_env env, const std::string &value) {
    napi_value out = nullptr;
    napi_create_string_utf8(env, value.data(), value.size(), &out);
    return out;
}

inline napi_value toNapi(napi_env env, const std::vector<uint8_t> &value) {
    void *data = nullptr;
    napi_value out = nullptr;
    if (napi_create_arraybuffer(env, value.size(), &data, &out) == napi_ok && data != nullptr &&
        !value.empty()) {
        std::memcpy(data, value.data(), value.size());
    }
    return out;
}

inline bool fromNapiBool(napi_env env, napi_value value) {
    bool out = false;
    if (value != nullptr) {
        napi_get_value_bool(env, value, &out);
    }
    return out;
}

inline int32_t fromNapiInt32(napi_env env, napi_value value) {
    int32_t out = 0;
    if (value != nullptr) {
        napi_get_value_int32(env, value, &out);
    }
    return out;
}

inline int64_t fromNapiInt64(napi_env env, napi_value value) {
    int64_t out = 0;
    if (value != nullptr) {
        napi_get_value_int64(env, value, &out);
    }
    return out;
}

inline double fromNapiDouble(napi_env env, napi_value value) {
    double out = 0.0;
    if (value != nullptr) {
        napi_get_value_double(env, value, &out);
    }
    return out;
}

inline std::string fromNapiString(napi_env env, napi_value value) {
    if (value == nullptr) {
        return {};
    }
    size_t len = 0;
    if (napi_get_value_string_utf8(env, value, nullptr, 0, &len) != napi_ok || len == 0) {
        return {};
    }
    std::string out(len, '\0');
    size_t copied = 0;
    napi_get_value_string_utf8(env, value, out.data(), len + 1, &copied);
    out.resize(copied);
    return out;
}

inline std::vector<uint8_t> fromNapiBytes(napi_env env, napi_value value) {
    if (value == nullptr) {
        return {};
    }
    void *data = nullptr;
    size_t len = 0;
    if (napi_get_arraybuffer_info(env, value, &data, &len) != napi_ok || data == nullptr || len == 0) {
        return {};
    }
    const auto *bytes = static_cast<const uint8_t *>(data);
    return std::vector<uint8_t>(bytes, bytes + len);
}

// RAII wrapper for napi_threadsafe_function (TSFN) to safely dispatch worker callbacks to ArkTS.
class NapiThreadSafeCallback {
  public:
    NapiThreadSafeCallback() = default;
    explicit NapiThreadSafeCallback(napi_threadsafe_function tsfn)
        : tsfn_(tsfn) {
    }

    ~NapiThreadSafeCallback() {
        release();
    }

    NapiThreadSafeCallback(const NapiThreadSafeCallback &) = delete;
    NapiThreadSafeCallback &operator=(const NapiThreadSafeCallback &) = delete;

    NapiThreadSafeCallback(NapiThreadSafeCallback &&other) noexcept
        : tsfn_(other.tsfn_) {
        other.tsfn_ = nullptr;
    }

    NapiThreadSafeCallback &operator=(NapiThreadSafeCallback &&other) noexcept {
        if (this != &other) {
            release();
            tsfn_ = other.tsfn_;
            other.tsfn_ = nullptr;
        }
        return *this;
    }

    bool callOnMainThread(void *data = nullptr) const {
        if (tsfn_ == nullptr)
            return false;
        return napi_call_threadsafe_function(tsfn_, data, napi_tsfn_nonblocking) == napi_ok;
    }

    void release() {
        if (tsfn_ != nullptr) {
            napi_release_threadsafe_function(tsfn_, napi_tsfn_release);
            tsfn_ = nullptr;
        }
    }

  private:
    napi_threadsafe_function tsfn_ = nullptr;
};

}  // namespace unicxx::bridge

namespace unicxx {

// Binds the process-wide HarmonyOS IMainDispatcher to the ArkTS main thread via N-API TSFN.
// Should be called once during N-API module Init(env, exports) on the ArkTS main thread.
bool initHarmonyMainDispatcher(napi_env env);

}  // namespace unicxx
