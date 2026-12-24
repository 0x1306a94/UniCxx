#include "unicxx/platform/android/android_jni_helper.h"

#include <jni.h>

namespace unicxx::registry {
bool RegisterAllJniModules(JNIEnv *env);
}

extern "C" __attribute__((visibility("default"))) jint JNI_OnLoad(JavaVM *vm, void * /*reserved*/) {
    unicxx::bridge::JniRuntime::init(vm);
    JNIEnv *env = nullptr;
    if (vm->GetEnv(reinterpret_cast<void **>(&env), JNI_VERSION_1_6) != JNI_OK || env == nullptr) {
        return JNI_ERR;
    }
    unicxx::bridge::JniRuntime::runOnLoadHooks(env);
    if (!unicxx::registry::RegisterAllJniModules(env)) {
        return JNI_ERR;
    }
    return JNI_VERSION_1_6;
}

extern "C" __attribute__((visibility("default"))) void JNI_OnUnload(JavaVM * /*vm*/,
                                                                    void * /*reserved*/) {
    unicxx::bridge::JniRuntime::init(nullptr);
}
