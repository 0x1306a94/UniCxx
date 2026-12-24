Pod::Spec.new do |s|
  s.name             = 'UniCxx'
  s.version          = '0.1.0'
  s.summary          = 'Cross-platform C++20 modular business logic framework.'
  s.homepage         = 'https://github.com/0x1306a94/UniCxx'
  s.license          = { :type => 'MIT', :file => '../../LICENSE' }
  s.author           = { 'UniCxx' => 'dev@unicxx.io' }
  s.source           = { :git => 'https://github.com/0x1306a94/UniCxx.git', :tag => s.version.to_s }

  s.ios.deployment_target = '14.0'
  s.osx.deployment_target = '12.0'
  s.requires_arc = true

  s.source_files = [
    'UniCxxBootstrap.{h,mm}',
    '../../framework/include/unicxx/runtime/*.{h,hpp}',
    '../../framework/include/unicxx/platform/*.{h,hpp}',
    '../../framework/include/unicxx/platform/apple/*.{h,hpp}',
    '../../framework/src/*.{h,cpp}',
    '../../framework/src/platform/apple/*.{h,cpp,mm}',
    '../../modules/*/include/**/*.{h,hpp}',
    '../../modules/*/src/*.{h,cpp}',
    '../../modules/*/src/platform/apple/*.{h,cpp,mm}',
    '../../third_party/yyjson/src/yyjson.{h,c}',
  ]
  s.ios.source_files = [
    '../../modules/*/src/platform/apple/ios/*.{h,cpp,mm}',
  ]
  s.osx.source_files = [
    '../../modules/*/src/platform/apple/macos/*.{h,cpp,mm}',
  ]
  s.public_header_files = [
    'UniCxxBootstrap.h',
    '../../modules/network/include/unicxx/network/platform/apple/UCHttpClient.h',
  ]

  s.pod_target_xcconfig = {
    'CLANG_CXX_LANGUAGE_STANDARD' => 'c++20',
    'CLANG_CXX_LIBRARY' => 'libc++',
    'GCC_ENABLE_CPP_EXCEPTIONS' => 'NO',
    'GCC_ENABLE_CPP_RTTI' => 'NO',
    'HEADER_SEARCH_PATHS' => '"$(PODS_TARGET_SRCROOT)/../../framework/include" "$(PODS_TARGET_SRCROOT)/../../modules/logger/include" "$(PODS_TARGET_SRCROOT)/../../modules/storage/include" "$(PODS_TARGET_SRCROOT)/../../modules/network/include" "$(PODS_TARGET_SRCROOT)/../../third_party/yyjson/src"',
  }

  s.frameworks = 'Foundation'
end
