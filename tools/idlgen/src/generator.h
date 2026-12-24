#pragma once

#include "ast.h"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace unicxx::idl {

struct GeneratedFile {
    std::string relativePath;
    std::string content;
};

class ICodeGenerator {
  public:
    virtual ~ICodeGenerator() = default;
    virtual std::vector<GeneratedFile> generate(const ModuleSpec &module) const = 0;
};

// Naming helpers shared across generators
std::string toPascalCase(std::string_view input);
std::string toCamelCase(std::string_view input);
std::string toSnakeCase(std::string_view input);
std::string resolveCppNamespace(const ModuleSpec &module);
std::string resolveJavaPackage(const ModuleSpec &module);
std::string resolveObjcTypeName(const ModuleSpec &module, std::string_view typeName);

std::unique_ptr<ICodeGenerator> createCppGenerator();
std::unique_ptr<ICodeGenerator> createAndroidGenerator();
std::unique_ptr<ICodeGenerator> createAndroidKotlinGenerator();
std::unique_ptr<ICodeGenerator> createAndroidJniGenerator();
std::unique_ptr<ICodeGenerator> createAppleGenerator();
std::unique_ptr<ICodeGenerator> createHarmonyGenerator();
std::unique_ptr<ICodeGenerator> createHarmonyArkTsGenerator();
std::unique_ptr<ICodeGenerator> createHarmonyNapiGenerator();

// Emits a single merged Harmony Index.d.ts containing all modules under `export declare namespace unicxx`.
GeneratedFile generateMergedHarmonyDts(const std::vector<ModuleSpec> &modules,
                                       const std::string &relativePath);

}  // namespace unicxx::idl
