#include "unicxx/network/http_engine.h"

#import <Foundation/Foundation.h>

#include <atomic>
#include <mutex>
#include <unordered_map>

namespace unicxx::network {
namespace {

class AppleHttpEngine final : public IHttpEngine,
                              public std::enable_shared_from_this<AppleHttpEngine> {
  public:
    AppleHttpEngine() {
        NSURLSessionConfiguration *config = [NSURLSessionConfiguration defaultSessionConfiguration];
        session_ = [NSURLSession sessionWithConfiguration:config];
    }

    ~AppleHttpEngine() override {
        [session_ invalidateAndCancel];
    }

    RequestId send(const HttpRequest &request, HttpCallback callback) override {
        @autoreleasepool {
            NSString *urlString = [NSString stringWithUTF8String:request.url.c_str()];
            NSURL *url = urlString ? [NSURL URLWithString:urlString] : nil;
            if (!url) {
                if (callback) {
                    HttpResponse resp;
                    resp.transportError = "Invalid URL: " + request.url;
                    callback(std::move(resp));
                }
                return kInvalidRequestId;
            }

            NSMutableURLRequest *urlRequest = [NSMutableURLRequest requestWithURL:url];
            NSString *method = request.method.empty() ? @"GET" : [NSString stringWithUTF8String:request.method.c_str()];
            urlRequest.HTTPMethod = method;
            if (request.timeoutMs > 0) {
                urlRequest.timeoutInterval = static_cast<NSTimeInterval>(request.timeoutMs) / 1000.0;
            }
            for (const auto &[key, value] : request.headers) {
                NSString *nsKey = [NSString stringWithUTF8String:key.c_str()];
                NSString *nsValue = [NSString stringWithUTF8String:value.c_str()];
                if (nsKey && nsValue) {
                    [urlRequest setValue:nsValue forHTTPHeaderField:nsKey];
                }
            }

            if (!request.body.empty()) {
                urlRequest.HTTPBody = [NSData dataWithBytes:request.body.data() length:request.body.size()];
            }

            const RequestId requestId = nextId_.fetch_add(1, std::memory_order_relaxed);
            std::weak_ptr<AppleHttpEngine> weakSelf = weak_from_this();
            auto sharedCallback = std::make_shared<HttpCallback>(std::move(callback));

            NSURLSessionDataTask *task = [session_ dataTaskWithRequest:urlRequest completionHandler:^(NSData *data, NSURLResponse *response, NSError *error) {
                if (auto self = weakSelf.lock()) {
                    std::lock_guard<std::mutex> lock(self->mutex_);
                    self->tasks_.erase(requestId);
                }

                HttpResponse result;
                if (error) {
                    const char *desc = error.localizedDescription.UTF8String;
                    result.transportError = desc ? desc : "NSURLSession transport error";
                } else {
                    if ([response isKindOfClass:[NSHTTPURLResponse class]]) {
                        NSHTTPURLResponse *httpResp = (NSHTTPURLResponse *)response;
                        result.statusCode = static_cast<int32_t>(httpResp.statusCode);
                        NSDictionary *headers = httpResp.allHeaderFields;
                        for (id key in headers) {
                            id val = headers[key];
                            NSString *keyStr = [key description];
                            NSString *valStr = [val description];
                            if (keyStr.UTF8String && valStr.UTF8String) {
                                result.headers[keyStr.UTF8String] = valStr.UTF8String;
                            }
                        }
                    }
                    if (data && data.length > 0) {
                        result.body.assign(static_cast<const char *>(data.bytes), static_cast<size_t>(data.length));
                    }
                }

                if (*sharedCallback) {
                    (*sharedCallback)(std::move(result));
                }
            }];

            {
                std::lock_guard<std::mutex> lock(mutex_);
                tasks_[requestId] = task;
            }
            [task resume];
            return requestId;
        }
    }

    void cancel(RequestId requestId) override {
        NSURLSessionDataTask *task = nil;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            auto it = tasks_.find(requestId);
            if (it != tasks_.end()) {
                task = it->second;
                tasks_.erase(it);
            }
        }
        [task cancel];
    }

  private:
    NSURLSession *session_ = nil;
    std::atomic<RequestId> nextId_{1};
    std::mutex mutex_;
    std::unordered_map<RequestId, NSURLSessionDataTask *> tasks_;
};

}  // namespace

std::shared_ptr<IHttpEngine> createPlatformHttpEngine() {
    return std::make_shared<AppleHttpEngine>();
}

}  // namespace unicxx::network
