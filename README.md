# UniCxx

基于 **C++20**（`-fno-exceptions`）的模块化跨端非 UI 业务逻辑共享框架：通过 C++20 自研的 `unicxx-idlgen` 解析类 `.proto` 极简 `.unicxx` IDL 自动生成多端胶水代码，内置轻量级 C++20 协程运行时与平台原生能力模块，采用**统一模块目录约定 + 目标平台目录自动编译（零 `#ifdef` 平台宏）**，支持内置能力模块与外部业务模块目录在 CMake 编译期自动发现并聚合为单一零冲突产物。

## 核心原则

1. **只共享非 UI 业务逻辑**：UI、导航与系统控件 100% 保留 Android / iOS / HarmonyOS 原生实现。
2. **极简底座 + 插拔模块**：`framework/` 仅保留运行时基础能力；官方能力作为独立模块放在 `modules/`，业务模块可放在任意外部目录并通过 `UNICXX_MODULE_DIRS` 自动集成。
3. **平台目录自动装配（无平台宏污染）**：各平台专属实现放在 `src/platform/{apple,android,harmony,linux,windows}/`，CMake 按目标平台自动选取加入编译源，并在 Xcode / IDE 工程中完整保留头文件目录树。
4. **C++20 无异常协程与自动生命周期**：通过轻量级 `Task<T>`、`CallbackAwaiter`、`switchTo` 与 `StateController::launch` 消除回调嵌套；外层句柄释放即自动触发 `onDispose()` 取消在途请求与断开回调（Apple ARC 零手动释放，HarmonyOS / Android 由 `idlgen` 自动生成 `dispose()` / `AutoCloseable.close()`，业务 IDL 无需手写 `destroy()`），并配合 `ThreadPool::shared()`、`IMainDispatcher::current()`、`defaultLogger()`、`defaultHttpPipeline()` 共享进程级基础设施。
5. **对内 / 对外模块统一机制**：模块可仅对内暴露 C++ API（不写 IDL），也可放置 `idl/<name>.unicxx` 自动生成 C++ / Android / Apple / Harmony 四端胶水（支持默认 `init` 与 IDL 自定义 `init(...)`）。
6. **单产物防冲突**：
   - **Apple**：动态库 `UniCxx.framework`（按模块分目录的 Headers、`module.modulemap`、`Info.plist`、按模块 `objc_prefix` 自动生成的 `export.sym` 与 `-exported_symbols_list`）。
   - **Android / HarmonyOS**：单一 `libunicxx.so`（`c++_static` + `-fno-exceptions` + `-fvisibility=hidden` + `--gc-sections` + `--version-script`）。

## 目录结构

```text
UniCxx/
├── CMakeLists.txt                   # 顶层构建：C++20、depctl 依赖接入、多目录模块自动发现
├── Makefile                         # 常用构建与脚手架入口（host / xcode / harmony-prepare / android-prepare / clean）
├── DEPS                             # depctl 依赖清单（nlohmann_json、googletest）
├── cmake/UniCxxModule.cmake         # 统一模块扫描、平台源码分拣、IDL 触发与显式注册宏
├── tools/
│   ├── idlgen/                      # C++20 Host IDL 编译器（unicxx-idlgen）
│   └── scripts/prepare_mobile.sh    # Android / 鸿蒙语言胶水与 build_tools/<platform>_config.cmake 生成脚本
├── framework/                       # 运行时底座（Result、ThreadPool/SerialQueue、Task<T> 协程、StateController、EventBus、IMainDispatcher）
├── modules/                         # 框架自带官方能力模块
│   ├── logger/                      # ILogger + defaultLogger() + 五平台原生实现
│   ├── storage/                     # ISecureStorage 抽象与内存实现
│   └── network/                     # IHttpEngine + HttpPipeline(send/sendAsync) + IHttpInterceptor + defaultHttpPipeline() + Apple(NSURLSession) / Harmony(RCP) 实现
├── examples/modules/                # 外部业务模块目录示例
│   └── refund/                      # 退票申请页完整示例（详情加载、联动试算防竞态、提交与一次性事件回调）
├── targets/                         # android / apple / harmony / host / mobile 产物聚合与入口
├── android_shell/                   # Android Studio 壳工程（libunicxx AAR + app 示例）
└── harmony_shell/                   # DevEco Studio 鸿蒙壳工程（libunicxx HAR + entry 示例页）
```

