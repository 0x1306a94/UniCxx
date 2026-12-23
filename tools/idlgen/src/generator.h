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
std::string resolveCppNamespace(const ModuleSpec &module);
std::string resolveJavaPackage(const ModuleSpec &module);
std::string resolveObjcTypeName(const ModuleSpec &module, std::string_view typeName);

std::unique_ptr<ICodeGenerator> createCppGenerator();
std::unique_ptr<ICodeGenerator> createAndroidGenerator();
std::unique_ptr<ICodeGenerator> createAppleGenerator();
std::unique_ptr<ICodeGenerator> createHarmonyGenerator();

}  // namespace unicxx::idl
