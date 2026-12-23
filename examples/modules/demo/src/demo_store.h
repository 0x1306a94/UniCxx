#pragma once

#include "demo_interface.h"
#include "unicxx/network/http_pipeline.h"
#include "unicxx/runtime/base_store.h"
#include "unicxx/runtime/event_bus.h"
#include "unicxx/storage/secure_storage.h"

#include <memory>
#include <string>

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
        std::shared_ptr<EventBus> eventBus);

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
                  std::shared_ptr<EventBus> eventBus);

    void init();

    std::shared_ptr<network::HttpPipeline> pipeline_;
    std::shared_ptr<storage::ISecureStorage> storage_;
    std::shared_ptr<EventBus> eventBus_;
    EventSubscription noteSub_;
    int32_t currentPage_ = 0;
    bool isLoadingMore_ = false;
};

}  // namespace unicxx::mod::demo
