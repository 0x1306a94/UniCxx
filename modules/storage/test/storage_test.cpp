#include "unicxx/storage/secure_storage.h"

#include <gtest/gtest.h>

namespace unicxx::storage {
namespace {

TEST(StorageModuleTest, SetGetAndRemove) {
    MemorySecureStorage storage;
    EXPECT_TRUE(storage.get("token").isErr());
    EXPECT_EQ(storage.get("token").error().code, kStorageNotFoundCode);

    ASSERT_TRUE(storage.set("token", "secret-123").isOk());
    auto loaded = storage.get("token");
    ASSERT_TRUE(loaded.isOk());
    EXPECT_EQ(loaded.value(), "secret-123");

    ASSERT_TRUE(storage.remove("token").isOk());
    EXPECT_TRUE(storage.get("token").isErr());
}

}  // namespace
}  // namespace unicxx::storage
