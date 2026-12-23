#pragma once

#include <napi/native_api.h>

namespace unicxx::bridge {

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
