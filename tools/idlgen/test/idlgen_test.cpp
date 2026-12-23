#include "generator.h"
#include "parser.h"

#include <gtest/gtest.h>

namespace unicxx::idl {
namespace {

constexpr const char *kSampleIdl = R"(
// Sample module
module order;
namespace unicxx::mod::order;
objc_prefix UCOrder;
java_package io.unicxx.order;

enum OrderAction {
  PAY,
  CANCEL,
  CONFIRM_RECEIPT,
}

struct OrderSummary {
  order_id: string;
  title: string;
  price_text: string;
  status: i32;
  actions: list<OrderAction>;
}

struct OrderListState {
  items: list<OrderSummary>;
  is_refreshing: bool;
  error_message: optional<string>;
}

callback OrderListObserver {
  @main on_state_changed(state: OrderListState);
}

interface OrderListStore {
  subscribe(observer: OrderListObserver);
  refresh();
  load_more();
  destroy();
}
)";

TEST(IdlGenTest, ParsesValidIdlAndGeneratesAllTargets) {
    auto parsed = parseIdl(kSampleIdl);
    ASSERT_TRUE(parsed.ok()) << parsed.error;
    EXPECT_EQ(parsed.module.moduleName, "order");
    EXPECT_EQ(parsed.module.cppNamespace, "unicxx::mod::order");
    EXPECT_EQ(parsed.module.objcPrefix, "UCOrder");
    EXPECT_EQ(parsed.module.javaPackage, "io.unicxx.order");
    ASSERT_EQ(parsed.module.enums.size(), 1u);
    ASSERT_EQ(parsed.module.structs.size(), 2u);
    ASSERT_EQ(parsed.module.callbacks.size(), 1u);
    ASSERT_EQ(parsed.module.interfaces.size(), 1u);
    EXPECT_EQ(parsed.module.callbacks[0].methods[0].thread, CallbackThread::Main);

    auto cppFiles = createCppGenerator()->generate(parsed.module);
    ASSERT_EQ(cppFiles.size(), 2u);
    EXPECT_NE(cppFiles[0].content.find("enum class OrderAction : int32_t"), std::string::npos);
    EXPECT_NE(cppFiles[1].content.find("virtual void loadMore() = 0;"), std::string::npos);

    auto androidFiles = createAndroidGenerator()->generate(parsed.module);
    ASSERT_EQ(androidFiles.size(), 2u);
    EXPECT_NE(androidFiles[0].content.find("package io.unicxx.order"), std::string::npos);
    EXPECT_NE(androidFiles[1].content.find("RegisterOrderJni"), std::string::npos);

    auto appleFiles = createAppleGenerator()->generate(parsed.module);
    ASSERT_EQ(appleFiles.size(), 2u);
    EXPECT_NE(appleFiles[0].content.find("@interface UCOrderSummary : NSObject"), std::string::npos);
    EXPECT_NE(appleFiles[1].content.find("dispatchToMainQueue"), std::string::npos);

    auto harmonyFiles = createHarmonyGenerator()->generate(parsed.module);
    ASSERT_EQ(harmonyFiles.size(), 2u);
    EXPECT_NE(harmonyFiles[0].content.find("export interface OrderSummary"), std::string::npos);
    EXPECT_NE(harmonyFiles[1].content.find("RegisterOrderNapi"), std::string::npos);
}

TEST(IdlGenTest, RejectsUnknownTypeWithLineInfo) {
    constexpr const char *kBadIdl = R"(
module demo;
struct Bad {
  item: UnknownType;
}
)";
    auto parsed = parseIdl(kBadIdl);
    EXPECT_FALSE(parsed.ok());
    EXPECT_NE(parsed.error.find("line 4:"), std::string::npos);
    EXPECT_NE(parsed.error.find("UnknownType"), std::string::npos);
}

TEST(IdlGenTest, RejectsNonStringMapKey) {
    constexpr const char *kBadMapIdl = R"(
module demo;
struct BadMap {
  entries: map<i32, string>;
}
)";
    auto parsed = parseIdl(kBadMapIdl);
    EXPECT_FALSE(parsed.ok());
    EXPECT_NE(parsed.error.find("map key type must be 'string'"), std::string::npos);
}

}  // namespace
}  // namespace unicxx::idl
