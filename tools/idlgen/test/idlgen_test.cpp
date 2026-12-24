#include "generator.h"
#include "parser.h"

#include <gtest/gtest.h>

#include <unordered_map>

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

std::unordered_map<std::string, std::string> indexByPath(const std::vector<GeneratedFile> &files) {
    std::unordered_map<std::string, std::string> map;
    for (const auto &f : files) {
        map[f.relativePath] = f.content;
    }
    return map;
}

TEST(IdlGenTest, ParsesValidIdlAndSplitsGeneratedFilesPerType) {
    auto parsed = parseIdl(kSampleIdl);
    ASSERT_TRUE(parsed.ok()) << parsed.error;
    EXPECT_EQ(parsed.module.moduleName, "order");
    EXPECT_EQ(parsed.module.cppNamespace, "unicxx::mod::order");
    EXPECT_EQ(parsed.module.objcPrefix, "UCOrder");
    EXPECT_EQ(parsed.module.javaPackage, "io.unicxx.order");
    EXPECT_EQ(parsed.module.callbacks[0].methods[0].thread, CallbackThread::Main);

    // C++: 1 enum + 2 structs + 1 callback + 1 interface + 1 umbrella
    auto cppMap = indexByPath(createCppGenerator()->generate(parsed.module));
    ASSERT_EQ(cppMap.size(), 6u);
    ASSERT_TRUE(cppMap.contains("cpp/order/order_action.h"));
    ASSERT_TRUE(cppMap.contains("cpp/order/order_summary.h"));
    ASSERT_TRUE(cppMap.contains("cpp/order/order_list_state.h"));
    ASSERT_TRUE(cppMap.contains("cpp/order/order_list_observer.h"));
    ASSERT_TRUE(cppMap.contains("cpp/order/order_list_store.h"));
    ASSERT_TRUE(cppMap.contains("cpp/order/order.h"));
    EXPECT_NE(cppMap["cpp/order/order_action.h"].find("enum class OrderAction : int32_t"),
              std::string::npos);
    EXPECT_NE(cppMap["cpp/order/order_list_observer.h"].find("struct OrderListState;"),
              std::string::npos);
    EXPECT_EQ(
        cppMap["cpp/order/order_list_observer.h"].find("#include \"order/order_list_state.h\""),
        std::string::npos);
    EXPECT_NE(cppMap["cpp/order/order_list_store.h"].find("class OrderListObserver;"),
              std::string::npos);
    EXPECT_EQ(
        cppMap["cpp/order/order_list_store.h"].find("#include \"order/order_list_observer.h\""),
        std::string::npos);
    EXPECT_NE(cppMap["cpp/order/order_list_store.h"].find("virtual void loadMore() = 0;"),
              std::string::npos);

    // Android: 5 Kotlin files under package path + 1 interface JNI + 1 module JNI register
    auto androidMap = indexByPath(createAndroidGenerator()->generate(parsed.module));
    ASSERT_EQ(androidMap.size(), 7u);
    ASSERT_TRUE(androidMap.contains("android/io/unicxx/order/OrderAction.kt"));
    ASSERT_TRUE(androidMap.contains("android/io/unicxx/order/OrderSummary.kt"));
    ASSERT_TRUE(androidMap.contains("android/io/unicxx/order/OrderListState.kt"));
    ASSERT_TRUE(androidMap.contains("android/io/unicxx/order/OrderListObserver.kt"));
    ASSERT_TRUE(androidMap.contains("android/io/unicxx/order/OrderListStore.kt"));
    ASSERT_TRUE(androidMap.contains("android/jni/order_list_store_jni.cpp"));
    ASSERT_TRUE(androidMap.contains("android/jni/order_jni_register.cpp"));
    EXPECT_NE(androidMap["android/io/unicxx/order/OrderSummary.kt"].find("package io.unicxx.order"),
              std::string::npos);
    EXPECT_NE(androidMap["android/io/unicxx/order/OrderListStore.kt"].find(": AutoCloseable"),
              std::string::npos);
    EXPECT_NE(androidMap["android/io/unicxx/order/OrderListStore.kt"].find("override fun close()"),
              std::string::npos);
    EXPECT_NE(androidMap["android/jni/order_list_store_jni.cpp"].find("nativeDispose"),
              std::string::npos);
    EXPECT_NE(androidMap["android/jni/order_list_store_jni.cpp"].find("fromJavaOrderListObserver"),
              std::string::npos);
    EXPECT_NE(androidMap["android/jni/order_jni_register.cpp"].find("RegisterOrderJni"),
              std::string::npos);
    EXPECT_NE(androidMap["android/jni/order_jni_register.cpp"].find("class JniOrderListObserver"),
              std::string::npos);
    EXPECT_NE(androidMap["android/jni/order_jni_register.cpp"].find("toJavaOrderListState"),
              std::string::npos);
    EXPECT_NE(androidMap["android/jni/order_jni_register.cpp"].find("\"isRefreshing\""),
              std::string::npos);

    auto androidKotlinMap = indexByPath(createAndroidKotlinGenerator()->generate(parsed.module));
    ASSERT_EQ(androidKotlinMap.size(), 5u);
    ASSERT_TRUE(androidKotlinMap.contains("io/unicxx/order/OrderAction.kt"));
    ASSERT_TRUE(androidKotlinMap.contains("io/unicxx/order/OrderListStore.kt"));

    auto androidJniMap = indexByPath(createAndroidJniGenerator()->generate(parsed.module));
    ASSERT_EQ(androidJniMap.size(), 2u);
    ASSERT_TRUE(androidJniMap.contains("android/jni/order_list_store_jni.cpp"));
    ASSERT_TRUE(androidJniMap.contains("android/jni/order_jni_register.cpp"));

    // Apple: under apple/unicxx/<module>/
    auto appleMap = indexByPath(createAppleGenerator()->generate(parsed.module));
    ASSERT_EQ(appleMap.size(), 11u);
    ASSERT_TRUE(appleMap.contains("apple/unicxx/order/UCOrderAction.h"));
    ASSERT_TRUE(appleMap.contains("apple/unicxx/order/UCOrderSummary.h"));
    ASSERT_TRUE(appleMap.contains("apple/unicxx/order/UCOrderSummary.mm"));
    ASSERT_TRUE(appleMap.contains("apple/unicxx/order/UCOrderListState.h"));
    ASSERT_TRUE(appleMap.contains("apple/unicxx/order/UCOrderListState.mm"));
    ASSERT_TRUE(appleMap.contains("apple/unicxx/order/UCOrderListObserver.h"));
    ASSERT_TRUE(appleMap.contains("apple/unicxx/order/UCOrderListObserverAdapter.mm"));
    ASSERT_TRUE(appleMap.contains("apple/unicxx/order/UCOrderListStore.h"));
    ASSERT_TRUE(appleMap.contains("apple/unicxx/order/UCOrderListStore.mm"));
    ASSERT_TRUE(appleMap.contains("apple/unicxx/order/UCOrderTypesPrivate.h"));
    ASSERT_TRUE(appleMap.contains("apple/unicxx/order/UCOrder.h"));
    EXPECT_NE(appleMap["apple/unicxx/order/UCOrderListState.h"].find("@class UCOrderSummary;"),
              std::string::npos);
    EXPECT_EQ(appleMap["apple/unicxx/order/UCOrderListState.h"].find("#import \"UCOrderSummary.h\""),
              std::string::npos);
    EXPECT_NE(appleMap["apple/unicxx/order/UCOrderListStore.h"].find("@protocol UCOrderListObserver;"),
              std::string::npos);
    EXPECT_EQ(appleMap["apple/unicxx/order/UCOrderListStore.h"].find("#import \"UCOrderListObserver.h\""),
              std::string::npos);
    EXPECT_NE(appleMap["apple/unicxx/order/UCOrderListStore.h"].find("visibility(\"default\")"),
              std::string::npos);
    EXPECT_NE(appleMap["apple/unicxx/order/UCOrderListObserverAdapter.mm"].find("dispatchToMainQueue"),
              std::string::npos);

    // Harmony: Index.d.ts + types_napi.h + enums + 2 structs + 1 callback adapter + 1 interface + register
    auto harmonyMap = indexByPath(createHarmonyGenerator()->generate(parsed.module));
    ASSERT_EQ(harmonyMap.size(), 8u);
    ASSERT_TRUE(
        harmonyMap.contains("harmony/libunicxx/src/main/cpp/types/libunicxx/generated/Index.d.ts"));
    ASSERT_TRUE(harmonyMap.contains("harmony/libunicxx/src/main/cpp/napi/order_types_napi.h"));
    ASSERT_TRUE(harmonyMap.contains("harmony/libunicxx/src/main/cpp/napi/order_enums_napi.cpp"));
    ASSERT_TRUE(harmonyMap.contains("harmony/libunicxx/src/main/cpp/napi/order_summary_napi.cpp"));
    ASSERT_TRUE(harmonyMap.contains("harmony/libunicxx/src/main/cpp/napi/order_list_state_napi.cpp"));
    ASSERT_TRUE(
        harmonyMap.contains("harmony/libunicxx/src/main/cpp/napi/order_list_observer_adapter_napi.cpp"));
    ASSERT_TRUE(harmonyMap.contains("harmony/libunicxx/src/main/cpp/napi/order_list_store_napi.cpp"));
    ASSERT_TRUE(harmonyMap.contains("harmony/libunicxx/src/main/cpp/napi/order_napi_register.cpp"));
    const auto &dts =
        harmonyMap["harmony/libunicxx/src/main/cpp/types/libunicxx/generated/Index.d.ts"];
    EXPECT_NE(dts.find("export declare namespace unicxx"), std::string::npos);
    EXPECT_NE(dts.find("export namespace order"), std::string::npos);
    EXPECT_NE(dts.find("export enum OrderAction"), std::string::npos);
    EXPECT_NE(dts.find("export interface OrderSummary"), std::string::npos);
    EXPECT_NE(dts.find("export class OrderListStore"), std::string::npos);
    EXPECT_NE(dts.find("dispose(): void;"), std::string::npos);
    EXPECT_NE(harmonyMap["harmony/libunicxx/src/main/cpp/napi/order_list_store_napi.cpp"].find(
                  "Method_Dispose"),
              std::string::npos);
    EXPECT_NE(harmonyMap["harmony/libunicxx/src/main/cpp/napi/order_list_store_napi.cpp"].find(
                  "napi_define_class"),
              std::string::npos);
    EXPECT_NE(harmonyMap["harmony/libunicxx/src/main/cpp/napi/order_list_observer_adapter_napi.cpp"]
                  .find("napi_create_threadsafe_function"),
              std::string::npos);
    EXPECT_NE(harmonyMap["harmony/libunicxx/src/main/cpp/napi/order_napi_register.cpp"].find(
                  "napi_set_named_property(env, unicxxExports, \"order\", moduleExports)"),
              std::string::npos);
}