### 标准模块目录约定

```text
<module>/
├── module.cmake               # 仅需声明 unicxx_add_module(NAME <name> [DEPS ...] [<PLATFORM>_LIBS ...])
├── idl/<name>.unicxx          # 可选：存在即自动触发 unicxx-idlgen
├── include/unicxx/<name>/*.h  # 对外头文件（自动导出 PUBLIC include 并展示在 IDE 目录树）
├── src/
│   ├── *.h / *.cpp            # 跨平台通用实现
│   └── platform/              # 平台专属实现（按目标平台自动编译，零 #ifdef 宏）
│       ├── apple/             # macOS + iOS 共用（可选 apple/ios/、apple/macos/）
│       ├── android/
│       ├── harmony/
│       ├── linux/
│       └── windows/
└── test/*_test.cpp            # 可选：开启 UNICXX_BUILD_TESTS 时自动注册到 CTest
```

### IDL 生成产物布局

- `build*/generated/cpp/<module>/`：按类型拆分的 C++ 头文件（优先前向声明）。
- `build*/generated/apple/unicxx/<module>/`：Objective-C++ 头文件与实现（统一 `@import` / 模块化 Headers，打包进 `UniCxx.framework`）。
- `android_shell/libunicxx/src/main/generated/java/<package>/`：Android Kotlin 胶水（由 `make android-prepare` 生成）；JNI 入口在构建期生成到 `.cxx/.../generated/android/jni/`。
- `harmony_shell/libunicxx/src/main/cpp/types/libunicxx/generated/Index.d.ts`：统一的 `export declare namespace unicxx` 声明（由 `make harmony-prepare` 生成）。

## 快速开始

### 1. 同步第三方依赖（depctl）

```bash
depctl
```

### 2. 本机构建与全量测试

```bash
make host
```

等价于构建 `build/`（含 macOS `UniCxx.framework` 与全部单测）并执行 `ctest`。

### 3. 生成 Xcode 工程（含完整头文件目录树与生成代码）

```bash
make xcode
open build_xcode/UniCxx.xcodeproj
```

### 4. 鸿蒙（HarmonyOS / DevEco Studio）与 Android（Android Studio）开发

```bash
# 鸿蒙
make harmony-prepare

# Android
make android-prepare
```

上述命令会构建 Host `unicxx-idlgen`，生成 `build_tools/<platform>_config.cmake`（供统一的 `targets/mobile/CMakeLists.txt` 入口加载）及对应端的语言声明/胶水代码。随后直接用 DevEco Studio 打开 `harmony_shell/` 或用 Android Studio 打开 `android_shell/` 即可编译运行（均支持通过 `MODULE_DIRS="..." ENABLED_MODULES="..."` 定制模块集合）。

### 5. 接入多个模块目录与模块裁剪

```bash
# 仅构建自带模块（不带示例）
cmake -B build-core -DUNICXX_BUILD_EXAMPLES=OFF -DUNICXX_MODULE_DIRS="modules"

# 同时集成自带模块 + 多个外部业务模块目录
cmake -B build-app -DUNICXX_BUILD_EXAMPLES=OFF \
  -DUNICXX_MODULE_DIRS="modules;examples/modules;/path/to/your_biz_modules"

# 按白名单裁剪模块
cmake -B build-slim -DUNICXX_MODULE_DIRS="modules;examples/modules" \
  -DUNICXX_ENABLED_MODULES="logger;network"
```

### 6. 交叉编译说明（Android / HarmonyOS）

`unicxx-idlgen` 为 Host 工具，独立调用 CMake 交叉编译时需先在 Host 构建并传入路径：

```bash
cmake -S tools/idlgen -B build_tools/idlgen -DCMAKE_BUILD_TYPE=Release -DUNICXX_BUILD_TESTS=OFF
cmake --build build_tools/idlgen --target unicxx-idlgen --parallel

# 随后在交叉编译命令中传入：
# -DUNICXX_IDLGEN_EXECUTABLE=$(pwd)/build_tools/idlgen/unicxx-idlgen
```

## License

MIT License — 详见 [LICENSE](LICENSE)。
