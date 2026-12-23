#include "unicxx/network/http_engine.h"

namespace unicxx::network {
namespace {

class StubHttpEngine final : public IHttpEngine {
  public:
    RequestId send(const HttpRequest & /*request*/, HttpCallback callback) override {
        if (callback) {
            HttpResponse resp;
            resp.transportError = "Platform HttpEngine is not implemented on Windows yet";
            callback(std::move(resp));
        }
        return kInvalidRequestId;
    }

    void cancel(RequestId /*requestId*/) override {
    }
};

}  // namespace

std::shared_ptr<IHttpEngine> createPlatformHttpEngine() {
    return std::make_shared<StubHttpEngine>();
}

}  // namespace unicxx::network