TEST(IdlGenTest, SupportsDefaultAndCustomInitAcrossTargets) {
    // 1. Default init (no init declared in IDL)
    auto defaultParsed = parseIdl(kSampleIdl);
    ASSERT_TRUE(defaultParsed.ok()) << defaultParsed.error;

    auto cppDefault = indexByPath(createCppGenerator()->generate(defaultParsed.module));
    EXPECT_NE(cppDefault["cpp/order/order_list_store.h"].find(
                  "static std::shared_ptr<OrderListStore> create();"),
              std::string::npos);

    auto appleDefault = indexByPath(createAppleGenerator()->generate(defaultParsed.module));
    EXPECT_NE(appleDefault["apple/unicxx/order/UCOrderListStore.h"].find("- (instancetype)init;"),
              std::string::npos);
    EXPECT_EQ(appleDefault["apple/unicxx/order/UCOrderListStore.h"].find("NS_UNAVAILABLE"),
              std::string::npos);
    EXPECT_NE(appleDefault["apple/unicxx/order/UCOrderListStore.mm"].find(
                  "unicxx::mod::order::OrderListStore::create()"),
              std::string::npos);

    auto androidDefault = indexByPath(createAndroidGenerator()->generate(defaultParsed.module));
    EXPECT_NE(androidDefault["android/io/unicxx/order/OrderListStore.kt"].find(
                  "constructor() : this(nativeCreate())"),
              std::string::npos);

    auto harmonyDefault = indexByPath(createHarmonyGenerator()->generate(defaultParsed.module));
    EXPECT_NE(
        harmonyDefault["harmony/libunicxx/src/main/cpp/types/libunicxx/generated/Index.d.ts"].find(
            "constructor();"),
        std::string::npos);

    // 2. Custom parameterized init declared in IDL
    constexpr const char *kCustomInitIdl = R"(
module demo;
namespace unicxx::mod::demo;
objc_prefix UCDemo;
java_package io.unicxx.demo;

interface DemoStore {
  init(page_size: i32, tag: string);
  refresh();
}
)";
    auto customParsed = parseIdl(kCustomInitIdl);
    ASSERT_TRUE(customParsed.ok()) << customParsed.error;

    auto cppCustom = indexByPath(createCppGenerator()->generate(customParsed.module));
    EXPECT_NE(cppCustom["cpp/demo/demo_store.h"].find(
                  "static std::shared_ptr<DemoStore> create(int32_t pageSize, const std::string& tag);"),
              std::string::npos);

    auto appleCustom = indexByPath(createAppleGenerator()->generate(customParsed.module));
    EXPECT_NE(appleCustom["apple/unicxx/demo/UCDemoStore.h"].find("- (instancetype)init NS_UNAVAILABLE;"),
              std::string::npos);
    EXPECT_NE(appleCustom["apple/unicxx/demo/UCDemoStore.h"].find(
                  "- (instancetype)initWithPageSize:(int32_t)pageSize tag:(NSString *)tag;"),
              std::string::npos);

    auto androidCustom = indexByPath(createAndroidGenerator()->generate(customParsed.module));
    EXPECT_NE(androidCustom["android/io/unicxx/demo/DemoStore.kt"].find(
                  "constructor(pageSize: Int, tag: String) : this(nativeCreate(pageSize, tag))"),
              std::string::npos);

    auto harmonyCustom = indexByPath(createHarmonyGenerator()->generate(customParsed.module));
    EXPECT_NE(
        harmonyCustom["harmony/libunicxx/src/main/cpp/types/libunicxx/generated/Index.d.ts"].find(
            "constructor(pageSize: number, tag: string);"),
        std::string::npos);

    // 3. Reject invalid init declarations
    constexpr const char *kInitReturnIdl = R"(
