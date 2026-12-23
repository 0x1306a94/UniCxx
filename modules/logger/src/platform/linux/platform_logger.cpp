#include "unicxx/logger/logger.h"

#include <cstdio>

namespace unicxx::logger {
namespace {

const char *levelLabel(LogLevel level) {
    switch (level) {
        case LogLevel::Debug:
            return "DEBUG";
        case LogLevel::Info:
            return "INFO";
        case LogLevel::Warn:
            return "WARN";
        case LogLevel::Error:
            return "ERROR";
    }
    return "INFO";
}

class LinuxPlatformLogger final : public ILogger {
  public:
    void log(LogLevel level, const std::string &tag, const std::string &message) override {
        std::fprintf(stderr, "[%s][%s] %s\n", levelLabel(level), tag.c_str(), message.c_str());
    }
};

}  // namespace

std::shared_ptr<ILogger> createPlatformLogger() {
    return std::make_shared<LinuxPlatformLogger>();
}

}  // namespace unicxx::logger
