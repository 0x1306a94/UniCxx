#include "unicxx/logger/logger.h"

#include <gtest/gtest.h>
#include <vector>

namespace unicxx::logger {
namespace {

class MemoryLogger final : public ILogger {
  public:
    struct Entry {
        LogLevel level;
        std::string tag;
        std::string message;
    };

    void log(LogLevel level, const std::string &tag, const std::string &message) override {
        entries.push_back({level, tag, message});
    }

    std::vector<Entry> entries;
};

TEST(LoggerModuleTest, FiltersBelowMinLevel) {
    auto sink = std::make_shared<MemoryLogger>();
    FilteredLogger logger(LogLevel::Warn, sink);

    logger.log(LogLevel::Debug, "Net", "debug msg");
    logger.log(LogLevel::Info, "Net", "info msg");
    logger.log(LogLevel::Warn, "Net", "warn msg");
    logger.log(LogLevel::Error, "Net", "error msg");

    ASSERT_EQ(sink->entries.size(), 2u);
    EXPECT_EQ(sink->entries[0].level, LogLevel::Warn);
    EXPECT_EQ(sink->entries[1].level, LogLevel::Error);
}

TEST(LoggerModuleTest, PlatformLoggerIsLinkedForCurrentPlatform) {
    auto platformLogger = createPlatformLogger();
    ASSERT_NE(platformLogger, nullptr);
    platformLogger->log(LogLevel::Info, "UniCxxTest", "platform logger verified");
}

}  // namespace
}  // namespace unicxx::logger
