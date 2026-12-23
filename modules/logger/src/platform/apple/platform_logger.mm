#include "unicxx/logger/logger.h"

#import <os/log.h>

namespace unicxx::logger {
namespace {

os_log_type_t toOsLogType(LogLevel level) {
    switch (level) {
        case LogLevel::Debug:
            return OS_LOG_TYPE_DEBUG;
        case LogLevel::Info:
            return OS_LOG_TYPE_INFO;
        case LogLevel::Warn:
            return OS_LOG_TYPE_DEFAULT;
        case LogLevel::Error:
            return OS_LOG_TYPE_ERROR;
    }
    return OS_LOG_TYPE_DEFAULT;
}

class ApplePlatformLogger final : public ILogger {
  public:
    ApplePlatformLogger()
        : handle_(os_log_create("io.unicxx", "core")) {
    }

    void log(LogLevel level, const std::string &tag, const std::string &message) override {
        os_log_with_type(handle_, toOsLogType(level), "[%{public}s] %{public}s", tag.c_str(),
                         message.c_str());
    }

  private:
    os_log_t handle_;
};

}  // namespace

std::shared_ptr<ILogger> createPlatformLogger() {
    return std::make_shared<ApplePlatformLogger>();
}

}  // namespace unicxx::logger
