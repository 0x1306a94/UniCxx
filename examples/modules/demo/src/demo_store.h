#pragma once

#include "demo/demo_state.h"
#include "demo/demo_store.h"
#include "unicxx/runtime/base_store.h"
#include "unicxx/runtime/event_bus.h"

#include <memory>
#include <string>

namespace unicxx::logger {
class ILogger;
};

namespace unicxx::network {
class HttpPipeline;
};

namespace unicxx::storage {
class ISecureStorage;
};

namespace unicxx::mod::demo {

struct DemoNoteUpdatedEvent {
    std::string note;
};

class DemoStoreImpl final : public DemoStore,
                            public BaseStore<DemoStoreImpl, DemoState> {
  public:
    static std::shared_ptr<DemoStoreImpl> create(
        std::shared_ptr<SerialQueue> queue,
        std::shared_ptr<IMainDispatcher> mainDispatcher,
        std::shared_ptr<network::HttpPipeline> pipeline,
        std::shared_ptr<storage::ISecureStorage> storage,
        std::shared_ptr<EventBus> eventBus,
        std::shared_ptr<logger::ILogger> logger = nullptr);

    void subscribe(std::shared_ptr<DemoObserver> observer) override;
    void refresh() override;
    void loadMore() override;
    void saveNote(const std::string &note) override;
    void destroy() override;

  private:
    DemoStoreImpl(std::shared_ptr<SerialQueue> queue,
                  std::shared_ptr<IMainDispatcher> mainDispatcher,
                  std::shared_ptr<network::HttpPipeline> pipeline,
                  std::shared_ptr<storage::ISecureStorage> storage,
                  std::shared_ptr<EventBus> eventBus,
                  std::shared_ptr<logger::ILogger> logger);

    void init();
    Task<void> refreshAsync();
    Task<void> loadMoreAsync();

    std::shared_ptr<network::HttpPipeline> pipeline_;
    std::shared_ptr<storage::ISecureStorage> storage_;
    std::shared_ptr<EventBus> eventBus_;
    std::shared_ptr<logger::ILogger> logger_;
    EventSubscription noteSub_;
    int32_t currentPage_ = 0;
    bool isLoadingMore_ = false;
};

}  // namespace unicxx::mod::demo
