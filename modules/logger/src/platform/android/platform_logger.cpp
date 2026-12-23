#include "unicxx/logger/logger.h"

#include <android/log.h>

namespace unicxx::logger {
namespace {

android_LogPriority toAndroidPriority(LogLevel level) {
    switch (level) {
        case LogLevel::Debug:
            return ANDROID_LOG_DEBUG;
        case LogLevel::Info:
            return ANDROID_LOG_INFO;
        case LogLevel::Warn:
            return ANDROID_LOG_WARN;
        case LogLevel::Error:
            return ANDROID_LOG_ERROR;
    }
    return ANDROID_LOG_INFO;
}

class AndroidPlatformLogger final : public ILogger {
  public:
    void log(LogLevel level, const std::string &tag, const std::string &message) override {
        __android_log_print(toAndroidPriority(level), tag.c_str(), "%s", message.c_str());
    }
};

}  // namespace

std::shared_ptr<ILogger> createPlatformLogger() {
    return std::make_shared<AndroidPlatformLogger>();
}

}  // namespace unicxx::logger
