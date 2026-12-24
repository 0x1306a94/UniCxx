#include "unicxx/network/http_engine.h"
#include "unicxx/network/platform/apple/UCHttpClient.h"
#include "unicxx/runtime/serial_queue.h"

#import <Foundation/Foundation.h>

#include <atomic>
#include <memory>
#include <mutex>
#include <unordered_map>

@implementation UCHttpRequest
- (instancetype)init {
    self = [super init];
    if (self) {
        _method = @"GET";
        _url = @"";
        _headers = @{};
        _timeoutMs = 15000;
    }
    return self;
}
@end

@implementation UCHttpResponse
- (instancetype)init {
    self = [super init];
    if (self) {
        _headers = @{};
    }
    return self;
}
@end

namespace unicxx::network {
namespace {

std::mutex &customClientMutex() {
    static std::mutex mutex;
    return mutex;
}

__strong id<UCHttpClient> gCustomClient = nil;

id<UCHttpClient> currentCustomClient() {
    std::lock_guard<std::mutex> lock(customClientMutex());
    return gCustomClient;
}

void setCustomClient(id<UCHttpClient> client) {
    std::lock_guard<std::mutex> lock(customClientMutex());
    gCustomClient = client;
}

class AppleHttpEngine final : public IHttpEngine,
                              public std::enable_shared_from_this<AppleHttpEngine> {
  public:
    ~AppleHttpEngine() override {
        NSURLSession *sessionToInvalidate = nil;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            sessionToInvalidate = session_;
            session_ = nil;
            urlTasks_.clear();
            customCalls_.clear();
        }
        [sessionToInvalidate invalidateAndCancel];
    }

    RequestId send(const HttpRequest &request, HttpCallback callback) override {
        id<UCHttpClient> customClient = currentCustomClient();
        if (customClient != nil) {
            return sendWithCustomClient(customClient, request, std::move(callback));
        }
        return sendWithUrlSession(request, std::move(callback));
    }

    void cancel(RequestId requestId) override {
        if (requestId == kInvalidRequestId) {
            return;
        }
        NSURLSessionDataTask *urlTask = nil;
        std::shared_ptr<CustomPending> customPending;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (auto it = urlTasks_.find(requestId); it != urlTasks_.end()) {
                urlTask = it->second;
                urlTasks_.erase(it);
            }
            if (auto it = customCalls_.find(requestId); it != customCalls_.end()) {
                customPending = it->second;
                customCalls_.erase(it);
            }
        }
        if (urlTask != nil) {
            [urlTask cancel];
        }
        if (customPending) {
            customPending->cancelled.store(true, std::memory_order_release);
            id<UCHttpCall> call = nil;
            {
                std::lock_guard<std::mutex> lock(customPending->mutex);
                call = customPending->call;
                customPending->call = nil;
            }
            [call cancel];
            if (!customPending->completed.exchange(true, std::memory_order_acq_rel)) {
                HttpCallback cb;
                {
                    std::lock_guard<std::mutex> lock(customPending->mutex);
                    cb = std::move(customPending->callback);
                }
                if (cb) {
                    ThreadPool::shared()->submit([fn = std::move(cb)]() mutable {
                        HttpResponse resp;
                        resp.transportError = "Request cancelled";
                        fn(std::move(resp));
                    });
                }
            }
        }
    }

  private:
    struct CustomPending {
        std::mutex mutex;
        id<UCHttpCall> call = nil;
        HttpCallback callback;
        std::atomic<bool> cancelled{false};
        std::atomic<bool> completed{false};
    };

