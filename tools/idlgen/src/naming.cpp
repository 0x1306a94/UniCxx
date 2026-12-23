#include "generator.h"

#include <cctype>

namespace unicxx::idl {

std::string toPascalCase(std::string_view input) {
    std::string out;
    bool upperNext = true;
    bool allUpper = true;
    for (char ch : input) {
        if (std::islower(static_cast<unsigned char>(ch)) != 0) {
            allUpper = false;
            break;
        }
    }

    for (char ch : input) {
        if (ch == '_' || ch == '-' || ch == ' ') {
            upperNext = true;
            continue;
        }
        if (upperNext) {
            out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(ch))));
            upperNext = false;
        } else if (allUpper) {
            out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

std::string toCamelCase(std::string_view input) {
    std::string pascal = toPascalCase(input);
    if (!pascal.empty()) {
        pascal[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(pascal[0])));
    }
    return pascal;
}

std::string toSnakeCase(std::string_view input) {
    std::string out;
    for (size_t i = 0; i < input.size(); ++i) {
        char ch = input[i];
        if (ch == '-' || ch == ' ') {
            if (!out.empty() && out.back() != '_') {
                out.push_back('_');
            }
            continue;
        }
        if (std::isupper(static_cast<unsigned char>(ch)) != 0) {
            if (!out.empty() && out.back() != '_') {
                bool prevLowerOrDigit = std::islower(static_cast<unsigned char>(input[i - 1])) != 0 ||
                    std::isdigit(static_cast<unsigned char>(input[i - 1])) != 0;
                bool nextLower =
                    (i + 1 < input.size()) && (std::islower(static_cast<unsigned char>(input[i + 1])) != 0);
                if (prevLowerOrDigit || nextLower) {
                    out.push_back('_');
                }
            }
            out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

std::string resolveCppNamespace(const ModuleSpec &module) {
    if (!module.cppNamespace.empty()) {
        return module.cppNamespace;
    }
    return "unicxx::mod::" + module.moduleName;
}

std::string resolveJavaPackage(const ModuleSpec &module) {
    if (!module.javaPackage.empty()) {
        return module.javaPackage;
    }
    return "io.unicxx.generated." + module.moduleName;
}

std::string resolveObjcTypeName(const ModuleSpec &module, std::string_view typeName) {
    std::string prefix = module.objcPrefix.empty() ? "UC" : module.objcPrefix;
    if (typeName.starts_with(prefix)) {
        return std::string(typeName);
    }
    // Avoid stuttering like UCOrder + OrderSummary -> UCOrderOrderSummary
    std::string modulePascal = toPascalCase(module.moduleName);
    if (!modulePascal.empty() && prefix.ends_with(modulePascal) && typeName.starts_with(modulePascal)) {
        return prefix.substr(0, prefix.size() - modulePascal.size()) + std::string(typeName);
    }
    return prefix + std::string(typeName);
}

}  // namespace unicxx::idl
