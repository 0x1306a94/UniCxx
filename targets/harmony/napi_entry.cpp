#include <napi/native_api.h>

namespace unicxx::registry {
napi_value RegisterAllNapiModules(napi_env env, napi_value exports);
}

static napi_value Init(napi_env env, napi_value exports) {
    return unicxx::registry::RegisterAllNapiModules(env, exports);
}

static napi_module kUniCxxModule = {
    .nm_version = 1,
    .nm_flags = 0,
    .nm_filename = nullptr,
    .nm_register_func = Init,
    .nm_modname = "unicxx",
    .nm_priv = nullptr,
    .reserved = {0},
};

extern "C" __attribute__((constructor)) void RegisterUniCxxNapiModule(void) {
    napi_module_register(&kUniCxxModule);
}
