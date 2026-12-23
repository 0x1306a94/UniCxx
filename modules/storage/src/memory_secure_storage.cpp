#include "unicxx/storage/secure_storage.h"

namespace unicxx::storage {

Result<std::string> MemorySecureStorage::get(const std::string &key) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = entries_.find(key);
    if (it == entries_.end()) {
        return Result<std::string>::err(BizError{kStorageNotFoundCode, "Key not found: " + key});
    }
    return Result<std::string>::ok(it->second);
}

Result<void> MemorySecureStorage::set(const std::string &key, const std::string &value) {
    std::lock_guard<std::mutex> lock(mutex_);
    entries_[key] = value;
    return Result<void>::ok();
}

Result<void> MemorySecureStorage::remove(const std::string &key) {
    std::lock_guard<std::mutex> lock(mutex_);
    entries_.erase(key);
    return Result<void>::ok();
}

}  // namespace unicxx::storage
