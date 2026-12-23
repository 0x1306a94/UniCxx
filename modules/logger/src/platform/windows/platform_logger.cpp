#include "unicxx/logger/logger.h"

#include <windows.h>

#include <cstdio>

namespace unicxx::logger {
namespace {

class WindowsPlatformLogger final : public ILogger {
  public:
    void log(LogLevel level, const std::string &tag, const std::string &message) override {
        std::string line = "[" + tag + "] " + message + "\n";
        OutputDebugStringA(line.c_str());
        std::fprintf(stderr, "%s", line.c_str());
        (void)level;
    }
};

}  // namespace

std::shared_ptr<ILogger> createPlatformLogger() {
    return std::make_shared<WindowsPlatformLogger>();
}

}  // namespace unicxx::logger
