#pragma once

#include <functional>
#include <memory>

namespace unicxx {

class IMainDispatcher {
  public:
    virtual ~IMainDispatcher() = default;
    virtual void post(std::function<void()> task) = 0;
    virtual bool isMainThread() const = 0;

    // Returns the current global dispatcher (lazily initialized with createPlatformMainDispatcher()).
    static std::shared_ptr<IMainDispatcher> current();

    // Replaces the current global dispatcher (pass nullptr to reset back to platform default).
    static void setCurrent(std::shared_ptr<IMainDispatcher> dispatcher);
};

// Implemented per platform under framework/src/platform/<os>/ without #ifdef macros.
std::shared_ptr<IMainDispatcher> createPlatformMainDispatcher();

}  // namespace unicxx
