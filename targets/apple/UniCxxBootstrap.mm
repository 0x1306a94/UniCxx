#import "UniCxxBootstrap.h"

namespace unicxx::registry {
bool RegisterAllCppModules();
}

@implementation UCBootstrap

+ (BOOL)initializeRuntime {
    return unicxx::registry::RegisterAllCppModules() ? YES : NO;
}

@end
