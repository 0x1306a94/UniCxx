#pragma once

#include "demo/demo_state.h"
#include "demo/demo_store.h"
#include "unicxx/runtime/base_store.h"

#include <memory>

namespace unicxx::logger {
class ILogger;
}

namespace unicxx::network {
class HttpPipeline;
}

namespace unicxx::mod::demo {

class DemoStoreImpl final : public DemoStore,
                            public BaseStore<DemoStoreImpl, DemoState> {
  public:
    static std::shared_ptr<DemoStoreImpl> create(
        std::shared_ptr<SerialQueue> queue,
        std::shared_ptr<IMainDispatcher> mainDispatcher,
        std::shared_ptr<network::HttpPipeline> pipeline,
        std::shared_ptr<logger::ILogger> logger = nullptr);

    void subscribe(std::shared_ptr<DemoObserver> observer) override;
    void fetchUuid() override;
    void destroy() override;

  private:
    DemoStoreImpl(std::shared_ptr<SerialQueue> queue,
                  std::shared_ptr<IMainDispatcher> mainDispatcher,
                  std::shared_ptr<network::HttpPipeline> pipeline,
                  std::shared_ptr<logger::ILogger> logger);

    Task<void> fetchUuidAsync();

    std::shared_ptr<network::HttpPipeline> pipeline_;
    std::shared_ptr<logger::ILogger> logger_;
};

}  // namespace unicxx::mod::demo
