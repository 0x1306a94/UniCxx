#pragma once

#include "unicxx/runtime/result.h"

#include <mutex>
#include <string>
#include <unordered_map>

namespace unicxx::storage {

constexpr int32_t kStorageNotFoundCode = 404;

class ISecureStorage {
  public:
    virtual ~ISecureStorage() = default;
    virtual Result<std::string> get(const std::string &key) = 0;
    virtual Result<void> set(const std::string &key, const std::string &value) = 0;
    virtual Result<void> remove(const std::string &key) = 0;
};

class MemorySecureStorage final : public ISecureStorage {
  public:
    Result<std::string> get(const std::string &key) override;
    Result<void> set(const std::string &key, const std::string &value) override;
    Result<void> remove(const std::string &key) override;

  private:
    std::mutex mutex_;
    std::unordered_map<std::string, std::string> entries_;
};

}  // namespace unicxx::storage