    NSURLSession *ensureUrlSession() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (session_ == nil) {
            NSURLSessionConfiguration *config =
                [NSURLSessionConfiguration defaultSessionConfiguration];
            session_ = [NSURLSession sessionWithConfiguration:config];
        }
        return session_;
    }

    RequestId sendWithCustomClient(id<UCHttpClient> customClient,
                                   const HttpRequest &request,
                                   HttpCallback callback) {
        @autoreleasepool {
            UCHttpRequest *ucReq = [[UCHttpRequest alloc] init];
            ucReq.method = request.method.empty()
                ? @"GET"
                : [NSString stringWithUTF8String:request.method.c_str()];
            ucReq.url = [NSString stringWithUTF8String:request.url.c_str()] ?: @"";
            ucReq.timeoutMs = request.timeoutMs;
            if (!request.headers.empty()) {
                NSMutableDictionary<NSString *, NSString *> *headers =
                    [NSMutableDictionary dictionaryWithCapacity:request.headers.size()];
                for (const auto &[key, value] : request.headers) {
                    NSString *nsKey = [NSString stringWithUTF8String:key.c_str()];
                    NSString *nsVal = [NSString stringWithUTF8String:value.c_str()];
                    if (nsKey && nsVal) {
                        headers[nsKey] = nsVal;
                    }
                }
                ucReq.headers = headers;
            }
            if (!request.body.empty()) {
                ucReq.body = [NSData dataWithBytes:request.body.data() length:request.body.size()];
            }

            const RequestId requestId = nextId_.fetch_add(1, std::memory_order_relaxed);
            auto pending = std::make_shared<CustomPending>();
            pending->callback = std::move(callback);
            {
                std::lock_guard<std::mutex> lock(mutex_);
                customCalls_[requestId] = pending;
            }

            std::weak_ptr<AppleHttpEngine> weakSelf = weak_from_this();
            id<UCHttpCall> call = [customClient
                sendRequest:ucReq
                 completion:^(UCHttpResponse *response) {
                     if (pending->completed.exchange(true, std::memory_order_acq_rel)) {
                         return;
                     }
                     if (auto self = weakSelf.lock()) {
                         std::lock_guard<std::mutex> lock(self->mutex_);
                         self->customCalls_.erase(requestId);
                     }

                     HttpResponse result;
                     if (response == nil) {
                         result.transportError = "Empty UCHttpResponse";
                     } else {
                         result.statusCode = static_cast<int32_t>(response.statusCode);
                         if (response.transportError.UTF8String != nullptr) {
                             result.transportError = response.transportError.UTF8String;
                         }
                         if (response.body != nil && response.body.length > 0) {
                             result.body.assign(static_cast<const char *>(response.body.bytes),
                                                static_cast<size_t>(response.body.length));
                         }
                         if (response.headers != nil) {
                             for (id key in response.headers) {
                                 id val = response.headers[key];
                                 NSString *keyStr = [key description];
                                 NSString *valStr = [val description];
                                 if (keyStr.UTF8String && valStr.UTF8String) {
                                     result.headers[keyStr.UTF8String] = valStr.UTF8String;
                                 }
                             }
                         }
                     }

                     HttpCallback cb;
                     {
                         std::lock_guard<std::mutex> lock(pending->mutex);
                         cb = std::move(pending->callback);
                         pending->call = nil;
                     }
                     if (cb) {
                         cb(std::move(result));
                     }
                 }];

            bool shouldCancelNow = false;
            {
                std::lock_guard<std::mutex> lock(pending->mutex);
                if (pending->cancelled.load(std::memory_order_acquire)) {
                    shouldCancelNow = true;
                } else if (!pending->completed.load(std::memory_order_acquire)) {
                    pending->call = call;
                }
            }
            if (shouldCancelNow) {
                [call cancel];
            }
            return requestId;
        }
    }

    RequestId sendWithUrlSession(const HttpRequest &request, HttpCallback callback) {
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
            NSString *method = request.method.empty()
                ? @"GET"
                : [NSString stringWithUTF8String:request.method.c_str()];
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
                urlRequest.HTTPBody =
                    [NSData dataWithBytes:request.body.data() length:request.body.size()];
            }

            const RequestId requestId = nextId_.fetch_add(1, std::memory_order_relaxed);
            std::weak_ptr<AppleHttpEngine> weakSelf = weak_from_this();
            auto sharedCallback = std::make_shared<HttpCallback>(std::move(callback));

            NSURLSession *session = ensureUrlSession();
            NSURLSessionDataTask *task = [session
                dataTaskWithRequest:urlRequest
                  completionHandler:^(NSData *data, NSURLResponse *response, NSError *error) {
                      if (auto self = weakSelf.lock()) {
                          std::lock_guard<std::mutex> lock(self->mutex_);
                          self->urlTasks_.erase(requestId);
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
                              result.body.assign(static_cast<const char *>(data.bytes),
                                                 static_cast<size_t>(data.length));
                          }
                      }

                      if (*sharedCallback) {
                          (*sharedCallback)(std::move(result));
                      }
                  }];

            {
                std::lock_guard<std::mutex> lock(mutex_);
                urlTasks_[requestId] = task;
            }
            [task resume];
            return requestId;
        }
    }

    NSURLSession *session_ = nil;
    std::atomic<RequestId> nextId_{1};
    std::mutex mutex_;
    std::unordered_map<RequestId, NSURLSessionDataTask *> urlTasks_;
    std::unordered_map<RequestId, std::shared_ptr<CustomPending>> customCalls_;
};

}  // namespace

std::shared_ptr<IHttpEngine> createPlatformHttpEngine() {
    return std::make_shared<AppleHttpEngine>();
}

}  // namespace unicxx::network

@implementation UCHttpEngine

+ (void)setHttpClient:(nullable id<UCHttpClient>)client {
    unicxx::network::setCustomClient(client);
}

@end
