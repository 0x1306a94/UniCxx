#include "generator.h"

#include <set>
#include <sstream>

namespace unicxx::idl {

namespace {

std::string cppType(const TypeRef &type, const ModuleSpec &module) {
    switch (type.kind) {
        case TypeRef::Kind::Void:
            return "void";
        case TypeRef::Kind::Bool:
            return "bool";
        case TypeRef::Kind::I32:
            return "int32_t";
        case TypeRef::Kind::I64:
            return "int64_t";
        case TypeRef::Kind::F64:
            return "double";
        case TypeRef::Kind::String:
            return "std::string";
        case TypeRef::Kind::Bytes:
            return "std::vector<uint8_t>";
        case TypeRef::Kind::List:
            return "std::vector<" + cppType(type.typeArgs[0], module) + ">";
        case TypeRef::Kind::Map:
            return "std::map<std::string, " + cppType(type.typeArgs[1], module) + ">";
        case TypeRef::Kind::Optional:
            return "std::optional<" + cppType(type.typeArgs[0], module) + ">";
        case TypeRef::Kind::Named:
            if (module.hasCallback(type.name)) {
                return "std::shared_ptr<" + type.name + ">";
            }
            return type.name;
    }
    return "void";
}

std::string cppParamType(const TypeRef &type, const ModuleSpec &module) {
    switch (type.kind) {
        case TypeRef::Kind::Bool:
        case TypeRef::Kind::I32:
        case TypeRef::Kind::I64:
        case TypeRef::Kind::F64:
            return cppType(type, module);
        case TypeRef::Kind::Named:
            if (module.hasEnum(type.name) || module.hasCallback(type.name)) {
                return cppType(type, module);
            }
            return "const " + cppType(type, module) + "&";
        default:
            return "const " + cppType(type, module) + "&";
    }
}

std::string cppDefaultInit(const TypeRef &type, const ModuleSpec &module) {
    switch (type.kind) {
        case TypeRef::Kind::Bool:
            return " = false";
        case TypeRef::Kind::I32:
        case TypeRef::Kind::I64:
            return " = 0";
        case TypeRef::Kind::F64:
            return " = 0.0";
        case TypeRef::Kind::Named:
            if (module.hasEnum(type.name)) {
                for (const auto &e : module.enums) {
                    if (e.name == type.name && !e.values.empty()) {
                        return " = " + e.name + "::" + toPascalCase(e.values[0]);
                    }
                }
            }
            return "";
        default:
            return "";
    }
}

struct TypeDeps {
    std::set<std::string> stdHeaders;
    std::set<std::string> includeHeaders;
    std::set<std::string> fwdEnums;
    std::set<std::string> fwdStructs;
    std::set<std::string> fwdClasses;
};

void collectDeps(const TypeRef &type,
                 const ModuleSpec &module,
                 bool preferForwardDecl,
                 TypeDeps &deps) {
    switch (type.kind) {
        case TypeRef::Kind::I32:
        case TypeRef::Kind::I64:
            deps.stdHeaders.insert("<cstdint>");
            break;
        case TypeRef::Kind::String:
            deps.stdHeaders.insert("<string>");
            break;
        case TypeRef::Kind::Bytes:
            deps.stdHeaders.insert("<cstdint>");
            deps.stdHeaders.insert("<vector>");
            break;
        case TypeRef::Kind::List:
            deps.stdHeaders.insert("<vector>");
            collectDeps(type.typeArgs[0], module, preferForwardDecl, deps);
            break;
        case TypeRef::Kind::Map:
            deps.stdHeaders.insert("<map>");
            deps.stdHeaders.insert("<string>");
            collectDeps(type.typeArgs[1], module, preferForwardDecl, deps);
            break;
        case TypeRef::Kind::Optional:
            deps.stdHeaders.insert("<optional>");
            collectDeps(type.typeArgs[0], module, preferForwardDecl, deps);
            break;
        case TypeRef::Kind::Named:
            if (module.hasCallback(type.name)) {
                deps.stdHeaders.insert("<memory>");
                if (preferForwardDecl) {
                    deps.fwdClasses.insert(type.name);
                } else {
                    deps.includeHeaders.insert(toSnakeCase(type.name) + ".h");
                }
            } else if (module.hasEnum(type.name)) {
                if (preferForwardDecl) {
                    deps.stdHeaders.insert("<cstdint>");
                    deps.fwdEnums.insert(type.name);
                } else {
                    deps.includeHeaders.insert(toSnakeCase(type.name) + ".h");
                }
            } else if (module.hasStruct(type.name)) {
                if (preferForwardDecl) {
                    deps.fwdStructs.insert(type.name);
                } else {
                    deps.includeHeaders.insert(toSnakeCase(type.name) + ".h");
                }
            }
            break;
        case TypeRef::Kind::Void:
        case TypeRef::Kind::Bool:
        case TypeRef::Kind::F64:
            break;
    }
}

void emitForwardDecls(std::ostringstream &out, const TypeDeps &deps) {
    bool emitted = false;
    for (const auto &name : deps.fwdEnums) {
        out << "enum class " << name << " : int32_t;\n";
        emitted = true;
    }
    for (const auto &name : deps.fwdStructs) {
        out << "struct " << name << ";\n";
        emitted = true;
    }
    for (const auto &name : deps.fwdClasses) {
        out << "class " << name << ";\n";
        emitted = true;
    }
    if (emitted) {
        out << "\n";
    }
}

class CppGenerator final : public ICodeGenerator {
  public:
    std::vector<GeneratedFile> generate(const ModuleSpec &module) const override {
        const std::string ns = resolveCppNamespace(module);
        const std::string dirPrefix = "cpp/" + module.moduleName + "/";
        std::vector<GeneratedFile> files;
        std::vector<std::string> allHeaderNames;

        // 1. Enums
        for (const auto &e : module.enums) {
            std::string fileName = toSnakeCase(e.name) + ".h";
            allHeaderNames.push_back(fileName);
            std::ostringstream out;
            out << "// Auto-generated by unicxx-idlgen. Do not edit manually.\n";
            out << "#pragma once\n\n";
            out << "#include <cstdint>\n\n";
            out << "namespace " << ns << " {\n\n";
            out << "enum class " << e.name << " : int32_t {\n";
            for (size_t i = 0; i < e.values.size(); ++i) {
                out << "  " << toPascalCase(e.values[i]) << " = " << i << ",\n";
            }
            out << "};\n\n";
            out << "}  // namespace " << ns << "\n";
            files.push_back({dirPrefix + fileName, out.str()});
        }

        // 2. Structs (value fields require complete definitions -> include dependencies)
        for (const auto &s : module.structs) {
            std::string fileName = toSnakeCase(s.name) + ".h";
            allHeaderNames.push_back(fileName);
            TypeDeps deps;
            for (const auto &f : s.fields) {
                collectDeps(f.type, module, /*preferForwardDecl=*/false, deps);
            }
            deps.includeHeaders.erase(fileName);

            std::ostringstream out;
            out << "// Auto-generated by unicxx-idlgen. Do not edit manually.\n";
            out << "#pragma once\n\n";
            for (const auto &h : deps.includeHeaders) {
                out << "#include \"" << module.moduleName << "/" << h << "\"\n";
            }
            if (!deps.includeHeaders.empty() && !deps.stdHeaders.empty())
                out << "\n";
            for (const auto &h : deps.stdHeaders) {
                out << "#include " << h << "\n";
            }
            if (!deps.includeHeaders.empty() || !deps.stdHeaders.empty())
                out << "\n";
            out << "namespace " << ns << " {\n\n";
            out << "struct " << s.name << " {\n";
            for (const auto &f : s.fields) {
                out << "  " << cppType(f.type, module) << " " << toCamelCase(f.name)
                    << cppDefaultInit(f.type, module) << ";\n";
            }
            out << "\n  bool operator==(const " << s.name << "&) const = default;\n";
            out << "};\n\n";
            out << "}  // namespace " << ns << "\n";
            files.push_back({dirPrefix + fileName, out.str()});
        }

        // 3. Callbacks (method declarations only -> prefer forward declarations)
        for (const auto &cb : module.callbacks) {
            std::string fileName = toSnakeCase(cb.name) + ".h";
            allHeaderNames.push_back(fileName);
            TypeDeps deps;
            for (const auto &m : cb.methods) {
                for (const auto &p : m.params) {
                    collectDeps(p.type, module, /*preferForwardDecl=*/true, deps);
                }
            }
            deps.fwdClasses.erase(cb.name);

            std::ostringstream out;
            out << "// Auto-generated by unicxx-idlgen. Do not edit manually.\n";
            out << "#pragma once\n\n";
            for (const auto &h : deps.stdHeaders) {
                out << "#include " << h << "\n";
            }
            if (!deps.stdHeaders.empty())
                out << "\n";
            out << "namespace " << ns << " {\n\n";
            emitForwardDecls(out, deps);
            out << "class " << cb.name << " {\n";
            out << " public:\n";
            out << "  virtual ~" << cb.name << "() = default;\n";
            for (const auto &m : cb.methods) {
                out << "  // thread: " << (m.thread == CallbackThread::Main ? "main" : "any") << "\n";
                out << "  virtual void " << toCamelCase(m.name) << "(";
                for (size_t i = 0; i < m.params.size(); ++i) {
                    if (i > 0)
                        out << ", ";
                    out << cppParamType(m.params[i].type, module) << " " << toCamelCase(m.params[i].name);
                }
                out << ") = 0;\n";
            }
            out << "};\n\n";
            out << "}  // namespace " << ns << "\n";
            files.push_back({dirPrefix + fileName, out.str()});
        }

        // 4. Interfaces (method declarations only -> prefer forward declarations)
        for (const auto &iface : module.interfaces) {
            std::string fileName = toSnakeCase(iface.name) + ".h";
            allHeaderNames.push_back(fileName);
            TypeDeps deps;
            deps.stdHeaders.insert("<memory>");
            if (iface.init.has_value()) {
                for (const auto &p : iface.init->params) {
                    collectDeps(p.type, module, /*preferForwardDecl=*/true, deps);
                }
            }
            for (const auto &m : iface.methods) {
                for (const auto &p : m.params) {
                    collectDeps(p.type, module, /*preferForwardDecl=*/true, deps);
                }
                collectDeps(m.returnType, module, /*preferForwardDecl=*/true, deps);
            }
            deps.fwdClasses.erase(iface.name);

            std::ostringstream out;
            out << "// Auto-generated by unicxx-idlgen. Do not edit manually.\n";
            out << "#pragma once\n\n";
            for (const auto &h : deps.stdHeaders) {
                out << "#include " << h << "\n";
            }
            if (!deps.stdHeaders.empty())
                out << "\n";
            out << "namespace " << ns << " {\n\n";
            emitForwardDecls(out, deps);
            out << "class " << iface.name << " {\n";
            out << " public:\n";
            out << "  static std::shared_ptr<" << iface.name << "> create(";
            if (iface.init.has_value()) {
                for (size_t i = 0; i < iface.init->params.size(); ++i) {
                    if (i > 0)
                        out << ", ";
                    out << cppParamType(iface.init->params[i].type, module) << " "
                        << toCamelCase(iface.init->params[i].name);
                }
            }
            out << ");\n\n";
            out << "  virtual ~" << iface.name << "() = default;\n";
            for (const auto &m : iface.methods) {
                out << "  virtual " << cppType(m.returnType, module) << " " << toCamelCase(m.name) << "(";
                for (size_t i = 0; i < m.params.size(); ++i) {
                    if (i > 0)
                        out << ", ";
                    out << cppParamType(m.params[i].type, module) << " " << toCamelCase(m.params[i].name);
                }
                out << ") = 0;\n";
            }
            out << "};\n\n";
            out << "}  // namespace " << ns << "\n";
            files.push_back({dirPrefix + fileName, out.str()});
        }

        // 5. Umbrella header for convenient single-line include
        {
            std::ostringstream out;
            out << "// Auto-generated by unicxx-idlgen. Do not edit manually.\n";
            out << "#pragma once\n\n";
            for (const auto &h : allHeaderNames) {
                out << "#include \"" << module.moduleName << "/" << h << "\"\n";
            }
            files.push_back({dirPrefix + module.moduleName + ".h", out.str()});
        }

        return files;
    }
};

}  // namespace

std::unique_ptr<ICodeGenerator> createCppGenerator() {
    return std::make_unique<CppGenerator>();
}

}  // namespace unicxx::idl
