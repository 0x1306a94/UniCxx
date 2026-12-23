# UniCxx

基于 **C++20** 的模块化跨端非 UI 业务逻辑共享框架：通过 C++20 自研的 `unicxx-idlgen` 解析类 `.proto` 极简 `.unicxx` IDL 自动生成多端胶水代码，采用**统一模块目录约定 + 目标平台目录自动编译（零 `#ifdef` 平台宏）**，支持内置能力模块与外部业务模块目录在 CMake 编译期自动发现并静态聚合为单一零冲突产物。

## 核心原则

1. **只共享非 UI 业务逻辑**：UI、导航与系统控件 100% 保留 Android / iOS / HarmonyOS 原生实现。
2. **极简底座 + 插拔模块**：`framework/` 仅保留运行时基础能力；官方能力作为独立模块放在 `modules/`，业务模块可放在任意外部目录并通过 `UNICXX_MODULE_DIRS` 自动集成。
3. **平台目录自动装配（无平台宏污染）**：各平台专属实现放在 `src/platform/{apple,android,harmony,linux,windows}/`，CMake 按目标平台自动选取加入编译源，并在 Xcode / IDE 工程中完整保留头文件目录树。
4. **对内 / 对外模块统一机制**：模块可仅对内暴露 C++ API（不写 IDL），也可放置 `idl/<name>.unicxx` 自动生成 C++/Android/Apple/Harmony 四端胶水。
5. **单产物防冲突**：Android 与 HarmonyOS 聚合为唯一 `libunicxx.so`（`c++_static` + `-fno-exceptions` + `-fvisibility=hidden` + `--gc-sections` + `--version-script`）。

## 目录结构

```text
UniCxx/
├── CMakeLists.txt             # 顶层构建：C++20、depctl 依赖接入、多目录模块自动发现
├── DEPS                       # depctl 依赖清单（nlohmann_json、googletest）
├── cmake/UniCxxModule.cmake   # 统一模块目录扫描、平台源码分拣、source_group 与显式注册宏
├── tools/idlgen/              # C++20 Host IDL 编译器（unicxx-idlgen）
├── framework/                 # 纯运行时底座（include/unicxx/{runtime,platform} + src/ + src/platform/<os>/）
├── modules/                   # 框架自带官方能力模块
│   ├── logger/                # 日志抽象 + 五平台原生实现（src/platform/{apple,android,harmony,linux,windows}/）
│   ├── storage/               # 安全存储抽象与内存实现
│   └── network/               # IHttpEngine + HttpPipeline + IHttpInterceptor 通用责任链机制
├── examples/modules/          # 外部业务模块目录示例
│   └── demo/                  # 轻量业务示例模块（带 idl/demo.unicxx 对外暴露）
└── targets/                   # android / harmony / apple / host 聚合入口
```

### 标准模块目录约定

```text
<module>/
├── module.cmake               # 仅需声明 unicxx_add_module(NAME <name> [DEPS ...])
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

## 快速开始

### 1. 同步第三方依赖（depctl）

```bash
depctl
```

### 2. 本机构建与全量测试

```bash
cmake -B build -DUNICXX_BUILD_TESTS=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

### 3. 生成 Xcode 工程（含完整头文件目录树）

```bash
cmake -G Xcode -B build-xcode -DUNICXX_BUILD_TESTS=ON
open build-xcode/UniCxx.xcodeproj
```

### 4. 接入多个模块目录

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

### 5. 交叉编译说明（Android / HarmonyOS）

`unicxx-idlgen` 为 Host 工具，交叉编译时先在 Host 构建并传入路径：

```bash
cmake -B build-host -DUNICXX_BUILD_TESTS=OFF -DUNICXX_BUILD_EXAMPLES=OFF
cmake --build build-host --target unicxx-idlgen

# 随后在交叉编译命令中传入：
# -DUNICXX_IDLGEN_EXECUTABLE=$(pwd)/build-host/tools/idlgen/unicxx-idlgen
```

## License

MIT License — 详见 [LICENSE](LICENSE)。
