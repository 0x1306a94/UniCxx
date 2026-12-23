#pragma once

#include <memory>
#include <mutex>
#include <string>

namespace unicxx::logger {

enum class LogLevel {
    Debug = 0,
    Info = 1,
    Warn = 2,
    Error = 3,
};

class ILogger {
  public:
    virtual ~ILogger() = default;
    virtual void log(LogLevel level, const std::string &tag, const std::string &message) = 0;
};

// Implemented per platform under src/platform/<os>/ without #ifdef macros.
std::shared_ptr<ILogger> createPlatformLogger();

std::shared_ptr<ILogger> defaultLogger();
void setDefaultLogger(std::shared_ptr<ILogger> logger);

class FilteredLogger final : public ILogger {
  public:
    FilteredLogger(LogLevel minLevel, std::shared_ptr<ILogger> sink);

    void setMinLevel(LogLevel minLevel);
    void log(LogLevel level, const std::string &tag, const std::string &message) override;

  private:
    mutable std::mutex mutex_;
    LogLevel minLevel_ = LogLevel::Info;
    std::shared_ptr<ILogger> sink_;
};

}  // namespace unicxx::logger
