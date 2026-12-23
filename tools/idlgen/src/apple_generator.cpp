#include "generator.h"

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

std::string cppToObjcExpr(const TypeRef &type,
                          const std::string &expr,
                          const ModuleSpec &module,
                          const std::string &ns,
                          bool boxed = false);

std::string cppToObjcExpr(const TypeRef &type,
                          const std::string &expr,
                          const ModuleSpec &module,
                          const std::string &ns,
                          bool boxed) {
    switch (type.kind) {
        case TypeRef::Kind::Bool:
            return boxed ? "@(" + expr + ")" : "(" + expr + " ? YES : NO)";
        case TypeRef::Kind::I32:
            return boxed ? "@(" + expr + ")" : expr;
        case TypeRef::Kind::I64:
            return boxed ? "@(" + expr + ")" : expr;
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
            return "toObjc" + type.name + "(" + expr + ")";
        case TypeRef::Kind::Optional:
            return "(" + expr + ".has_value() ? " +
                cppToObjcExpr(type.typeArgs[0], "*(" + expr + ")", module, ns, true) + " : nil)";
        case TypeRef::Kind::List:
        case TypeRef::Kind::Map:
            return expr;
        case TypeRef::Kind::Void:
            return "";
    }
    return expr;
}

class AppleGenerator final : public ICodeGenerator {
  public:
    std::vector<GeneratedFile> generate(const ModuleSpec &module) const override {
        const std::string baseName = toPascalCase(module.moduleName) + "Bridge";
        return {
            generateHeader(module, baseName),
            generateObjCpp(module, baseName),
        };
    }

  private:
    GeneratedFile generateHeader(const ModuleSpec &module, const std::string &baseName) const {
        std::ostringstream out;
        out << "// Auto-generated by unicxx-idlgen. Do not edit manually.\n";
        out << "#import <Foundation/Foundation.h>\n\n";
        out << "NS_ASSUME_NONNULL_BEGIN\n\n";

        for (const auto &e : module.enums) {
            const std::string objcEnum = resolveObjcTypeName(module, e.name);
            out << "typedef NS_ENUM(NSInteger, " << objcEnum << ") {\n";
            for (size_t i = 0; i < e.values.size(); ++i) {
                out << "    " << objcEnum << toPascalCase(e.values[i]) << " = " << i << ",\n";
            }
            out << "};\n\n";
        }

        for (const auto &s : module.structs) {
            out << "@class " << resolveObjcTypeName(module, s.name) << ";\n";
        }
        if (!module.structs.empty())
            out << "\n";

        for (const auto &s : module.structs) {
            const std::string objcClass = resolveObjcTypeName(module, s.name);
            out << "@interface " << objcClass << " : NSObject\n";
            for (const auto &f : s.fields) {
                out << "@property (" << objcPropertyAttr(f.type, module) << ") "
                    << objcType(f.type, module) << (isObjcPrimitive(f.type, module) ? " " : "")
                    << toCamelCase(f.name) << ";\n";
            }
            out << "@end\n\n";
        }

        for (const auto &cb : module.callbacks) {
            const std::string objcProto = resolveObjcTypeName(module, cb.name);
            out << "@protocol " << objcProto << " <NSObject>\n";
            for (const auto &m : cb.methods) {
                TypeRef voidRet{TypeRef::Kind::Void, {}, {}, {}};
                out << objcMethodSignature(m.name, m.params, voidRet, module) << ";\n";
            }
            out << "@end\n\n";
        }

        for (const auto &iface : module.interfaces) {
            const std::string objcClass = resolveObjcTypeName(module, iface.name);
            out << "@interface " << objcClass << " : NSObject\n";
            out << "- (instancetype)init NS_UNAVAILABLE;\n";
            for (const auto &m : iface.methods) {
                out << objcMethodSignature(m.name, m.params, m.returnType, module) << ";\n";
            }
            out << "@end\n\n";
        }

        out << "NS_ASSUME_NONNULL_END\n";
        return {"apple/" + baseName + ".h", out.str()};
    }

