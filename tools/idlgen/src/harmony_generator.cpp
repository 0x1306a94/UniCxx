#include "generator.h"

#include <sstream>

namespace unicxx::idl {

namespace {

enum class HarmonyOutputMode {
    All,
    ArkTsOnly,
    NapiOnly,
};

std::string tsType(const TypeRef &type) {
    switch (type.kind) {
        case TypeRef::Kind::Void:
            return "void";
        case TypeRef::Kind::Bool:
            return "boolean";
        case TypeRef::Kind::I32:
        case TypeRef::Kind::I64:
        case TypeRef::Kind::F64:
            return "number";
        case TypeRef::Kind::String:
            return "string";
        case TypeRef::Kind::Bytes:
            return "ArrayBuffer";
        case TypeRef::Kind::List:
            return tsType(type.typeArgs[0]) + "[]";
        case TypeRef::Kind::Map:
            return "Record<string, " + tsType(type.typeArgs[1]) + ">";
        case TypeRef::Kind::Optional:
            return tsType(type.typeArgs[0]) + " | undefined";
        case TypeRef::Kind::Named:
            return type.name;
    }
    return "void";
}

std::string cppTypeForNapi(const TypeRef &type, const ModuleSpec &module, const std::string &ns) {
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
            return "std::vector<" + cppTypeForNapi(type.typeArgs[0], module, ns) + ">";
        case TypeRef::Kind::Map:
            return "std::map<std::string, " + cppTypeForNapi(type.typeArgs[1], module, ns) + ">";
        case TypeRef::Kind::Optional:
            return "std::optional<" + cppTypeForNapi(type.typeArgs[0], module, ns) + ">";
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

std::string cppParamTypeForNapi(const TypeRef &type,
                                const ModuleSpec &module,
                                const std::string &ns) {
    switch (type.kind) {
        case TypeRef::Kind::Bool:
        case TypeRef::Kind::I32:
        case TypeRef::Kind::I64:
        case TypeRef::Kind::F64:
            return cppTypeForNapi(type, module, ns);
        case TypeRef::Kind::Named:
            if (module.hasEnum(type.name) || module.hasCallback(type.name)) {
                return cppTypeForNapi(type, module, ns);
            }
            return "const " + cppTypeForNapi(type, module, ns) + "&";
        default:
            return "const " + cppTypeForNapi(type, module, ns) + "&";
    }
}

std::string cppToNapiExpr(const TypeRef &type,
                          const std::string &expr,
                          const ModuleSpec &module,
                          const std::string &ns) {
    switch (type.kind) {
        case TypeRef::Kind::Bool:
        case TypeRef::Kind::I32:
        case TypeRef::Kind::I64:
        case TypeRef::Kind::F64:
        case TypeRef::Kind::String:
        case TypeRef::Kind::Bytes:
            return "unicxx::bridge::toNapi(env, " + expr + ")";
        case TypeRef::Kind::Named:
            if (module.hasEnum(type.name)) {
                return "unicxx::bridge::toNapi(env, static_cast<int32_t>(" + expr + "))";
            }
            return ns + "::napi::toNapi" + type.name + "(env, " + expr + ")";
        default:
            return "nullptr";
    }
}

std::string napiArgToCppExpr(const TypeRef &type,
                             const std::string &argExpr,
                             const ModuleSpec &module,
                             const std::string &ns) {
    switch (type.kind) {
        case TypeRef::Kind::Bool:
            return "unicxx::bridge::fromNapiBool(env, " + argExpr + ")";
        case TypeRef::Kind::I32:
            return "unicxx::bridge::fromNapiInt32(env, " + argExpr + ")";
        case TypeRef::Kind::I64:
            return "unicxx::bridge::fromNapiInt64(env, " + argExpr + ")";
        case TypeRef::Kind::F64:
            return "unicxx::bridge::fromNapiDouble(env, " + argExpr + ")";
        case TypeRef::Kind::String:
            return "unicxx::bridge::fromNapiString(env, " + argExpr + ")";
        case TypeRef::Kind::Bytes:
            return "unicxx::bridge::fromNapiBytes(env, " + argExpr + ")";
        case TypeRef::Kind::Named:
            if (module.hasEnum(type.name)) {
                return "static_cast<" + ns + "::" + type.name +
                    ">(unicxx::bridge::fromNapiInt32(env, " + argExpr + "))";
            }
            if (module.hasCallback(type.name)) {
                return ns + "::napi::makeNapi" + type.name + "Adapter(env, " + argExpr + ")";
            }
            return ns + "::napi::fromNapi" + type.name + "(env, " + argExpr + ")";
        default:
            return {};
    }
}

void emitModuleDtsNamespace(std::ostringstream &out, const ModuleSpec &module) {
    out << "  export namespace " << module.moduleName << " {\n";

    for (const auto &e : module.enums) {
        if (e.internal) {
            continue;
        }
        out << "    export enum " << e.name << " {\n";
        for (size_t i = 0; i < e.values.size(); ++i) {
            out << "      " << e.values[i].name << " = " << e.values[i].value << ",\n";
        }
        out << "    }\n\n";
    }

    for (const auto &s : module.structs) {
        if (s.internal) {
            continue;
        }
        out << "    export interface " << s.name << " {\n";
        for (const auto &f : s.fields) {
            if (f.type.kind == TypeRef::Kind::Optional) {
                out << "      " << toCamelCase(f.name) << "?: " << tsType(f.type.typeArgs[0]) << ";\n";
            } else {
                out << "      " << toCamelCase(f.name) << ": " << tsType(f.type) << ";\n";
            }
        }
        out << "    }\n\n";
    }

    for (const auto &cb : module.callbacks) {
        out << "    export interface " << cb.name << " {\n";
        for (const auto &m : cb.methods) {
            out << "      " << toCamelCase(m.name) << "(";
            for (size_t i = 0; i < m.params.size(); ++i) {
                if (i > 0)
                    out << ", ";
                out << toCamelCase(m.params[i].name) << ": " << tsType(m.params[i].type);
            }
            out << "): void;\n";
        }
        out << "    }\n\n";
    }

    for (const auto &iface : module.interfaces) {
        const std::vector<ParamSpec> emptyParams;
        const auto &initParams = iface.init.has_value() ? iface.init->params : emptyParams;
        bool hasDispose = false;

        out << "    export class " << iface.name << " {\n";
        out << "      constructor(";
        for (size_t i = 0; i < initParams.size(); ++i) {
            if (i > 0)
                out << ", ";
            out << toCamelCase(initParams[i].name) << ": " << tsType(initParams[i].type);
        }
        out << ");\n";
        for (const auto &m : iface.methods) {
            const std::string methodName = toCamelCase(m.name);
            if (methodName == "dispose") {
                hasDispose = true;
            }
            out << "      " << methodName << "(";
            for (size_t i = 0; i < m.params.size(); ++i) {
                if (i > 0)
                    out << ", ";
                out << toCamelCase(m.params[i].name) << ": " << tsType(m.params[i].type);
            }
            out << "): " << tsType(m.returnType) << ";\n";
        }
        if (!hasDispose) {
            out << "      dispose(): void;\n";
        }
        out << "    }\n\n";
    }

    out << "  }\n";
}

class HarmonyGenerator final : public ICodeGenerator {
  public:
    explicit HarmonyGenerator(HarmonyOutputMode mode)
        : mode_(mode) {
    }

    std::vector<GeneratedFile> generate(const ModuleSpec &module) const override {
        const std::string ns = resolveCppNamespace(module);
        const std::string modulePascal = toPascalCase(module.moduleName);
        const std::string harPrefix =
            (mode_ == HarmonyOutputMode::ArkTsOnly) ? "libunicxx/src/main/" : "harmony/libunicxx/src/main/";
        const std::string dtsPath = harPrefix + "cpp/types/libunicxx/generated/Index.d.ts";
        const std::string napiDir =
            (mode_ == HarmonyOutputMode::NapiOnly) ? "harmony/napi/" : (harPrefix + "cpp/napi/");
        const std::string privateHeader = module.moduleName + "_types_napi.h";

        std::vector<GeneratedFile> files;
        const bool emitArkTs = (mode_ == HarmonyOutputMode::All || mode_ == HarmonyOutputMode::ArkTsOnly);
        const bool emitNapi = (mode_ == HarmonyOutputMode::All || mode_ == HarmonyOutputMode::NapiOnly);

        if (emitArkTs) {
            files.push_back(generateMergedHarmonyDts({module}, dtsPath));
        }

        if (emitNapi) {
            bool hasPublicEnums = false;
            for (const auto &e : module.enums) {
                if (!e.internal) {
                    hasPublicEnums = true;
                    break;
                }
            }
            bool hasPublicStructs = false;
            for (const auto &s : module.structs) {
                if (!s.internal) {
                    hasPublicStructs = true;
                    break;
                }
            }

            // 1. Private N-API conversion declarations header (forward declarations only)
            if (hasPublicStructs || !module.callbacks.empty()) {
                std::ostringstream out;
                out << "// Auto-generated by unicxx-idlgen. Do not edit manually.\n";
                out << "#pragma once\n\n";
                out << "#include <memory>\n";
                out << "#include <napi/native_api.h>\n\n";
                out << "namespace " << ns << " {\n";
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
                out << "namespace " << ns << "::napi {\n\n";
                for (const auto &s : module.structs) {
                    if (s.internal) {
                        continue;
                    }
                    out << "napi_value toNapi" << s.name << "(napi_env env, const " << ns << "::" << s.name
                        << "& src);\n";
                }
                for (const auto &cb : module.callbacks) {
                    out << "std::shared_ptr<" << ns << "::" << cb.name << "> makeNapi" << cb.name
                        << "Adapter(napi_env env, napi_value jsObserver);\n";
                }
                out << "\n}  // namespace " << ns << "::napi\n";
                files.push_back({napiDir + privateHeader, out.str()});
            }

            // 2. Enum N-API registration
            if (hasPublicEnums) {
                std::ostringstream out;
                out << "// Auto-generated by unicxx-idlgen. Do not edit manually.\n";
                for (const auto &e : module.enums) {
                    if (e.internal) {
                        continue;
                    }
                    out << "#include \"" << module.moduleName << "/" << toSnakeCase(e.name) << ".h\"\n";
                }
                out << "\n#include <cstdint>\n";
                out << "#include <napi/native_api.h>\n\n";
                out << "namespace " << ns << "::napi {\n\n";
                out << "void InitEnums(napi_env env, napi_value moduleExports) {\n";
                out << "  napi_value val = nullptr;\n";
                for (const auto &e : module.enums) {
                    if (e.internal) {
                        continue;
                    }
                    out << "  {\n";
                    out << "    napi_value enumObj = nullptr;\n";
                    out << "    napi_create_object(env, &enumObj);\n";
                    for (const auto &v : e.values) {
                        out << "    napi_create_int32(env, static_cast<int32_t>(" << ns << "::" << e.name
                            << "::" << toPascalCase(v.name) << "), &val);\n";
                        out << "    napi_set_named_property(env, enumObj, \"" << v.name << "\", val);\n";
                    }
                    out << "    napi_set_named_property(env, moduleExports, \"" << e.name
                        << "\", enumObj);\n";
                    out << "  }\n";
                }
                out << "}\n\n";
                out << "}  // namespace " << ns << "::napi\n";
                files.push_back({napiDir + module.moduleName + "_enums_napi.cpp", out.str()});
            }

            // 3. Struct N-API converters (one .cpp per struct)
            for (const auto &s : module.structs) {
                if (s.internal) {
                    continue;
                }
                std::ostringstream out;
                out << "// Auto-generated by unicxx-idlgen. Do not edit manually.\n";
                out << "#include \"" << privateHeader << "\"\n";
                out << "#include \"" << module.moduleName << "/" << toSnakeCase(s.name) << ".h\"\n";
                out << "#include \"unicxx/platform/harmony/harmony_napi_helper.h\"\n\n";
                out << "namespace " << ns << "::napi {\n\n";
                out << "napi_value toNapi" << s.name << "(napi_env env, const " << ns << "::" << s.name
                    << "& src) {\n";
                out << "  napi_value obj = nullptr;\n";
                out << "  napi_create_object(env, &obj);\n";
                for (const auto &f : s.fields) {
                    const std::string fieldName = toCamelCase(f.name);
                    if (f.type.kind == TypeRef::Kind::List) {
                        out << "  {\n";
                        out << "    napi_value arr = nullptr;\n";
                        out << "    napi_create_array_with_length(env, src." << fieldName
                            << ".size(), &arr);\n";
                        out << "    for (uint32_t i = 0; i < src." << fieldName << ".size(); ++i) {\n";
                        out << "      napi_set_element(env, arr, i, "
                            << cppToNapiExpr(f.type.typeArgs[0], "src." + fieldName + "[i]", module, ns)
                            << ");\n";
                        out << "    }\n";
                        out << "    napi_set_named_property(env, obj, \"" << fieldName << "\", arr);\n";
                        out << "  }\n";
                    } else if (f.type.kind == TypeRef::Kind::Map) {
                        out << "  {\n";
                        out << "    napi_value mapObj = nullptr;\n";
                        out << "    napi_create_object(env, &mapObj);\n";
                        out << "    for (const auto& [k, v] : src." << fieldName << ") {\n";
                        out << "      napi_set_named_property(env, mapObj, k.c_str(), "
                            << cppToNapiExpr(f.type.typeArgs[1], "v", module, ns) << ");\n";
                        out << "    }\n";
                        out << "    napi_set_named_property(env, obj, \"" << fieldName
                            << "\", mapObj);\n";
                        out << "  }\n";
                    } else if (f.type.kind == TypeRef::Kind::Optional) {
                        out << "  if (src." << fieldName << ".has_value()) {\n";
                        out << "    napi_set_named_property(env, obj, \"" << fieldName << "\", "
                            << cppToNapiExpr(f.type.typeArgs[0], "*src." + fieldName, module, ns)
                            << ");\n";
                        out << "  }\n";
                    } else {
                        out << "  napi_set_named_property(env, obj, \"" << fieldName << "\", "
                            << cppToNapiExpr(f.type, "src." + fieldName, module, ns) << ");\n";
                    }
                }
                out << "  return obj;\n";
                out << "}\n\n";
                out << "}  // namespace " << ns << "::napi\n";
                files.push_back({napiDir + toSnakeCase(s.name) + "_napi.cpp", out.str()});
            }

            // 4. Callback TSFN adapters (one .cpp per callback)
            for (const auto &cb : module.callbacks) {
                std::ostringstream out;
                out << "// Auto-generated by unicxx-idlgen. Do not edit manually.\n";
                out << "#include \"" << privateHeader << "\"\n";
                out << "#include \"" << module.moduleName << "/" << toSnakeCase(cb.name) << ".h\"\n";
                for (const auto &m : cb.methods) {
                    for (const auto &p : m.params) {
                        if (p.type.kind == TypeRef::Kind::Named) {
                            out << "#include \"" << module.moduleName << "/"
                                << toSnakeCase(p.type.name) << ".h\"\n";
                        }
                    }
                }
                out << "#include \"unicxx/platform/harmony/harmony_napi_helper.h\"\n\n";
                out << "#include <atomic>\n";
                out << "#include <memory>\n";
                out << "#include <utility>\n\n";
                out << "namespace " << ns << "::napi {\n";
                out << "namespace {\n\n";

                out << "struct ObserverRefBox {\n";
                out << "  napi_ref ref = nullptr;\n";
                out << "  std::atomic<int> tsfnCount{0};\n";
                out << "};\n\n";
                out << "void FinalizeObserverRef(napi_env env, void* finalizeData, void* /*hint*/) {\n";
                out << "  auto* box = static_cast<ObserverRefBox*>(finalizeData);\n";
                out << "  if (box != nullptr && box->tsfnCount.fetch_sub(1, std::memory_order_acq_rel) == 1) {\n";
                out << "    if (env != nullptr && box->ref != nullptr) {\n";
                out << "      napi_delete_reference(env, box->ref);\n";
                out << "    }\n";
                out << "    delete box;\n";
                out << "  }\n";
                out << "}\n\n";

                for (const auto &m : cb.methods) {
                    const std::string methodPascal = toPascalCase(m.name);
                    out << "struct " << cb.name << methodPascal << "Payload {\n";
                    for (const auto &p : m.params) {
                        out << "  " << cppTypeForNapi(p.type, module, ns) << " "
                            << toCamelCase(p.name) << ";\n";
                    }
                    out << "};\n\n";

                    out << "void CallJs_" << cb.name << "_" << methodPascal
                        << "(napi_env env, napi_value jsCallback, void* context, void* data) {\n";
                    out << "  std::unique_ptr<" << cb.name << methodPascal << "Payload> payload("
                        << "static_cast<" << cb.name << methodPascal << "Payload*>(data));\n";
                    out << "  if (env == nullptr || jsCallback == nullptr) return;\n";
                    out << "  napi_value receiver = nullptr;\n";
                    out << "  auto* box = static_cast<ObserverRefBox*>(context);\n";
                    out << "  if (box != nullptr && box->ref != nullptr) {\n";
                    out << "    napi_get_reference_value(env, box->ref, &receiver);\n";
                    out << "  }\n";
                    out << "  if (receiver == nullptr) {\n";
                    out << "    napi_get_undefined(env, &receiver);\n";
                    out << "  }\n";
                    if (m.params.empty()) {
                        out << "  napi_call_function(env, receiver, jsCallback, 0, nullptr, nullptr);\n";
                    } else {
                        out << "  napi_value argv[" << m.params.size() << "] = {\n";
                        for (const auto &p : m.params) {
                            out << "    "
                                << cppToNapiExpr(p.type, "payload->" + toCamelCase(p.name), module, ns)
                                << ",\n";
                        }
                        out << "  };\n";
                        out << "  napi_call_function(env, receiver, jsCallback, " << m.params.size()
                            << ", argv, nullptr);\n";
                    }
                    out << "}\n\n";
                }

                out << "class Napi" << cb.name << "Adapter final : public " << ns << "::" << cb.name
                    << " {\n";
                out << " public:\n";
                out << "  Napi" << cb.name << "Adapter(napi_env env, napi_value jsObserver) {\n";
                out << "    if (env == nullptr || jsObserver == nullptr) return;\n";
                out << "    auto* refBox = new ObserverRefBox{};\n";
                out << "    napi_create_reference(env, jsObserver, 1, &refBox->ref);\n";
                for (const auto &m : cb.methods) {
                    const std::string methodName = toCamelCase(m.name);
                    const std::string methodPascal = toPascalCase(m.name);
                    out << "    {\n";
                    out << "      napi_value fn = nullptr;\n";
                    out << "      if (napi_get_named_property(env, jsObserver, \"" << methodName
                        << "\", &fn) == napi_ok && fn != nullptr) {\n";
                    out << "        napi_valuetype type = napi_undefined;\n";
                    out << "        if (napi_typeof(env, fn, &type) == napi_ok && type == napi_function) {\n";
                    out << "          napi_value resName = unicxx::bridge::toNapi(env, std::string(\""
                        << cb.name << "." << methodName << "\"));\n";
                    out << "          refBox->tsfnCount.fetch_add(1, std::memory_order_relaxed);\n";
                    out << "          napi_threadsafe_function tsfn = nullptr;\n";
                    out << "          if (napi_create_threadsafe_function(env, fn, nullptr, resName, 0, 1, "
                           "refBox, &FinalizeObserverRef, refBox, &CallJs_"
                        << cb.name << "_" << methodPascal << ", &tsfn) == napi_ok) {\n";
                    out << "            tsfn_" << methodName
                        << "_ = unicxx::bridge::NapiThreadSafeCallback(tsfn);\n";
                    out << "          } else {\n";
                    out << "            refBox->tsfnCount.fetch_sub(1, std::memory_order_relaxed);\n";
                    out << "          }\n";
                    out << "        }\n";
                    out << "      }\n";
                    out << "    }\n";
                }
                out << "    if (refBox->tsfnCount.load(std::memory_order_relaxed) == 0) {\n";
                out << "      if (refBox->ref != nullptr) {\n";
                out << "        napi_delete_reference(env, refBox->ref);\n";
                out << "      }\n";
                out << "      delete refBox;\n";
                out << "    }\n";
                out << "  }\n\n";

                out << "  ~Napi" << cb.name << "Adapter() override {\n";
                for (const auto &m : cb.methods) {
                    out << "    tsfn_" << toCamelCase(m.name) << "_.release();\n";
                }
                out << "  }\n\n";

                for (const auto &m : cb.methods) {
                    const std::string methodName = toCamelCase(m.name);
                    const std::string methodPascal = toPascalCase(m.name);
                    out << "  void " << methodName << "(";
                    for (size_t i = 0; i < m.params.size(); ++i) {
                        if (i > 0)
                            out << ", ";
                        out << cppParamTypeForNapi(m.params[i].type, module, ns) << " "
                            << toCamelCase(m.params[i].name);
                    }
                    out << ") override {\n";
                    out << "    auto* payload = new " << cb.name << methodPascal << "Payload{";
                    for (size_t i = 0; i < m.params.size(); ++i) {
                        if (i > 0)
                            out << ", ";
                        out << toCamelCase(m.params[i].name);
                    }
                    out << "};\n";
                    out << "    if (!tsfn_" << methodName << "_.callOnMainThread(payload)) {\n";
                    out << "      delete payload;\n";
                    out << "    }\n";
                    out << "  }\n\n";
                }

                out << " private:\n";
                for (const auto &m : cb.methods) {
                    out << "  unicxx::bridge::NapiThreadSafeCallback tsfn_" << toCamelCase(m.name)
                        << "_;\n";
                }
                out << "};\n\n";
                out << "}  // namespace\n\n";
                out << "std::shared_ptr<" << ns << "::" << cb.name << "> makeNapi" << cb.name
                    << "Adapter(napi_env env, napi_value jsObserver) {\n";
                out << "  return std::make_shared<Napi" << cb.name << "Adapter>(env, jsObserver);\n";
                out << "}\n\n";
                out << "}  // namespace " << ns << "::napi\n";
                files.push_back({napiDir + toSnakeCase(cb.name) + "_adapter_napi.cpp", out.str()});
            }

            // 5. One N-API class wrapper .cpp per interface (real napi_define_class + wrap/unwrap)
            for (const auto &iface : module.interfaces) {
                const std::vector<ParamSpec> emptyParams;
                const auto &initParams = iface.init.has_value() ? iface.init->params : emptyParams;

                std::ostringstream out;
                out << "// Auto-generated by unicxx-idlgen. Do not edit manually.\n";
                if (hasPublicStructs || !module.callbacks.empty()) {
                    out << "#include \"" << privateHeader << "\"\n";
                }
                out << "#include \"" << module.moduleName << "/" << toSnakeCase(iface.name) << ".h\"\n";
                out << "#include \"unicxx/platform/harmony/harmony_napi_helper.h\"\n\n";
                out << "#include <memory>\n";
                out << "#include <napi/native_api.h>\n\n";
                out << "namespace " << ns << "::napi {\n";
                out << "namespace {\n\n";

                out << "using NativePtr = std::shared_ptr<" << ns << "::" << iface.name << ">;\n\n";
                out << "void Finalize" << iface.name
                    << "(napi_env /*env*/, void* nativeData, void* /*hint*/) {\n";
                out << "  auto* holder = static_cast<NativePtr*>(nativeData);\n";
                out << "  delete holder;\n";
                out << "}\n\n";

                out << "napi_value Constructor(napi_env env, napi_callback_info info) {\n";
                out << "  napi_value jsThis = nullptr;\n";
                if (initParams.empty()) {
                    out << "  napi_get_cb_info(env, info, nullptr, nullptr, &jsThis, nullptr);\n";
                    out << "  auto instance = " << ns << "::" << iface.name << "::create();\n";
                } else {
                    out << "  size_t argc = " << initParams.size() << ";\n";
                    out << "  napi_value args[" << initParams.size() << "] = {};\n";
                    out << "  napi_get_cb_info(env, info, &argc, args, &jsThis, nullptr);\n";
                    out << "  auto instance = " << ns << "::" << iface.name << "::create(";
                    for (size_t i = 0; i < initParams.size(); ++i) {
                        if (i > 0)
                            out << ", ";
                        out << napiArgToCppExpr(initParams[i].type, "args[" + std::to_string(i) + "]",
                                                module, ns);
                    }
                    out << ");\n";
                }
                out << "  auto* holder = new NativePtr(std::move(instance));\n";
                out << "  napi_wrap(env, jsThis, holder, &Finalize" << iface.name
                    << ", nullptr, nullptr);\n";
                out << "  return jsThis;\n";
                out << "}\n\n";

                for (const auto &m : iface.methods) {
                    const std::string methodName = toCamelCase(m.name);
                    const std::string methodPascal = toPascalCase(m.name);
                    out << "napi_value Method_" << methodPascal
                        << "(napi_env env, napi_callback_info info) {\n";
                    out << "  napi_value jsThis = nullptr;\n";
                    if (m.params.empty()) {
                        out << "  napi_get_cb_info(env, info, nullptr, nullptr, &jsThis, nullptr);\n";
                    } else {
                        out << "  size_t argc = " << m.params.size() << ";\n";
                        out << "  napi_value args[" << m.params.size() << "] = {};\n";
                        out << "  napi_get_cb_info(env, info, &argc, args, &jsThis, nullptr);\n";
                    }
                    out << "  NativePtr* holder = nullptr;\n";
                    out << "  if (napi_unwrap(env, jsThis, reinterpret_cast<void**>(&holder)) != napi_ok || "
                           "holder == nullptr || !(*holder)) {\n";
                    out << "    return nullptr;\n";
                    out << "  }\n";
                    if (m.returnType.kind == TypeRef::Kind::Void) {
                        out << "  (*holder)->" << methodName << "(";
                        for (size_t i = 0; i < m.params.size(); ++i) {
                            if (i > 0)
                                out << ", ";
                            out << napiArgToCppExpr(m.params[i].type, "args[" + std::to_string(i) + "]",
                                                    module, ns);
                        }
                        out << ");\n";
                        if (methodName == "destroy") {
                            out << "  holder->reset();\n";
                        }
                        out << "  return nullptr;\n";
                    } else {
                        out << "  auto result = (*holder)->" << methodName << "(";
                        for (size_t i = 0; i < m.params.size(); ++i) {
                            if (i > 0)
                                out << ", ";
                            out << napiArgToCppExpr(m.params[i].type, "args[" + std::to_string(i) + "]",
                                                    module, ns);
                        }
                        out << ");\n";
                        out << "  return " << cppToNapiExpr(m.returnType, "result", module, ns) << ";\n";
                    }
                    out << "}\n\n";
                }

                bool hasDisposeMethod = false;
                for (const auto &m : iface.methods) {
                    if (toCamelCase(m.name) == "dispose") {
                        hasDisposeMethod = true;
                        break;
                    }
                }
                if (!hasDisposeMethod) {
                    out << "napi_value Method_Dispose(napi_env env, napi_callback_info info) {\n";
                    out << "  napi_value jsThis = nullptr;\n";
                    out << "  napi_get_cb_info(env, info, nullptr, nullptr, &jsThis, nullptr);\n";
                    out << "  NativePtr* holder = nullptr;\n";
                    out << "  if (napi_unwrap(env, jsThis, reinterpret_cast<void**>(&holder)) == napi_ok && "
                           "holder != nullptr) {\n";
                    out << "    holder->reset();\n";
                    out << "  }\n";
                    out << "  return nullptr;\n";
                    out << "}\n\n";
                }

                out << "}  // namespace\n\n";
                out << "napi_value Bind" << iface.name << "(napi_env env, napi_value moduleExports) {\n";
                out << "  napi_property_descriptor props[] = {\n";
                for (const auto &m : iface.methods) {
                    out << "    {\"" << toCamelCase(m.name)
                        << "\", nullptr, &Method_" << toPascalCase(m.name)
                        << ", nullptr, nullptr, nullptr, napi_default, nullptr},\n";
                }
                if (!hasDisposeMethod) {
                    out << "    {\"dispose\", nullptr, &Method_Dispose, nullptr, nullptr, nullptr, "
                           "napi_default, nullptr},\n";
                }
                const size_t propCount = iface.methods.size() + (hasDisposeMethod ? 0 : 1);
                out << "  };\n";
                out << "  napi_value ctor = nullptr;\n";
                out << "  if (napi_define_class(env, \"" << iface.name
                    << "\", NAPI_AUTO_LENGTH, &Constructor, nullptr, " << propCount
                    << ", props, &ctor) == napi_ok) {\n";
                out << "    napi_set_named_property(env, moduleExports, \"" << iface.name
                    << "\", ctor);\n";
                out << "  }\n";
                out << "  return moduleExports;\n";
                out << "}\n\n";
                out << "}  // namespace " << ns << "::napi\n";
                files.push_back({napiDir + toSnakeCase(iface.name) + "_napi.cpp", out.str()});
            }

            // 6. Module N-API register: mounts exports["unicxx"]["<module>"]
            {
                std::ostringstream out;
                out << "// Auto-generated by unicxx-idlgen. Do not edit manually.\n";
                out << "#include <napi/native_api.h>\n\n";
                if (hasPublicEnums || !module.interfaces.empty()) {
                    out << "namespace " << ns << "::napi {\n";
                    if (hasPublicEnums) {
                        out << "void InitEnums(napi_env env, napi_value moduleExports);\n";
                    }
                    for (const auto &iface : module.interfaces) {
                        out << "napi_value Bind" << iface.name
                            << "(napi_env env, napi_value moduleExports);\n";
                    }
                    out << "}  // namespace " << ns << "::napi\n\n";
                }
                out << "namespace unicxx::registry {\n\n";
                out << "napi_value Register" << modulePascal
                    << "Napi(napi_env env, napi_value unicxxExports) {\n";
                out << "  napi_value moduleExports = nullptr;\n";
                out << "  napi_create_object(env, &moduleExports);\n";
                out << "  napi_set_named_property(env, unicxxExports, \"" << module.moduleName
                    << "\", moduleExports);\n";
                if (hasPublicEnums) {
                    out << "  " << ns << "::napi::InitEnums(env, moduleExports);\n";
                }
                for (const auto &iface : module.interfaces) {
                    out << "  " << ns << "::napi::Bind" << iface.name << "(env, moduleExports);\n";
                }
                out << "  return unicxxExports;\n";
                out << "}\n\n";
                out << "}  // namespace unicxx::registry\n";
                files.push_back({napiDir + module.moduleName + "_napi_register.cpp", out.str()});
            }
        }

        return files;
    }

  private:
    HarmonyOutputMode mode_;
};

}  // namespace

GeneratedFile generateMergedHarmonyDts(const std::vector<ModuleSpec> &modules,
                                       const std::string &relativePath) {
    std::ostringstream out;
    out << "// Auto-generated by unicxx-idlgen. Do not edit manually.\n\n";
    out << "export declare namespace unicxx {\n";
    for (size_t i = 0; i < modules.size(); ++i) {
        if (i > 0) {
            out << "\n";
        }
        emitModuleDtsNamespace(out, modules[i]);
    }
    out << "}\n";
    return {relativePath, out.str()};
}

std::unique_ptr<ICodeGenerator> createHarmonyGenerator() {
    return std::make_unique<HarmonyGenerator>(HarmonyOutputMode::All);
}

std::unique_ptr<ICodeGenerator> createHarmonyArkTsGenerator() {
    return std::make_unique<HarmonyGenerator>(HarmonyOutputMode::ArkTsOnly);
}

std::unique_ptr<ICodeGenerator> createHarmonyNapiGenerator() {
    return std::make_unique<HarmonyGenerator>(HarmonyOutputMode::NapiOnly);
}

}  // namespace unicxx::idl
