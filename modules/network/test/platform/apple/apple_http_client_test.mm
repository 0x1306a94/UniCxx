#include "unicxx/network/http_engine.h"
#include "unicxx/network/platform/apple/UCHttpClient.h"

#import <Foundation/Foundation.h>
#include <gtest/gtest.h>

#include <atomic>
#include <future>
#include <string>

@interface MockUCHttpCall : NSObject <UCHttpCall>
@property(nonatomic, assign) BOOL cancelled;
@end

@implementation MockUCHttpCall
- (void)cancel {
    self.cancelled = YES;
}
@end

@interface MockUCHttpClient : NSObject <UCHttpClient>
@property(nonatomic, strong) UCHttpRequest *lastRequest;
@property(nonatomic, strong) MockUCHttpCall *lastCall;
@property(nonatomic, assign) BOOL autoRespond;
@end

@implementation MockUCHttpClient
- (instancetype)init {
    self = [super init];
    if (self) {
        _autoRespond = YES;
    }
    return self;
}

- (id<UCHttpCall>)sendRequest:(UCHttpRequest *)request
                   completion:(void (^)(UCHttpResponse *response))completion {
    self.lastRequest = request;
    MockUCHttpCall *call = [[MockUCHttpCall alloc] init];
    self.lastCall = call;

    if (self.autoRespond) {
        UCHttpResponse *resp = [[UCHttpResponse alloc] init];
        resp.statusCode = 201;
        resp.headers = @{@"X-Mock" : @"apple"};
        resp.body = [@"{\"ok\":true}" dataUsingEncoding:NSUTF8StringEncoding];
        completion(resp);
        // Second completion call should be safely ignored.
        completion(resp);
    }
    return call;
}
@end

namespace unicxx::network {
namespace {

TEST(AppleHttpClientTest, CustomUCHttpClientInterceptsAndCancels) {
    MockUCHttpClient *mockClient = [[MockUCHttpClient alloc] init];
    [UCHttpEngine setHttpClient:mockClient];

    auto engine = createPlatformHttpEngine();
    HttpRequest req;
    req.method = "POST";
    req.url = "https://example.test/api";
    req.headers["Content-Type"] = "application/json";
    req.body = "{\"a\":1}";
    req.timeoutMs = 5000;

    std::atomic<int> callCount{0};
    HttpResponse got;
    engine->send(req, [&](HttpResponse resp) {
        ++callCount;
        got = std::move(resp);
    });

    EXPECT_EQ(callCount.load(), 1);
    EXPECT_EQ(got.statusCode, 201);
    EXPECT_EQ(got.body, "{\"ok\":true}");
    EXPECT_EQ(got.headers["X-Mock"], "apple");
    ASSERT_NE(mockClient.lastRequest, nil);
    EXPECT_STREQ(mockClient.lastRequest.method.UTF8String, "POST");
    EXPECT_STREQ(mockClient.lastRequest.url.UTF8String, "https://example.test/api");
    EXPECT_EQ(mockClient.lastRequest.timeoutMs, 5000);

    // Verify cancel path triggers both ObjC cancel and C++ callback completion.
    mockClient.autoRespond = NO;
    std::promise<HttpResponse> cancelPromise;
    auto cancelFuture = cancelPromise.get_future();
    RequestId id = engine->send(req, [&](HttpResponse resp) {
        cancelPromise.set_value(std::move(resp));
    });
    engine->cancel(id);
    EXPECT_TRUE(mockClient.lastCall.cancelled);
    HttpResponse cancelledResp = cancelFuture.get();
    EXPECT_FALSE(cancelledResp.isTransportOk());

    // Restore default NSURLSession engine.
    [UCHttpEngine setHttpClient:nil];
}

}  // namespace
}  // namespace unicxx::network