    GeneratedFile generateObjCpp(const ModuleSpec &module, const std::string &baseName) const {
        const std::string ns = resolveCppNamespace(module);
        std::ostringstream out;
        out << "// Auto-generated by unicxx-idlgen. Do not edit manually.\n";
        out << "#import \"" << baseName << ".h\"\n";
        out << "#include \"" << module.moduleName << "_interface.h\"\n";
        out << "#include \"unicxx/platform/apple/apple_objc_helper.h\"\n\n";
        out << "#include <memory>\n\n";

        for (const auto &s : module.structs) {
            out << "@implementation " << resolveObjcTypeName(module, s.name) << "\n@end\n\n";
        }

        out << "namespace {\n\n";

        // Forward declarations for struct converters
        for (const auto &s : module.structs) {
            const std::string objcClass = resolveObjcTypeName(module, s.name);
            out << objcClass << " *toObjc" << s.name << "(const " << ns << "::" << s.name << "& src);\n";
        }
        if (!module.structs.empty())
            out << "\n";

        // Struct converter implementations
        for (const auto &s : module.structs) {
            const std::string objcClass = resolveObjcTypeName(module, s.name);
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
        }

        // Callback adapters
        for (const auto &cb : module.callbacks) {
            const std::string objcProto = resolveObjcTypeName(module, cb.name);
            out << "class Objc" << cb.name << "Adapter final : public " << ns << "::" << cb.name << " {\n";
            out << " public:\n";
            out << "  explicit Objc" << cb.name << "Adapter(id<" << objcProto << "> delegate)\n";
            out << "      : delegate_(delegate) {}\n\n";
            for (const auto &m : cb.methods) {
                out << "  void " << toCamelCase(m.name) << "(";
                for (size_t i = 0; i < m.params.size(); ++i) {
                    if (i > 0)
                        out << ", ";
                    const auto &p = m.params[i];
                    if (p.type.kind == TypeRef::Kind::Bool || p.type.kind == TypeRef::Kind::I32 ||
                        p.type.kind == TypeRef::Kind::I64 || p.type.kind == TypeRef::Kind::F64 ||
                        (p.type.kind == TypeRef::Kind::Named && module.hasEnum(p.type.name))) {
                        out << (p.type.kind == TypeRef::Kind::Bool      ? "bool"
                                    : p.type.kind == TypeRef::Kind::I32 ? "int32_t"
                                    : p.type.kind == TypeRef::Kind::I64 ? "int64_t"
                                    : p.type.kind == TypeRef::Kind::F64 ? "double"
                                                                        : ns + "::" + p.type.name)
                            << " " << toCamelCase(p.name);
                    } else {
                        out << "const " << ns << "::" << p.type.name << "& " << toCamelCase(p.name);
                    }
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
        }

        out << "}  // namespace\n\n";

        // Interface implementations
        for (const auto &iface : module.interfaces) {
            const std::string objcClass = resolveObjcTypeName(module, iface.name);
            out << "@interface " << objcClass << " () {\n";
            out << "  std::shared_ptr<" << ns << "::" << iface.name << "> _native;\n";
            out << "}\n";
            out << "- (instancetype)initWithNative:(std::shared_ptr<" << ns << "::" << iface.name
                << ">)native;\n";
            out << "@end\n\n";

            out << "@implementation " << objcClass << "\n\n";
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
                    const auto &p = m.params[i];
                    const std::string pName = toCamelCase(p.name);
                    if (p.type.kind == TypeRef::Kind::String) {
                        out << "unicxx::bridge::fromNSString(" << pName << ")";
                    } else if (p.type.kind == TypeRef::Kind::Bytes) {
                        out << "unicxx::bridge::fromNSData(" << pName << ")";
                    } else if (p.type.kind == TypeRef::Kind::Named && module.hasCallback(p.type.name)) {
                        out << "std::make_shared<Objc" << p.type.name << "Adapter>(" << pName << ")";
                    } else if (p.type.kind == TypeRef::Kind::Bool) {
                        out << "(" << pName << " == YES)";
                    } else if (p.type.kind == TypeRef::Kind::Named && module.hasEnum(p.type.name)) {
                        out << "static_cast<" << ns << "::" << p.type.name << ">(static_cast<int32_t>("
                            << pName << "))";
                    } else {
                        out << pName;
                    }
                }
                out << ");\n";
                if (methodName == "destroy") {
                    out << "  _native.reset();\n";
                }
                out << "}\n\n";
            }

            out << "@end\n\n";
        }

        return {"apple/" + baseName + ".mm", out.str()};
    }
};

}  // namespace

std::unique_ptr<ICodeGenerator> createAppleGenerator() {
    return std::make_unique<AppleGenerator>();
}

}  // namespace unicxx::idl
