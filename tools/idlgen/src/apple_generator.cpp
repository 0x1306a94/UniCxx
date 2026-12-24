#include "generator.h"

#include <set>
#include <sstream>

namespace unicxx::idl {

namespace {

bool isObjcPrimitive(const TypeRef &type, const ModuleSpec &module) {
    switch (type.kind) {
        case TypeRef::Kind::Bool:
        case TypeRef::Kind::I32:
        case TypeRef::Kind::I64:
        case TypeRef::Kind::F64:
            return true;
        case TypeRef::Kind::Named:
            return module.hasEnum(type.name);
        default:
            return false;
    }
}

std::string objcBoxedType(const TypeRef &type, const ModuleSpec &module);

std::string objcType(const TypeRef &type, const ModuleSpec &module) {
    switch (type.kind) {
        case TypeRef::Kind::Void:
            return "void";
        case TypeRef::Kind::Bool:
            return "BOOL";
        case TypeRef::Kind::I32:
            return "int32_t";
        case TypeRef::Kind::I64:
            return "int64_t";
        case TypeRef::Kind::F64:
            return "double";
        case TypeRef::Kind::String:
            return "NSString *";
        case TypeRef::Kind::Bytes:
            return "NSData *";
        case TypeRef::Kind::List:
            return "NSArray<" + objcBoxedType(type.typeArgs[0], module) + "> *";
        case TypeRef::Kind::Map:
            return "NSDictionary<NSString *, " + objcBoxedType(type.typeArgs[1], module) + "> *";
        case TypeRef::Kind::Optional:
            return objcBoxedType(type.typeArgs[0], module);
        case TypeRef::Kind::Named: {
            std::string name = resolveObjcTypeName(module, type.name);
            if (module.hasEnum(type.name)) {
                return name;
            }
            if (module.hasCallback(type.name)) {
                return "id<" + name + ">";
            }
            return name + " *";
        }
    }
    return "void";
}

std::string objcBoxedType(const TypeRef &type, const ModuleSpec &module) {
    if (isObjcPrimitive(type, module)) {
        return "NSNumber *";
    }
    return objcType(type, module);
}

std::string objcPropertyAttr(const TypeRef &type, const ModuleSpec &module) {
    if (type.kind == TypeRef::Kind::Optional) {
        const auto &inner = type.typeArgs[0];
        if (inner.kind == TypeRef::Kind::String || inner.kind == TypeRef::Kind::Bytes ||
            inner.kind == TypeRef::Kind::List || inner.kind == TypeRef::Kind::Map) {
            return "nonatomic, copy, nullable";
        }
        return "nonatomic, strong, nullable";
    }
    if (isObjcPrimitive(type, module)) {
        return "nonatomic, assign";
    }
    if (type.kind == TypeRef::Kind::String || type.kind == TypeRef::Kind::Bytes ||
        type.kind == TypeRef::Kind::List || type.kind == TypeRef::Kind::Map) {
        return "nonatomic, copy";
    }
    return "nonatomic, strong";
}

std::string objcMethodSignature(const std::string &methodName,
                                const std::vector<ParamSpec> &params,
                                const TypeRef &returnType,
                                const ModuleSpec &module) {
    std::ostringstream out;
    out << "- (" << objcType(returnType, module) << ")" << toCamelCase(methodName);
    for (size_t i = 0; i < params.size(); ++i) {
        const auto &p = params[i];
        const std::string pName = toCamelCase(p.name);
        std::string pType = objcType(p.type, module);
        if (p.type.kind == TypeRef::Kind::Optional) {
            pType = "nullable " + pType;
        }
        if (i == 0) {
            out << ":(" << pType << ")" << pName;
        } else {
            out << " " << pName << ":(" << pType << ")" << pName;
        }
    }
    return out.str();
}

std::string objcInitSignature(const std::vector<ParamSpec> &params, const ModuleSpec &module) {
    if (params.empty()) {
        return "- (instancetype)init";
    }
    std::ostringstream out;
    out << "- (instancetype)initWith" << toPascalCase(params[0].name);
    for (size_t i = 0; i < params.size(); ++i) {
        const auto &p = params[i];
        const std::string pName = toCamelCase(p.name);
        std::string pType = objcType(p.type, module);
        if (p.type.kind == TypeRef::Kind::Optional) {
            pType = "nullable " + pType;
        }
        if (i == 0) {
            out << ":(" << pType << ")" << pName;
        } else {
            out << " " << pName << ":(" << pType << ")" << pName;
        }
    }
    return out.str();
}

std::string objcArgToCppExpr(const ParamSpec &p,
                             const ModuleSpec &module,
                             const std::string &ns) {
    const std::string pName = toCamelCase(p.name);
    if (p.type.kind == TypeRef::Kind::String) {
        return "unicxx::bridge::fromNSString(" + pName + ")";
    }
    if (p.type.kind == TypeRef::Kind::Bytes) {
        return "unicxx::bridge::fromNSData(" + pName + ")";
    }
    if (p.type.kind == TypeRef::Kind::Named && module.hasCallback(p.type.name)) {
        return ns + "::apple::makeObjc" + p.type.name + "Adapter(" + pName + ")";
    }
    if (p.type.kind == TypeRef::Kind::Bool) {
        return "(" + pName + " == YES)";
    }
    if (p.type.kind == TypeRef::Kind::Named && module.hasEnum(p.type.name)) {
        return "static_cast<" + ns + "::" + p.type.name + ">(static_cast<int32_t>(" + pName + "))";
    }
    return pName;
}

// In Objective-C headers:
// - Object types (structs/interfaces) use @class forward declarations.
// - Protocols (callbacks) use @protocol forward declarations.
// - NS_ENUM types must be #imported (ObjC does not support forward-declaring NS_ENUM typedefs).
struct ObjcHeaderDeps {
    std::set<std::string> enumImports;
    std::set<std::string> fwdClasses;
    std::set<std::string> fwdProtocols;
};

void collectObjcHeaderDeps(const TypeRef &type,
                           const ModuleSpec &module,
                           ObjcHeaderDeps &deps) {
    switch (type.kind) {
        case TypeRef::Kind::List:
        case TypeRef::Kind::Optional:
            collectObjcHeaderDeps(type.typeArgs[0], module, deps);
            break;
        case TypeRef::Kind::Map:
            collectObjcHeaderDeps(type.typeArgs[1], module, deps);
            break;
        case TypeRef::Kind::Named: {
            std::string objcName = resolveObjcTypeName(module, type.name);
            if (module.hasEnum(type.name)) {
                deps.enumImports.insert(objcName + ".h");
            } else if (module.hasCallback(type.name)) {
                deps.fwdProtocols.insert(objcName);
            } else {
                deps.fwdClasses.insert(objcName);
            }
            break;
        }
        default:
            break;
    }
}

void emitObjcHeaderDeps(std::ostringstream &out, const ObjcHeaderDeps &deps) {
    for (const auto &imp : deps.enumImports) {
        out << "#import \"" << imp << "\"\n";
    }
    if (!deps.fwdClasses.empty() || !deps.fwdProtocols.empty()) {
        out << "\n";
        for (const auto &cls : deps.fwdClasses) {
            out << "@class " << cls << ";\n";
        }
        for (const auto &proto : deps.fwdProtocols) {
            out << "@protocol " << proto << ";\n";
        }
    }
}

std::string cppTypeForObjc(const TypeRef &type, const ModuleSpec &module, const std::string &ns) {
    switch (type.kind) {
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
            return "std::vector<" + cppTypeForObjc(type.typeArgs[0], module, ns) + ">";
        case TypeRef::Kind::Map:
            return "std::map<std::string, " + cppTypeForObjc(type.typeArgs[1], module, ns) + ">";
        case TypeRef::Kind::Optional:
            return "std::optional<" + cppTypeForObjc(type.typeArgs[0], module, ns) + ">";
        case TypeRef::Kind::Named:
            if (module.hasCallback(type.name)) {
                return "std::shared_ptr<" + ns + "::" + type.name + ">";
            }
            return ns + "::" + type.name;
        case TypeRef::Kind::Void:
            return "void";
    }
    return "void";
}

std::string cppParamTypeForObjc(const TypeRef &type,
                                const ModuleSpec &module,
                                const std::string &ns) {
    switch (type.kind) {
        case TypeRef::Kind::Bool:
        case TypeRef::Kind::I32:
        case TypeRef::Kind::I64:
        case TypeRef::Kind::F64:
            return cppTypeForObjc(type, module, ns);
        case TypeRef::Kind::Named:
            if (module.hasEnum(type.name) || module.hasCallback(type.name)) {
                return cppTypeForObjc(type, module, ns);
            }
            return "const " + cppTypeForObjc(type, module, ns) + "&";
        default:
            return "const " + cppTypeForObjc(type, module, ns) + "&";
    }
}

std::string cppToObjcExpr(const TypeRef &type,
                          const std::string &expr,
                          const ModuleSpec &module,
                          const std::string &ns,
                          bool boxed = false) {
    switch (type.kind) {
        case TypeRef::Kind::Bool:
            return boxed ? "@(" + expr + ")" : "(" + expr + " ? YES : NO)";
        case TypeRef::Kind::I32:
        case TypeRef::Kind::I64:
        case TypeRef::Kind::F64:
            return boxed ? "@(" + expr + ")" : expr;
        case TypeRef::Kind::String:
            return "unicxx::bridge::toNSString(" + expr + ")";
        case TypeRef::Kind::Bytes:
            return "unicxx::bridge::toNSData(" + expr + ")";
        case TypeRef::Kind::Named:
            if (module.hasEnum(type.name)) {
                std::string objcEnum = resolveObjcTypeName(module, type.name);
                std::string cast = "static_cast<" + objcEnum + ">(static_cast<int32_t>(" + expr + "))";
                return boxed ? "@(" + cast + ")" : cast;
            }
            return ns + "::apple::toObjc" + type.name + "(" + expr + ")";
        case TypeRef::Kind::Optional:
            return "(" + expr + ".has_value() ? " +
                cppToObjcExpr(type.typeArgs[0], "*(" + expr + ")", module, ns, true) + " : nil)";
        case TypeRef::Kind::List:
        case TypeRef::Kind::Map:
        case TypeRef::Kind::Void:
            return expr;
    }
    return expr;
}

class AppleGenerator final : public ICodeGenerator {
  public:
    std::vector<GeneratedFile> generate(const ModuleSpec &module) const override {
        const std::string ns = resolveCppNamespace(module);
        const std::string prefix = module.objcPrefix.empty() ? "UC" : module.objcPrefix;
        const std::string privateHeader = prefix + "TypesPrivate.h";
        const std::string appleDir = "apple/unicxx/" + module.moduleName + "/";
        std::vector<GeneratedFile> files;
        std::vector<std::string> publicHeaders;

        bool hasPublicStructs = false;
        for (const auto &s : module.structs) {
            if (!s.internal) {
                hasPublicStructs = true;
                break;
            }
        }

        // 1. Enums (one .h per enum)
        for (const auto &e : module.enums) {
            if (e.internal) {
                continue;
            }
            const std::string objcEnum = resolveObjcTypeName(module, e.name);
            publicHeaders.push_back(objcEnum + ".h");
            std::ostringstream out;
            out << "// Auto-generated by unicxx-idlgen. Do not edit manually.\n";
            out << "#import <Foundation/Foundation.h>\n\n";
            out << "typedef NS_ENUM(NSInteger, " << objcEnum << ") {\n";
            for (size_t i = 0; i < e.values.size(); ++i) {
                out << "    " << objcEnum << toPascalCase(e.values[i].name) << " = " << e.values[i].value << ",\n";
            }
            out << "};\n";
            files.push_back({appleDir + objcEnum + ".h", out.str()});
        }

        // 2. Private ObjC++ conversion declarations header (forward declarations only!)
        if (hasPublicStructs || !module.callbacks.empty()) {
            std::ostringstream out;
            out << "// Auto-generated by unicxx-idlgen. Do not edit manually.\n";
            out << "#pragma once\n\n";
            out << "#import <memory>\n\n";
            for (const auto &s : module.structs) {
                if (s.internal) {
                    continue;
                }
                out << "@class " << resolveObjcTypeName(module, s.name) << ";\n";
            }
            for (const auto &cb : module.callbacks) {
                out << "@protocol " << resolveObjcTypeName(module, cb.name) << ";\n";
            }
            out << "\nnamespace " << ns << " {\n";
            for (const auto &s : module.structs) {
                if (s.internal) {
                    continue;
                }
                out << "struct " << s.name << ";\n";
            }
            for (const auto &cb : module.callbacks) {
                out << "class " << cb.name << ";\n";
            }
            out << "}  // namespace " << ns << "\n\n";
            out << "namespace " << ns << "::apple {\n\n";
            for (const auto &s : module.structs) {
                if (s.internal) {
                    continue;
                }
                out << resolveObjcTypeName(module, s.name) << " *toObjc" << s.name << "(const " << ns
                    << "::" << s.name << "& src);\n";
            }
            for (const auto &cb : module.callbacks) {
                out << "std::shared_ptr<" << ns << "::" << cb.name << "> makeObjc" << cb.name
                    << "Adapter(id<" << resolveObjcTypeName(module, cb.name) << "> delegate);\n";
            }
            out << "\n}  // namespace " << ns << "::apple\n";
            files.push_back({appleDir + privateHeader, out.str()});
        }

        // 3. Structs (one .h with forward declarations + one .mm implementation)
        for (const auto &s : module.structs) {
            if (s.internal) {
                continue;
            }
            const std::string objcClass = resolveObjcTypeName(module, s.name);
            publicHeaders.push_back(objcClass + ".h");
            ObjcHeaderDeps deps;
            for (const auto &f : s.fields) {
                collectObjcHeaderDeps(f.type, module, deps);
            }
            deps.fwdClasses.erase(objcClass);

            {
                std::ostringstream out;
                out << "// Auto-generated by unicxx-idlgen. Do not edit manually.\n";
                out << "#import <Foundation/Foundation.h>\n";
                emitObjcHeaderDeps(out, deps);
                out << "\nNS_ASSUME_NONNULL_BEGIN\n\n";
                out << "__attribute__((visibility(\"default\")))\n";
                out << "@interface " << objcClass << " : NSObject\n";
                for (const auto &f : s.fields) {
                    out << "@property (" << objcPropertyAttr(f.type, module) << ") "
                        << objcType(f.type, module) << (isObjcPrimitive(f.type, module) ? " " : "")
                        << toCamelCase(f.name) << ";\n";
                }
                out << "@end\n\n";
                out << "NS_ASSUME_NONNULL_END\n";
                files.push_back({appleDir + objcClass + ".h", out.str()});
            }

            {
                std::ostringstream out;
                out << "// Auto-generated by unicxx-idlgen. Do not edit manually.\n";
                out << "#import \"" << objcClass << ".h\"\n";
                out << "#import \"" << privateHeader << "\"\n";
                out << "#import \"" << module.moduleName << "/" << toSnakeCase(s.name) << ".h\"\n";
                out << "#import \"unicxx/platform/apple/apple_objc_helper.h\"\n\n";
                out << "@implementation " << objcClass << "\n@end\n\n";
                out << "namespace " << ns << "::apple {\n\n";
                out << objcClass << " *toObjc" << s.name << "(const " << ns << "::" << s.name << "& src) {\n";
                out << "  " << objcClass << " *dst = [[" << objcClass << " alloc] init];\n";
                for (const auto &f : s.fields) {
                    const std::string fieldName = toCamelCase(f.name);
                    if (f.type.kind == TypeRef::Kind::List) {
                        out << "  {\n";
                        out << "    NSMutableArray *arr = [NSMutableArray arrayWithCapacity:src." << fieldName
                            << ".size()];\n";
                        out << "    for (const auto& elem : src." << fieldName << ") {\n";
                        out << "      [arr addObject:"
                            << cppToObjcExpr(f.type.typeArgs[0], "elem", module, ns, true) << "];\n";
                        out << "    }\n";
                        out << "    dst." << fieldName << " = [arr copy];\n";
                        out << "  }\n";
                    } else if (f.type.kind == TypeRef::Kind::Map) {
                        out << "  {\n";
                        out << "    NSMutableDictionary *dict = [NSMutableDictionary dictionaryWithCapacity:src."
                            << fieldName << ".size()];\n";
                        out << "    for (const auto& [k, v] : src." << fieldName << ") {\n";
                        out << "      dict[unicxx::bridge::toNSString(k)] = "
                            << cppToObjcExpr(f.type.typeArgs[1], "v", module, ns, true) << ";\n";
                        out << "    }\n";
                        out << "    dst." << fieldName << " = [dict copy];\n";
                        out << "  }\n";
                    } else {
                        out << "  dst." << fieldName << " = "
                            << cppToObjcExpr(f.type, "src." + fieldName, module, ns, false) << ";\n";
                    }
                }
                out << "  return dst;\n";
                out << "}\n\n";
                out << "}  // namespace " << ns << "::apple\n";
                files.push_back({appleDir + objcClass + ".mm", out.str()});
            }
        }

        // 4. Callbacks (one .h protocol with forward declarations + one .mm adapter)
        for (const auto &cb : module.callbacks) {
            const std::string objcProto = resolveObjcTypeName(module, cb.name);
            publicHeaders.push_back(objcProto + ".h");
            ObjcHeaderDeps deps;
            for (const auto &m : cb.methods) {
                for (const auto &p : m.params) {
                    collectObjcHeaderDeps(p.type, module, deps);
                }
            }
            deps.fwdProtocols.erase(objcProto);

            {
                std::ostringstream out;
                out << "// Auto-generated by unicxx-idlgen. Do not edit manually.\n";
                out << "#import <Foundation/Foundation.h>\n";
                emitObjcHeaderDeps(out, deps);
                out << "\nNS_ASSUME_NONNULL_BEGIN\n\n";
                out << "@protocol " << objcProto << " <NSObject>\n";
                for (const auto &m : cb.methods) {
                    TypeRef voidRet{TypeRef::Kind::Void, {}, {}, {}};
                    out << objcMethodSignature(m.name, m.params, voidRet, module) << ";\n";
                }
                out << "@end\n\n";
                out << "NS_ASSUME_NONNULL_END\n";
                files.push_back({appleDir + objcProto + ".h", out.str()});
            }

            {
                std::ostringstream out;
                out << "// Auto-generated by unicxx-idlgen. Do not edit manually.\n";
                out << "#import \"" << objcProto << ".h\"\n";
                out << "#import \"" << privateHeader << "\"\n";
                out << "#import \"" << module.moduleName << "/" << toSnakeCase(cb.name) << ".h\"\n";
                out << "#import \"unicxx/platform/apple/apple_objc_helper.h\"\n\n";
                out << "namespace " << ns << "::apple {\n";
                out << "namespace {\n\n";
                out << "class Objc" << cb.name << "Adapter final : public " << ns << "::" << cb.name
                    << " {\n";
                out << " public:\n";
                out << "  explicit Objc" << cb.name << "Adapter(id<" << objcProto << "> delegate)\n";
                out << "      : delegate_(delegate) {}\n\n";
                for (const auto &m : cb.methods) {
                    out << "  void " << toCamelCase(m.name) << "(";
                    for (size_t i = 0; i < m.params.size(); ++i) {
                        if (i > 0)
                            out << ", ";
                        const auto &p = m.params[i];
                        out << cppParamTypeForObjc(p.type, module, ns) << " " << toCamelCase(p.name);
                    }
                    out << ") override {\n";
                    out << "    __weak id<" << objcProto << "> weakDelegate = delegate_;\n";
                    for (const auto &p : m.params) {
                        const std::string pName = toCamelCase(p.name);
                        out << "    " << objcType(p.type, module) << (isObjcPrimitive(p.type, module) ? " " : "")
                            << "objc_" << pName << " = " << cppToObjcExpr(p.type, pName, module, ns, false)
                            << ";\n";
                    }
                    auto emitInvoke = [&](const char *indent) {
                        out << indent << "id<" << objcProto << "> strongDelegate = weakDelegate;\n";
                        out << indent << "if (strongDelegate == nil) return;\n";
                        out << indent << "[strongDelegate " << toCamelCase(m.name);
                        for (size_t i = 0; i < m.params.size(); ++i) {
                            const std::string pName = toCamelCase(m.params[i].name);
                            if (i == 0) {
                                out << ":objc_" << pName;
                            } else {
                                out << " " << pName << ":objc_" << pName;
                            }
                        }
                        out << "];\n";
                    };
                    if (m.thread == CallbackThread::Main) {
                        out << "    unicxx::bridge::dispatchToMainQueue(^{\n";
                        emitInvoke("      ");
                        out << "    });\n";
                    } else {
                        emitInvoke("    ");
                    }
                    out << "  }\n";
                }
                out << "\n private:\n";
                out << "  __weak id<" << objcProto << "> delegate_;\n";
                out << "};\n\n";
                out << "}  // namespace\n\n";
                out << "std::shared_ptr<" << ns << "::" << cb.name << "> makeObjc" << cb.name
                    << "Adapter(id<" << objcProto << "> delegate) {\n";
                out << "  return std::make_shared<Objc" << cb.name << "Adapter>(delegate);\n";
                out << "}\n\n";
                out << "}  // namespace " << ns << "::apple\n";
                files.push_back({appleDir + objcProto + "Adapter.mm", out.str()});
            }
        }

        // 5. Interfaces (one .h with forward declarations + one .mm implementation)
        for (const auto &iface : module.interfaces) {
            const std::string objcClass = resolveObjcTypeName(module, iface.name);
            publicHeaders.push_back(objcClass + ".h");
            const std::vector<ParamSpec> emptyParams;
            const auto &initParams = iface.init.has_value() ? iface.init->params : emptyParams;

            ObjcHeaderDeps deps;
            for (const auto &p : initParams) {
                collectObjcHeaderDeps(p.type, module, deps);
            }
            for (const auto &m : iface.methods) {
                for (const auto &p : m.params) {
                    collectObjcHeaderDeps(p.type, module, deps);
                }
                collectObjcHeaderDeps(m.returnType, module, deps);
            }
            deps.fwdClasses.erase(objcClass);

            {
                std::ostringstream out;
                out << "// Auto-generated by unicxx-idlgen. Do not edit manually.\n";
                out << "#import <Foundation/Foundation.h>\n";
                emitObjcHeaderDeps(out, deps);
                out << "\nNS_ASSUME_NONNULL_BEGIN\n\n";
                out << "__attribute__((visibility(\"default\")))\n";
                out << "@interface " << objcClass << " : NSObject\n";
                if (initParams.empty()) {
                    out << "- (instancetype)init;\n";
                } else {
                    out << "- (instancetype)init NS_UNAVAILABLE;\n";
                    out << objcInitSignature(initParams, module) << ";\n";
                }
                for (const auto &m : iface.methods) {
                    out << objcMethodSignature(m.name, m.params, m.returnType, module) << ";\n";
                }
                out << "@end\n\n";
                out << "NS_ASSUME_NONNULL_END\n";
                files.push_back({appleDir + objcClass + ".h", out.str()});
            }

            {
                std::ostringstream out;
                out << "// Auto-generated by unicxx-idlgen. Do not edit manually.\n";
                out << "#import \"" << objcClass << ".h\"\n";
                if (hasPublicStructs || !module.callbacks.empty()) {
                    out << "#import \"" << privateHeader << "\"\n";
                }
                out << "#import \"" << module.moduleName << "/" << toSnakeCase(iface.name) << ".h\"\n";
                out << "#import \"unicxx/platform/apple/apple_objc_helper.h\"\n\n";
                out << "#import <memory>\n\n";
                out << "@interface " << objcClass << " () {\n";
                out << "  std::shared_ptr<" << ns << "::" << iface.name << "> _native;\n";
                out << "}\n";
                out << "- (instancetype)initWithNative:(std::shared_ptr<" << ns << "::" << iface.name
                    << ">)native;\n";
                out << "@end\n\n";
                out << "@implementation " << objcClass << "\n\n";
                out << objcInitSignature(initParams, module) << " {\n";
                out << "  return [self initWithNative:" << ns << "::" << iface.name << "::create(";
                for (size_t i = 0; i < initParams.size(); ++i) {
                    if (i > 0)
                        out << ", ";
                    out << objcArgToCppExpr(initParams[i], module, ns);
                }
                out << ")];\n";
                out << "}\n\n";
                out << "- (instancetype)initWithNative:(std::shared_ptr<" << ns << "::" << iface.name
                    << ">)native {\n";
                out << "  self = [super init];\n";
                out << "  if (self) {\n";
                out << "    _native = std::move(native);\n";
                out << "  }\n";
                out << "  return self;\n";
                out << "}\n\n";
                out << "- (void)dealloc {\n";
                out << "  if (_native) {\n";
                for (const auto &m : iface.methods) {
                    if (toCamelCase(m.name) == "destroy" && m.params.empty()) {
                        out << "    _native->destroy();\n";
                    }
                }
                out << "    _native.reset();\n";
                out << "  }\n";
                out << "}\n\n";

                for (const auto &m : iface.methods) {
                    const std::string methodName = toCamelCase(m.name);
                    out << objcMethodSignature(m.name, m.params, m.returnType, module) << " {\n";
                    out << "  if (!_native) return"
                        << (m.returnType.kind == TypeRef::Kind::Void ? "" : " {}") << ";\n";
                    out << "  _native->" << methodName << "(";
                    for (size_t i = 0; i < m.params.size(); ++i) {
                        if (i > 0)
                            out << ", ";
                        out << objcArgToCppExpr(m.params[i], module, ns);
                    }
                    out << ");\n";
                    if (methodName == "destroy") {
                        out << "  _native.reset();\n";
                    }
                    out << "}\n\n";
                }
                out << "@end\n";
                files.push_back({appleDir + objcClass + ".mm", out.str()});
            }
        }

        // 6. Umbrella pure Objective-C header
        {
            std::ostringstream out;
            out << "// Auto-generated by unicxx-idlgen. Do not edit manually.\n";
            for (const auto &h : publicHeaders) {
                out << "#import \"" << h << "\"\n";
            }
            files.push_back({appleDir + prefix + ".h", out.str()});
        }

        return files;
    }
};

}  // namespace

std::unique_ptr<ICodeGenerator> createAppleGenerator() {
    return std::make_unique<AppleGenerator>();
}

}  // namespace unicxx::idl