module demo;
interface BadStore {
  init() -> i32;
}
)";
    auto badReturn = parseIdl(kInitReturnIdl);
    EXPECT_FALSE(badReturn.ok());
    EXPECT_NE(badReturn.error.find("init cannot declare a return type"), std::string::npos);

    constexpr const char *kDupInitIdl = R"(
module demo;
interface BadStore {
  init();
  init(x: i32);
}
)";
    auto dupInit = parseIdl(kDupInitIdl);
    EXPECT_FALSE(dupInit.ok());
    EXPECT_NE(dupInit.error.find("duplicate init declaration"), std::string::npos);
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

TEST(IdlGenTest, GeneratesStringOnlyJsonCodeAndSkipsInternalOnPlatforms) {
    constexpr const char *kJsonIdl = R"(
module pay;
namespace unicxx::mod::pay;
objc_prefix UCPay;
java_package io.unicxx.pay;

@json(string)
enum PayStatus {
  PENDING,
  @json("paid_ok")
  PAID,
}

@json
struct PayItem {
  @json("itemId")
  item_id: string;
  amount_cents: i64;
  status: PayStatus;
}

@internal @json
struct PayApiResponse {
  items: list<PayItem>;
  note: optional<string>;
  extra: map<string, i32>;
}

interface PayService {
  refresh();
}
)";
    auto parsed = parseIdl(kJsonIdl);
    ASSERT_TRUE(parsed.ok()) << parsed.error;
    ASSERT_EQ(parsed.module.enums.size(), 1u);
    EXPECT_TRUE(parsed.module.enums[0].json);
    EXPECT_FALSE(parsed.module.enums[0].internal);
    EXPECT_EQ(parsed.module.enums[0].values[1].jsonName, "paid_ok");
    ASSERT_EQ(parsed.module.structs.size(), 2u);
    EXPECT_TRUE(parsed.module.structs[0].json);
    EXPECT_FALSE(parsed.module.structs[0].internal);
    EXPECT_EQ(parsed.module.structs[0].fields[0].jsonName, "itemId");
    EXPECT_TRUE(parsed.module.structs[1].json);
    EXPECT_TRUE(parsed.module.structs[1].internal);

    auto cppMap = indexByPath(createCppGenerator()->generate(parsed.module));
    EXPECT_FALSE(cppMap.contains("cpp/pay/pay_json.h"));
    ASSERT_TRUE(cppMap.contains("cpp/pay/pay_json.cpp"));
    ASSERT_TRUE(cppMap.contains("cpp/pay/pay_api_response.h"));

    // JSON entry points live on @json structs; headers never include yyjson
    const auto &itemHeader = cppMap["cpp/pay/pay_item.h"];
    EXPECT_EQ(itemHeader.find("yyjson.h"), std::string::npos);
    EXPECT_NE(itemHeader.find("static unicxx::Result<PayItem> fromJson(std::string_view text);"),
              std::string::npos);
    EXPECT_NE(itemHeader.find("std::string toJson() const;"), std::string::npos);
    EXPECT_NE(cppMap["cpp/pay/pay_api_response.h"].find("fromJson(std::string_view text)"),
              std::string::npos);
    EXPECT_EQ(cppMap["cpp/pay/pay_status.h"].find("Json"), std::string::npos);

    const auto &jsonSource = cppMap["cpp/pay/pay_json.cpp"];
    EXPECT_NE(jsonSource.find("#include <yyjson.h>"), std::string::npos);
    EXPECT_NE(jsonSource.find("\"paid_ok\""), std::string::npos);
    EXPECT_NE(jsonSource.find("\"itemId\""), std::string::npos);

    // @internal structs must be skipped on Apple, Android, and Harmony
    auto appleMap = indexByPath(createAppleGenerator()->generate(parsed.module));
    EXPECT_TRUE(appleMap.contains("apple/unicxx/pay/UCPayItem.h"));
    EXPECT_FALSE(appleMap.contains("apple/unicxx/pay/UCPayApiResponse.h"));
    EXPECT_FALSE(appleMap.contains("apple/unicxx/pay/UCPayApiResponse.mm"));
    EXPECT_EQ(appleMap["apple/unicxx/pay/UCPayTypesPrivate.h"].find("PayApiResponse"),
              std::string::npos);

    auto androidMap = indexByPath(createAndroidGenerator()->generate(parsed.module));
    EXPECT_TRUE(androidMap.contains("android/io/unicxx/pay/PayItem.kt"));
    EXPECT_FALSE(androidMap.contains("android/io/unicxx/pay/PayApiResponse.kt"));

    auto harmonyMap = indexByPath(createHarmonyGenerator()->generate(parsed.module));
    EXPECT_TRUE(harmonyMap.contains("harmony/libunicxx/src/main/cpp/napi/pay_item_napi.cpp"));
    EXPECT_FALSE(
        harmonyMap.contains("harmony/libunicxx/src/main/cpp/napi/pay_api_response_napi.cpp"));
    EXPECT_EQ(harmonyMap["harmony/libunicxx/src/main/cpp/types/libunicxx/generated/Index.d.ts"].find(
                  "PayApiResponse"),
              std::string::npos);
}

