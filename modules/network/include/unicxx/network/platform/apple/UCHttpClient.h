#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

__attribute__((visibility("default")))
@interface UCHttpRequest : NSObject

@property(nonatomic, copy) NSString *method;
@property(nonatomic, copy) NSString *url;
@property(nonatomic, copy) NSDictionary<NSString *, NSString *> *headers;
@property(nonatomic, strong, nullable) NSData *body;
@property(nonatomic, assign) NSInteger timeoutMs;

@end

__attribute__((visibility("default")))
@interface UCHttpResponse : NSObject

@property(nonatomic, assign) NSInteger statusCode;
@property(nonatomic, copy) NSDictionary<NSString *, NSString *> *headers;
@property(nonatomic, strong, nullable) NSData *body;
@property(nonatomic, copy, nullable) NSString *transportError;

@end

@protocol UCHttpCall <NSObject>
- (void)cancel;
@end

@protocol UCHttpClient <NSObject>
- (id<UCHttpCall>)sendRequest:(UCHttpRequest *)request
                   completion:(void (^)(UCHttpResponse *response))completion;
@end

__attribute__((visibility("default")))
@interface UCHttpEngine : NSObject

/// Inject a custom HTTP client (e.g. Alamofire or a custom NSURLSession wrapper).
/// Pass nil to restore the default NSURLSession implementation.
+ (void)setHttpClient:(nullable id<UCHttpClient>)client;

@end

NS_ASSUME_NONNULL_END
