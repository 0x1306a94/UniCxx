#include "unicxx/logger/logger.h"

namespace unicxx::logger {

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