TEST(IdlGenTest, DetectsModulesWithoutPlatformApi) {
    constexpr const char *kInternalOnlyIdl = R"(
module token;
namespace unicxx::token;

@internal @json
struct TokenResponse {
  uuid: optional<string>;
}
)";
    auto internalOnly = parseIdl(kInternalOnlyIdl);
    ASSERT_TRUE(internalOnly.ok()) << internalOnly.error;
    EXPECT_FALSE(internalOnly.module.hasPlatformApi());

    auto sample = parseIdl(kSampleIdl);
    ASSERT_TRUE(sample.ok()) << sample.error;
    EXPECT_TRUE(sample.module.hasPlatformApi());
}

TEST(IdlGenTest, ValidatesJsonAndInternalAnnotationConstraints) {
    // 1. @json struct referencing non-@json struct
    {
        auto parsed = parseIdl(R"(
module demo;
struct Inner { x: i32; }
@json
struct Outer { inner: Inner; }
)");
        EXPECT_FALSE(parsed.ok());
        EXPECT_NE(parsed.error.find("must also be annotated with @json"), std::string::npos);
    }

    // 2. @json struct with bytes field
    {
        auto parsed = parseIdl(R"(
module demo;
@json
struct WithBytes { raw: bytes; }
)");
        EXPECT_FALSE(parsed.ok());
        EXPECT_NE(parsed.error.find("bytes type is not supported in @json struct"),
                  std::string::npos);
    }

    // 3. Public struct referencing @internal struct
    {
        auto parsed = parseIdl(R"(
module demo;
@internal
struct Secret { x: i32; }
struct PublicDto { s: Secret; }
)");
        EXPECT_FALSE(parsed.ok());
        EXPECT_NE(parsed.error.find("cannot reference @internal struct"), std::string::npos);
    }

    // 4. Field @json("...") without struct @json
    {
        auto parsed = parseIdl(R"(
module demo;
struct Plain {
  @json("foo")
  bar: string;
}
)");
        EXPECT_FALSE(parsed.ok());
        EXPECT_NE(parsed.error.find("requires enclosing struct 'Plain' to be annotated with @json"),
                  std::string::npos);
    }

    // 5. Duplicate JSON key
    {
        auto parsed = parseIdl(R"(
module demo;
@json
struct DupKey {
  @json("same")
  a: string;
  @json("same")
  b: string;
}
)");
        EXPECT_FALSE(parsed.ok());
        EXPECT_NE(parsed.error.find("duplicate JSON key 'same'"), std::string::npos);
    }
}

