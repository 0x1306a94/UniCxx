#include "unicxx/logger/logger.h"

namespace unicxx::logger {

namespace {

std::mutex &defaultLoggerMutex() {
    static std::mutex mutex;
    return mutex;
}

std::shared_ptr<ILogger> &defaultLoggerSlot() {
    static std::shared_ptr<ILogger> instance;
    return instance;
}

}  // namespace

std::shared_ptr<ILogger> defaultLogger() {
    std::lock_guard<std::mutex> lock(defaultLoggerMutex());
    auto &slot = defaultLoggerSlot();
    if (!slot) {
        slot = createPlatformLogger();
    }
    return slot;
}

void setDefaultLogger(std::shared_ptr<ILogger> logger) {
    std::lock_guard<std::mutex> lock(defaultLoggerMutex());
    defaultLoggerSlot() = std::move(logger);
}

FilteredLogger::FilteredLogger(LogLevel minLevel, std::shared_ptr<ILogger> sink)
    : minLevel_(minLevel)
    , sink_(std::move(sink)) {
}

void FilteredLogger::setMinLevel(LogLevel minLevel) {
    std::lock_guard<std::mutex> lock(mutex_);
    minLevel_ = minLevel;
}

void FilteredLogger::log(LogLevel level, const std::string &tag, const std::string &message) {
    std::shared_ptr<ILogger> target;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (static_cast<int>(level) < static_cast<int>(minLevel_)) {
            return;
        }
        target = sink_;
    }
    if (target) {
        target->log(level, tag, message);
    }
}

}  // namespace unicxx::logger
