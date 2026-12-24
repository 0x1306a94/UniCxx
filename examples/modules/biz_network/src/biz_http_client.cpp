#include "unicxx/biz_network/biz_http_client.h"

#include "unicxx/logger/logger.h"

#include <mutex>

namespace unicxx::biz_network {

namespace {

std::mutex &defaultBizPipelineMutex() {
    static std::mutex mutex;
    return mutex;
}

std::shared_ptr<network::HttpPipeline> &defaultBizPipelineSlot() {
    static std::shared_ptr<network::HttpPipeline> instance;
    return instance;
}

}  // namespace

std::shared_ptr<network::HttpPipeline> createBizHttpPipeline(
    std::shared_ptr<network::IHttpEngine> engine,
    std::shared_ptr<logger::ILogger> logger,
    std::string tokenUrl) {
    auto pipeline = std::make_shared<network::HttpPipeline>(engine, logger);

    pipeline->addRequestInterceptor([](network::HttpRequest &request) {
        if (request.headers.find("X-Client-Framework") == request.headers.end()) {
            request.headers["X-Client-Framework"] = "UniCxx";
        }
    });

    pipeline->addInterceptor(std::make_shared<TokenInterceptor>(
        pipeline->engine(), std::move(tokenUrl), logger));

    if (logger) {
        pipeline->addResponseInterceptor(
            [logger](const network::HttpRequest &request, network::HttpResponse &response) {
                if (!response.isTransportOk()) {
                    logger->log(logger::LogLevel::Error, "BizHttp",
                                request.method + " " + request.url + " transport error: " +
                                    response.transportError);
                } else if (!response.isHttpSuccess()) {
                    logger->log(logger::LogLevel::Warn, "BizHttp",
                                request.method + " " + request.url + " HTTP " +
                                    std::to_string(response.statusCode));
                }
            });
    }

    return pipeline;
}

std::shared_ptr<network::HttpPipeline> defaultBizHttpPipeline() {
    std::lock_guard<std::mutex> lock(defaultBizPipelineMutex());
    auto &slot = defaultBizPipelineSlot();
    if (!slot) {
        slot = createBizHttpPipeline(network::defaultHttpEngine(), logger::defaultLogger());
    }
    return slot;
}

void setDefaultBizHttpPipeline(std::shared_ptr<network::HttpPipeline> pipeline) {
    std::lock_guard<std::mutex> lock(defaultBizPipelineMutex());
    defaultBizPipelineSlot() = std::move(pipeline);
}

}  // namespace unicxx::biz_network