TEST(IdlGenTest, NumericEnumsSupportExplicitValuesAcrossTargets) {
    constexpr const char *kEnumIdl = R"(
module ticket;
namespace unicxx::mod::ticket;
objc_prefix UCTicket;
java_package io.unicxx.ticket;

@json
enum TicketStatus {
  NORMAL,
  CHECKED_IN = 3,
  REFUNDED,
  INVALID = -1,
}

@json
struct TicketInfo {
  status: TicketStatus;
}
)";
    auto parsed = parseIdl(kEnumIdl);
    ASSERT_TRUE(parsed.ok()) << parsed.error;
    const auto &values = parsed.module.enums[0].values;
    ASSERT_EQ(values.size(), 4u);
    EXPECT_EQ(values[0].value, 0);
    EXPECT_EQ(values[1].value, 3);
    EXPECT_EQ(values[2].value, 4);
    EXPECT_EQ(values[3].value, -1);
    EXPECT_FALSE(parsed.module.enums[0].jsonString);

    auto cppMap = indexByPath(createCppGenerator()->generate(parsed.module));
    const auto &enumHeader = cppMap["cpp/ticket/ticket_status.h"];
    EXPECT_NE(enumHeader.find("CheckedIn = 3,"), std::string::npos);
    EXPECT_NE(enumHeader.find("Refunded = 4,"), std::string::npos);
    EXPECT_NE(enumHeader.find("Invalid = -1,"), std::string::npos);
    const auto &jsonSource = cppMap["cpp/ticket/ticket_json.cpp"];
    EXPECT_NE(jsonSource.find("yyjson_mut_sint(doc, static_cast<int64_t>(value))"), std::string::npos);
    EXPECT_NE(jsonSource.find("case 3:"), std::string::npos);
    EXPECT_NE(jsonSource.find("case -1:"), std::string::npos);
    EXPECT_EQ(jsonSource.find("\"CHECKED_IN\""), std::string::npos);

    auto androidMap = indexByPath(createAndroidGenerator()->generate(parsed.module));
    EXPECT_NE(androidMap["android/io/unicxx/ticket/TicketStatus.kt"].find("CHECKED_IN(3)"),
              std::string::npos);
    auto appleMap = indexByPath(createAppleGenerator()->generate(parsed.module));
    EXPECT_NE(appleMap["apple/unicxx/ticket/UCTicketStatus.h"].find("UCTicketStatusRefunded = 4,"),
              std::string::npos);
    auto harmonyMap = indexByPath(createHarmonyGenerator()->generate(parsed.module));
    EXPECT_NE(harmonyMap["harmony/libunicxx/src/main/cpp/types/libunicxx/generated/Index.d.ts"].find(
                  "INVALID = -1,"),
              std::string::npos);
}

TEST(IdlGenTest, ValidatesEnumValueAndJsonModeConstraints) {
    const std::pair<const char *, const char *> cases[] = {
        {"module demo;\nenum E { A = 1, B = 1 }\n", "duplicate enum number 1"},
        {"module demo;\nenum E { A = 2147483647, B }\n", "out of i32 range"},
        {"module demo;\n@json\nenum E { @json(\"a\") A }\n", "to be annotated with @json(string)"},
        {"module demo;\n@json(string)\nstruct S { a: string; }\n", "only allowed on enum"},
        {"module demo;\n@json(number)\nenum E { A }\n", "only accepts '(string)'"},
        {"module demo;\nenum E { A = }\n", "expected integer after '='"},
        {"module ticket;\nstruct Ticket { a: string; }\n", "conflicts with module 'ticket' umbrella header"},
    };
    for (const auto &[idl, expectedError] : cases) {
        auto parsed = parseIdl(idl);
        EXPECT_FALSE(parsed.ok()) << idl;
        EXPECT_NE(parsed.error.find(expectedError), std::string::npos) << parsed.error;
    }
}

}  // namespace
}  // namespace unicxx::idl
