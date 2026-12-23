#include "unicxx/logger/logger.h"

#include <hilog/log.h>

namespace unicxx::logger {
namespace {

constexpr unsigned int kUniCxxLogDomain = 0xD001100;

::LogLevel toHiLogLevel(LogLevel level) {
    switch (level) {
        case LogLevel::Debug:
            return LOG_DEBUG;
        case LogLevel::Info:
            return LOG_INFO;
        case LogLevel::Warn:
            return LOG_WARN;
        case LogLevel::Error:
            return LOG_ERROR;
    }
    return LOG_INFO;
}

class HarmonyPlatformLogger final : public ILogger {
  public:
    void log(LogLevel level, const std::string &tag, const std::string &message) override {
        OH_LOG_Print(LOG_APP, toHiLogLevel(level), kUniCxxLogDomain, tag.c_str(), "%{public}s",
                     message.c_str());
    }
};

}  // namespace

std::shared_ptr<ILogger> createPlatformLogger() {
    return std::make_shared<HarmonyPlatformLogger>();
}

}  // namespace unicxx::logger
