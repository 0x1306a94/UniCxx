#pragma once

#include "unicxx/biz_network/token_interceptor.h"
#include "unicxx/network/http_pipeline.h"
#include "unicxx/runtime/result.h"

#include <memory>
#include <string>

namespace unicxx::logger {
class ILogger;
}

namespace unicxx::biz_network {

std::shared_ptr<network::HttpPipeline> createBizHttpPipeline(
    std::shared_ptr<network::IHttpEngine> engine,
    std::shared_ptr<logger::ILogger> logger = nullptr,
    std::string tokenUrl = kDefaultTokenUrl);

std::shared_ptr<network::HttpPipeline> defaultBizHttpPipeline();
void setDefaultBizHttpPipeline(std::shared_ptr<network::HttpPipeline> pipeline);

inline network::HttpRequest makeJsonPostRequest(const std::string &url, std::string jsonBody) {
    network::HttpRequest request;
    request.method = "POST";
    request.url = url;
    request.headers["Content-Type"] = "application/json";
    request.body = std::move(jsonBody);
    return request;
}

template <typename Parser>
auto parseHttpJsonResponse(const network::HttpResponse &response, Parser &&parser)
    -> decltype(parser(response.body)) {
    using ResultType = decltype(parser(response.body));
    if (!response.isTransportOk()) {
        return ResultType::err(BizError{-1, response.transportError});
    }
    if (!response.isHttpSuccess()) {
        return ResultType::err(
            BizError{response.statusCode, "HTTP " + std::to_string(response.statusCode)});
    }
    return parser(response.body);
}

}  // namespace unicxx::biz_network
