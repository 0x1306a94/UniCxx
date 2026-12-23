#pragma once

#import <Foundation/Foundation.h>
#import <dispatch/dispatch.h>

#include <cstdint>
#include <string>
#include <vector>

namespace unicxx::bridge {

inline NSString *toNSString(const std::string &value) {
    return [[NSString alloc] initWithBytes:value.data() length:value.size() encoding:NSUTF8StringEncoding] ?: @"";
}

inline std::string fromNSString(NSString *value) {
    if (value == nil) {
        return {};
    }
    const char *utf8 = [value UTF8String];
    return utf8 != nullptr ? std::string(utf8) : std::string{};
}

inline NSData *toNSData(const std::vector<uint8_t> &value) {
    if (value.empty()) {
        return [NSData data];
    }
    return [NSData dataWithBytes:value.data() length:value.size()];
}

inline std::vector<uint8_t> fromNSData(NSData *value) {
    if (value == nil || value.length == 0) {
        return {};
    }
    const auto *bytes = static_cast<const uint8_t *>(value.bytes);
    return std::vector<uint8_t>(bytes, bytes + value.length);
}

inline void dispatchToMainQueue(dispatch_block_t block) {
    if (block == nil) {
        return;
    }
    if ([NSThread isMainThread]) {
        block();
    } else {
        dispatch_async(dispatch_get_main_queue(), block);
    }
}

}  // namespace unicxx::bridge
