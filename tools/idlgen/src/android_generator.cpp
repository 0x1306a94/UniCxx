#include "generator.h"

#include <cctype>
#include <sstream>

namespace unicxx::idl {

namespace {

std::string kotlinType(const TypeRef &type) {
    switch (type.kind) {
        case TypeRef::Kind::Void:
            return "Unit";
        case TypeRef::Kind::Bool:
            return "Boolean";
        case TypeRef::Kind::I32:
            return "Int";
        case TypeRef::Kind::I64:
            return "Long";
        case TypeRef::Kind::F64:
            return "Double";
        case TypeRef::Kind::String:
            return "String";
        case TypeRef::Kind::Bytes:
            return "ByteArray";
        case TypeRef::Kind::List:
            return "List<" + kotlinType(type.typeArgs[0]) + ">";
        case TypeRef::Kind::Map:
            return "Map<String, " + kotlinType(type.typeArgs[1]) + ">";
        case TypeRef::Kind::Optional:
            return kotlinType(type.typeArgs[0]) + "?";
        case TypeRef::Kind::Named:
            return type.name;
    }
    return "Unit";
}

std::string jniPackagePath(const std::string &javaPackage) {
    std::string path = javaPackage;
    for (char &ch : path) {
        if (ch == '.')
            ch = '/';
    }
    return path;
}

std::string kotlinGetterName(const std::string &camelName) {
    if (camelName.size() >= 3 && camelName[0] == 'i' && camelName[1] == 's' &&
        std::isupper(static_cast<unsigned char>(camelName[2]))) {
        return camelName;
    }
    return "get" + toPascalCase(camelName);
}

bool isPrimitiveJniType(const TypeRef &type) {
    return type.kind == TypeRef::Kind::Bool || type.kind == TypeRef::Kind::I32 ||
        type.kind == TypeRef::Kind::I64 || type.kind == TypeRef::Kind::F64;
}

std::string jniSignatureType(const TypeRef &type, const std::string &pkgPath) {
    switch (type.kind) {
        case TypeRef::Kind::Void:
            return "V";
        case TypeRef::Kind::Bool:
            return "Z";
        case TypeRef::Kind::I32:
            return "I";
        case TypeRef::Kind::I64:
            return "J";
        case TypeRef::Kind::F64:
            return "D";
        case TypeRef::Kind::String:
            return "Ljava/lang/String;";
        case TypeRef::Kind::Bytes:
            return "[B";
        case TypeRef::Kind::List:
            return "Ljava/util/List;";
        case TypeRef::Kind::Map:
            return "Ljava/util/Map;";
        case TypeRef::Kind::Optional:
            if (type.typeArgs[0].kind == TypeRef::Kind::Bool)
                return "Ljava/lang/Boolean;";
            if (type.typeArgs[0].kind == TypeRef::Kind::I32)
                return "Ljava/lang/Integer;";
            if (type.typeArgs[0].kind == TypeRef::Kind::I64)
                return "Ljava/lang/Long;";
            if (type.typeArgs[0].kind == TypeRef::Kind::F64)
                return "Ljava/lang/Double;";
            return jniSignatureType(type.typeArgs[0], pkgPath);
        case TypeRef::Kind::Named:
            return "L" + pkgPath + "/" + type.name + ";";
    }
    return "V";
}

std::string jniCType(const TypeRef &type) {
    switch (type.kind) {
        case TypeRef::Kind::Void:
            return "void";
        case TypeRef::Kind::Bool:
            return "jboolean";
        case TypeRef::Kind::I32:
            return "jint";
        case TypeRef::Kind::I64:
            return "jlong";
        case TypeRef::Kind::F64:
            return "jdouble";
        case TypeRef::Kind::String:
            return "jstring";
        case TypeRef::Kind::Bytes:
            return "jbyteArray";
        default:
            return "jobject";
    }
}

std::string cppTypeForJni(const TypeRef &type, const ModuleSpec &module, const std::string &ns) {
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
            return "std::vector<" + cppTypeForJni(type.typeArgs[0], module, ns) + ">";
        case TypeRef::Kind::Map:
            return "std::map<std::string, " + cppTypeForJni(type.typeArgs[1], module, ns) + ">";
        case TypeRef::Kind::Optional:
            return "std::optional<" + cppTypeForJni(type.typeArgs[0], module, ns) + ">";
        case TypeRef::Kind::Named:
            if (module.hasCallback(type.name)) {
                return "std::shared_ptr<" + ns + "::" + type.name + ">";
            }
            return ns + "::" + type.name;
    }
    return "void";
}

std::string cppParamTypeForJni(const TypeRef &type,
                               const ModuleSpec &module,
                               const std::string &ns) {
    switch (type.kind) {
        case TypeRef::Kind::Bool:
        case TypeRef::Kind::I32:
        case TypeRef::Kind::I64:
        case TypeRef::Kind::F64:
            return cppTypeForJni(type, module, ns);
        case TypeRef::Kind::Named:
            if (module.hasEnum(type.name) || module.hasCallback(type.name)) {
                return cppTypeForJni(type, module, ns);
            }
            return "const " + cppTypeForJni(type, module, ns) + "&";
        default:
            return "const " + cppTypeForJni(type, module, ns) + "&";
    }
}

// Emits statements that convert a C++ expression (`cppExpr`) into a JNI variable (`outVar`).
// When `boxed` is true, primitive values are converted to boxed `jobject` (for Optional/List/Map).
void emitCppToJni(std::ostream &out,
                  const TypeRef &type,
                  const std::string &cppExpr,
                  const std::string &outVar,
                  const ModuleSpec &module,
                  const std::string &ns,
                  const std::string &indent,
                  bool boxed,
                  int &tempCounter) {
    switch (type.kind) {
        case TypeRef::Kind::Bool:
            if (boxed) {
                out << indent << "jobject " << outVar << " = unicxx::bridge::toJavaBoxedBool(env, "
                    << cppExpr << ");\n";
            } else {
                out << indent << "jboolean " << outVar << " = static_cast<jboolean>((" << cppExpr
                    << ") ? JNI_TRUE : JNI_FALSE);\n";
            }
            return;
        case TypeRef::Kind::I32:
            if (boxed) {
                out << indent << "jobject " << outVar << " = unicxx::bridge::toJavaBoxedInt(env, "
                    << cppExpr << ");\n";
            } else {
                out << indent << "jint " << outVar << " = static_cast<jint>(" << cppExpr << ");\n";
            }
            return;
        case TypeRef::Kind::I64:
            if (boxed) {
                out << indent << "jobject " << outVar << " = unicxx::bridge::toJavaBoxedLong(env, "
                    << cppExpr << ");\n";
            } else {
                out << indent << "jlong " << outVar << " = static_cast<jlong>(" << cppExpr
                    << ");\n";
            }
            return;
        case TypeRef::Kind::F64:
            if (boxed) {
                out << indent << "jobject " << outVar
                    << " = unicxx::bridge::toJavaBoxedDouble(env, " << cppExpr << ");\n";
            } else {
                out << indent << "jdouble " << outVar << " = static_cast<jdouble>(" << cppExpr
                    << ");\n";
            }
            return;
        case TypeRef::Kind::String:
            out << indent << (boxed ? "jobject " : "jstring ") << outVar
                << " = unicxx::bridge::toJString(env, " << cppExpr << ");\n";
            return;
        case TypeRef::Kind::Bytes:
            out << indent << (boxed ? "jobject " : "jbyteArray ") << outVar
                << " = unicxx::bridge::toJByteArray(env, " << cppExpr << ");\n";
            return;
        case TypeRef::Kind::Named:
            out << indent << "jobject " << outVar << " = " << ns << "::jni::toJava" << type.name
                << "(env, " << cppExpr << ");\n";
            return;
        case TypeRef::Kind::Optional: {
            out << indent << "jobject " << outVar << " = nullptr;\n";
            out << indent << "if ((" << cppExpr << ").has_value()) {\n";
            const std::string innerVar = "_opt" + std::to_string(tempCounter++);
            emitCppToJni(out, type.typeArgs[0], "*(" + cppExpr + ")", innerVar, module, ns,
                         indent + "  ", true, tempCounter);
            out << indent << "  " << outVar << " = " << innerVar << ";\n";
            out << indent << "}\n";
            return;
        }
        case TypeRef::Kind::List: {
            const std::string itemVar = "_item" + std::to_string(tempCounter++);
            const std::string jItemVar = "_jitem" + std::to_string(tempCounter++);
            out << indent << "jobject " << outVar
                << " = unicxx::bridge::createArrayList(env, static_cast<jsize>((" << cppExpr
                << ").size()));\n";
            out << indent << "for (const auto& " << itemVar << " : (" << cppExpr << ")) {\n";
            emitCppToJni(out, type.typeArgs[0], itemVar, jItemVar, module, ns, indent + "  ", true,
                         tempCounter);
            out << indent << "  unicxx::bridge::arrayListAdd(env, " << outVar << ", " << jItemVar
                << ");\n";
            out << indent << "  if (" << jItemVar << " != nullptr) env->DeleteLocalRef("
                << jItemVar << ");\n";
            out << indent << "}\n";
            return;
        }
        case TypeRef::Kind::Map: {
            const std::string kvVar = "_kv" + std::to_string(tempCounter++);
            const std::string jKeyVar = "_jkey" + std::to_string(tempCounter++);
            const std::string jValVar = "_jval" + std::to_string(tempCounter++);
            out << indent << "jobject " << outVar << " = unicxx::bridge::createHashMap(env);\n";
            out << indent << "for (const auto& " << kvVar << " : (" << cppExpr << ")) {\n";
            out << indent << "  jstring " << jKeyVar << " = unicxx::bridge::toJString(env, "
                << kvVar << ".first);\n";
            emitCppToJni(out, type.typeArgs[1], kvVar + ".second", jValVar, module, ns,
                         indent + "  ", true, tempCounter);
            out << indent << "  unicxx::bridge::hashMapPut(env, " << outVar << ", " << jKeyVar
                << ", " << jValVar << ");\n";
            out << indent << "  if (" << jKeyVar << " != nullptr) env->DeleteLocalRef(" << jKeyVar
                << ");\n";
            out << indent << "  if (" << jValVar << " != nullptr) env->DeleteLocalRef(" << jValVar
                << ");\n";
            out << indent << "}\n";
            return;
        }
        case TypeRef::Kind::Void:
            return;
    }
}

// Emits statements that convert a JNI variable (`jniExpr`) into a C++ variable (`outVar`).
// When `boxed` is true, primitive inputs are passed as boxed `jobject`.
void emitJniToCpp(std::ostream &out,
                  const TypeRef &type,
                  const std::string &jniExpr,
                  const std::string &outVar,
                  const ModuleSpec &module,
                  const std::string &ns,
                  const std::string &indent,
                  bool boxed,
                  int &tempCounter) {
    const std::string cppT = cppTypeForJni(type, module, ns);
    switch (type.kind) {
        case TypeRef::Kind::Bool:
            if (boxed) {
                out << indent << "bool " << outVar << " = unicxx::bridge::fromJavaBoxedBool(env, "
                    << jniExpr << ");\n";
            } else {
                out << indent << "bool " << outVar << " = (" << jniExpr << " != JNI_FALSE);\n";
            }
            return;
        case TypeRef::Kind::I32:
            if (boxed) {
                out << indent << "int32_t " << outVar << " = unicxx::bridge::fromJavaBoxedInt(env, "
                    << jniExpr << ");\n";
            } else {
                out << indent << "int32_t " << outVar << " = static_cast<int32_t>(" << jniExpr
                    << ");\n";
            }
            return;
        case TypeRef::Kind::I64:
            if (boxed) {
                out << indent << "int64_t " << outVar
                    << " = unicxx::bridge::fromJavaBoxedLong(env, " << jniExpr << ");\n";
            } else {
                out << indent << "int64_t " << outVar << " = static_cast<int64_t>(" << jniExpr
                    << ");\n";
            }
            return;
        case TypeRef::Kind::F64:
            if (boxed) {
                out << indent << "double " << outVar
                    << " = unicxx::bridge::fromJavaBoxedDouble(env, " << jniExpr << ");\n";
            } else {
                out << indent << "double " << outVar << " = static_cast<double>(" << jniExpr
                    << ");\n";
            }
            return;
        case TypeRef::Kind::String:
            out << indent << "std::string " << outVar
                << " = unicxx::bridge::fromJString(env, static_cast<jstring>(" << jniExpr
                << "));\n";
            return;
        case TypeRef::Kind::Bytes:
            out << indent << "std::vector<uint8_t> " << outVar
                << " = unicxx::bridge::fromJByteArray(env, static_cast<jbyteArray>(" << jniExpr
                << "));\n";
            return;
        case TypeRef::Kind::Named:
            out << indent << cppT << " " << outVar << " = " << ns << "::jni::fromJava" << type.name
                << "(env, " << jniExpr << ");\n";
            return;
        case TypeRef::Kind::Optional: {
            out << indent << cppT << " " << outVar << ";\n";
            out << indent << "if (" << jniExpr << " != nullptr) {\n";
            const std::string innerVar = "_optVal" + std::to_string(tempCounter++);
            emitJniToCpp(out, type.typeArgs[0], jniExpr, innerVar, module, ns, indent + "  ", true,
                         tempCounter);
            out << indent << "  " << outVar << " = std::move(" << innerVar << ");\n";
            out << indent << "}\n";
            return;
        }
        case TypeRef::Kind::List: {
            const std::string jItemVar = "_jElem" + std::to_string(tempCounter++);
            const std::string elemVar = "_elem" + std::to_string(tempCounter++);
            out << indent << cppT << " " << outVar << ";\n";
            out << indent << "unicxx::bridge::forEachJavaList(env, " << jniExpr
                << ", [&](jobject " << jItemVar << ") {\n";
            emitJniToCpp(out, type.typeArgs[0], jItemVar, elemVar, module, ns, indent + "  ", true,
                         tempCounter);
            out << indent << "  " << outVar << ".push_back(std::move(" << elemVar << "));\n";
            out << indent << "});\n";
            return;
        }
        case TypeRef::Kind::Map: {
            const std::string jKeyVar = "_jKey" + std::to_string(tempCounter++);
            const std::string jValVar = "_jVal" + std::to_string(tempCounter++);
            const std::string valVar = "_val" + std::to_string(tempCounter++);
            out << indent << cppT << " " << outVar << ";\n";
            out << indent << "unicxx::bridge::forEachJavaMap(env, " << jniExpr
                << ", [&](jobject " << jKeyVar << ", jobject " << jValVar << ") {\n";
            out << indent << "  std::string _k = unicxx::bridge::fromJString(env, "
                   "static_cast<jstring>("
                << jKeyVar << "));\n";
            emitJniToCpp(out, type.typeArgs[1], jValVar, valVar, module, ns, indent + "  ", true,
                         tempCounter);
            out << indent << "  " << outVar << "[std::move(_k)] = std::move(" << valVar << ");\n";
            out << indent << "});\n";
            return;
        }
        case TypeRef::Kind::Void:
            return;
    }
}

void emitBridgeDeclarations(std::ostream &out, const ModuleSpec &module, const std::string &ns) {
    for (const auto &e : module.enums) {
        if (e.internal)
            continue;
        out << "jobject toJava" << e.name << "(JNIEnv* env, " << ns << "::" << e.name
            << " value);\n";
        out << ns << "::" << e.name << " fromJava" << e.name << "(JNIEnv* env, jobject obj);\n";
    }
    for (const auto &s : module.structs) {
        if (s.internal)
            continue;
        out << "jobject toJava" << s.name << "(JNIEnv* env, const " << ns << "::" << s.name
            << "& value);\n";
        out << ns << "::" << s.name << " fromJava" << s.name << "(JNIEnv* env, jobject obj);\n";
    }
    for (const auto &cb : module.callbacks) {
        out << "std::shared_ptr<" << ns << "::" << cb.name << "> fromJava" << cb.name
            << "(JNIEnv* env, jobject obj);\n";
    }
}

std::vector<GeneratedFile> generateKotlinFiles(const ModuleSpec &module,
                                               const std::string &pathPrefix) {
    const std::string pkg = resolveJavaPackage(module);
    const std::string pkgPath = jniPackagePath(pkg);
    std::vector<GeneratedFile> files;

    // One Kotlin file per top-level declaration under package directory.
    const std::string ktDir = pathPrefix + pkgPath + "/";
    for (const auto &e : module.enums) {
        if (e.internal) {
            continue;
        }
        std::ostringstream out;
        out << "// Auto-generated by unicxx-idlgen. Do not edit manually.\n";
        out << "package " << pkg << "\n\n";
        out << "enum class " << e.name << "(val rawValue: Int) {\n";
        for (size_t i = 0; i < e.values.size(); ++i) {
            out << "    " << e.values[i].name << "(" << e.values[i].value << ")"
                << (i + 1 < e.values.size() ? "," : ";") << "\n";
        }
        out << "\n    companion object {\n";
        out << "        @JvmStatic\n";
        out << "        fun fromRaw(raw: Int): " << e.name
            << " = entries.firstOrNull { it.rawValue == raw } ?: " << e.values[0].name << "\n";
        out << "    }\n";
        out << "}\n";
        files.push_back({ktDir + e.name + ".kt", out.str()});
    }

    for (const auto &s : module.structs) {
        if (s.internal) {
            continue;
        }
        std::ostringstream out;
        out << "// Auto-generated by unicxx-idlgen. Do not edit manually.\n";
        out << "package " << pkg << "\n\n";
        out << "data class " << s.name << "(\n";
        for (size_t i = 0; i < s.fields.size(); ++i) {
            const auto &f = s.fields[i];
            out << "    val " << toCamelCase(f.name) << ": " << kotlinType(f.type)
                << (i + 1 < s.fields.size() ? "," : "") << "\n";
        }
        out << ")\n";
        files.push_back({ktDir + s.name + ".kt", out.str()});
    }

    for (const auto &cb : module.callbacks) {
        std::ostringstream out;
        out << "// Auto-generated by unicxx-idlgen. Do not edit manually.\n";
        out << "package " << pkg << "\n\n";
        out << "interface " << cb.name << " {\n";
        for (const auto &m : cb.methods) {
            out << "    fun " << toCamelCase(m.name) << "(";
            for (size_t i = 0; i < m.params.size(); ++i) {
                if (i > 0)
                    out << ", ";
                out << toCamelCase(m.params[i].name) << ": " << kotlinType(m.params[i].type);
            }
            out << ")\n";
        }
        out << "}\n";
        files.push_back({ktDir + cb.name + ".kt", out.str()});
    }

    for (const auto &iface : module.interfaces) {
        const std::vector<ParamSpec> emptyParams;
        const auto &initParams = iface.init.has_value() ? iface.init->params : emptyParams;

        bool hasCloseMethod = false;
        for (const auto &m : iface.methods) {
            if (toCamelCase(m.name) == "close") {
                hasCloseMethod = true;
                break;
            }
        }

        std::ostringstream out;
        out << "// Auto-generated by unicxx-idlgen. Do not edit manually.\n";
        out << "package " << pkg << "\n\n";
        out << "class " << iface.name << " private constructor(private var nativeHandle: Long)"
            << (hasCloseMethod ? "" : " : AutoCloseable") << " {\n";
        out << "    constructor(";
        for (size_t i = 0; i < initParams.size(); ++i) {
            if (i > 0)
                out << ", ";
            out << toCamelCase(initParams[i].name) << ": " << kotlinType(initParams[i].type);
        }
        out << ") : this(nativeCreate(";
        for (size_t i = 0; i < initParams.size(); ++i) {
            if (i > 0)
                out << ", ";
            out << toCamelCase(initParams[i].name);
        }
        out << "))\n\n";
        for (const auto &m : iface.methods) {
            const std::string methodName = toCamelCase(m.name);
            const bool isVoid = m.returnType.kind == TypeRef::Kind::Void;
            out << "    fun " << methodName << "(";
            for (size_t i = 0; i < m.params.size(); ++i) {
                if (i > 0)
                    out << ", ";
                out << toCamelCase(m.params[i].name) << ": " << kotlinType(m.params[i].type);
            }
            out << ")";
            if (!isVoid) {
                out << ": " << kotlinType(m.returnType);
            }
            out << " {\n";
            if (isVoid) {
                out << "        if (nativeHandle == 0L) return\n";
                out << "        native" << toPascalCase(m.name) << "(nativeHandle";
                for (const auto &p : m.params) {
                    out << ", " << toCamelCase(p.name);
                }
                out << ")\n";
                if (methodName == "destroy") {
                    out << "        nativeHandle = 0L\n";
                }
            } else {
                out << "        check(nativeHandle != 0L) { \"" << iface.name
                    << " has already been closed\" }\n";
                out << "        return native" << toPascalCase(m.name) << "(nativeHandle";
                for (const auto &p : m.params) {
                    out << ", " << toCamelCase(p.name);
                }
                out << ")\n";
            }
            out << "    }\n\n";
        }
        if (!hasCloseMethod) {
            out << "    override fun close() {\n";
            out << "        if (nativeHandle == 0L) return\n";
            out << "        nativeDispose(nativeHandle)\n";
            out << "        nativeHandle = 0L\n";
            out << "    }\n\n";
        }
        for (const auto &m : iface.methods) {
            out << "    private external fun native" << toPascalCase(m.name) << "(handle: Long";
            for (const auto &p : m.params) {
                out << ", " << toCamelCase(p.name) << ": " << kotlinType(p.type);
            }
            out << ")";
            if (m.returnType.kind != TypeRef::Kind::Void) {
                out << ": " << kotlinType(m.returnType);
            }
            out << "\n";
        }
        if (!hasCloseMethod) {
            out << "    private external fun nativeDispose(handle: Long)\n";
        }
        out << "\n    companion object {\n";
        out << "        init {\n";
        out << "            System.loadLibrary(\"unicxx\")\n";
        out << "        }\n\n";
        out << "        @JvmStatic\n";
        out << "        private external fun nativeCreate(";
        for (size_t i = 0; i < initParams.size(); ++i) {
            if (i > 0)
                out << ", ";
            out << toCamelCase(initParams[i].name) << ": " << kotlinType(initParams[i].type);
        }
        out << "): Long\n";
        out << "    }\n";
        out << "}\n";
        files.push_back({ktDir + iface.name + ".kt", out.str()});
    }

    return files;
}

std::vector<GeneratedFile> generateJniFiles(const ModuleSpec &module) {
    const std::string pkg = resolveJavaPackage(module);
    const std::string pkgPath = jniPackagePath(pkg);
    const std::string ns = resolveCppNamespace(module);
    const std::string modulePascal = toPascalCase(module.moduleName);
    std::vector<GeneratedFile> files;

    // One JNI bridge .cpp per interface
    for (const auto &iface : module.interfaces) {
        const std::vector<ParamSpec> emptyParams;
        const auto &initParams = iface.init.has_value() ? iface.init->params : emptyParams;

        std::ostringstream out;
        out << "// Auto-generated by unicxx-idlgen. Do not edit manually.\n";
        out << "#include \"" << module.moduleName << "/" << module.moduleName << ".h\"\n";
        out << "#include \"unicxx/platform/android/android_jni_helper.h\"\n\n";
        out << "#include <jni.h>\n";
        out << "#include <map>\n";
        out << "#include <memory>\n";
        out << "#include <optional>\n";
        out << "#include <string>\n";
        out << "#include <utility>\n";
        out << "#include <vector>\n\n";
        out << "namespace " << ns << "::jni {\n\n";
        emitBridgeDeclarations(out, module, ns);
        out << "\nnamespace {\n\n";

        int tempCounter = 0;

        out << "jlong nativeCreate(JNIEnv* env, jclass /*clazz*/";
        for (const auto &p : initParams) {
            out << ", " << jniCType(p.type) << " " << toCamelCase(p.name);
        }
        out << ") {\n";
        out << "  (void)env;\n";
        for (const auto &p : initParams) {
            const std::string argName = toCamelCase(p.name);
            emitJniToCpp(out, p.type, argName, "_cpp_" + argName, module, ns, "  ", false,
                         tempCounter);
        }
        out << "  auto instance = " << ns << "::" << iface.name << "::create(";
        for (size_t i = 0; i < initParams.size(); ++i) {
            if (i > 0)
                out << ", ";
            out << "_cpp_" << toCamelCase(initParams[i].name);
        }
        out << ");\n";
        out << "  if (!instance) return 0;\n";
        out << "  return reinterpret_cast<jlong>(new std::shared_ptr<" << ns << "::" << iface.name
            << ">(std::move(instance)));\n";
        out << "}\n\n";

        for (const auto &m : iface.methods) {
            const std::string fnName = "native" + toPascalCase(m.name);
            const std::string cppMethod = toCamelCase(m.name);
            const bool isVoid = m.returnType.kind == TypeRef::Kind::Void;
            out << jniCType(m.returnType) << " " << fnName
                << "(JNIEnv* env, jobject /*thiz*/, jlong handle";
            for (const auto &p : m.params) {
                out << ", " << jniCType(p.type) << " " << toCamelCase(p.name);
            }
            out << ") {\n";
            out << "  (void)env;\n";
            out << "  auto* holder = reinterpret_cast<std::shared_ptr<" << ns << "::" << iface.name
                << ">*>(handle);\n";
            out << "  if (holder == nullptr || !(*holder)) {\n";
            out << "    return" << (isVoid ? "" : " {}") << ";\n";
            out << "  }\n";
            for (const auto &p : m.params) {
                const std::string argName = toCamelCase(p.name);
                emitJniToCpp(out, p.type, argName, "_cpp_" + argName, module, ns, "  ", false,
                             tempCounter);
            }
            if (isVoid) {
                out << "  (*holder)->" << cppMethod << "(";
                for (size_t i = 0; i < m.params.size(); ++i) {
                    if (i > 0)
                        out << ", ";
                    out << "_cpp_" << toCamelCase(m.params[i].name);
                }
                out << ");\n";
                if (cppMethod == "destroy") {
                    out << "  delete holder;\n";
                }
            } else {
                out << "  auto _result = (*holder)->" << cppMethod << "(";
                for (size_t i = 0; i < m.params.size(); ++i) {
                    if (i > 0)
                        out << ", ";
                    out << "_cpp_" << toCamelCase(m.params[i].name);
                }
                out << ");\n";
                emitCppToJni(out, m.returnType, "_result", "_jResult", module, ns, "  ", false,
                             tempCounter);
                out << "  return _jResult;\n";
            }
            out << "}\n\n";
        }

        out << "void nativeDispose(JNIEnv* /*env*/, jobject /*thiz*/, jlong handle) {\n";
        out << "  auto* holder = reinterpret_cast<std::shared_ptr<" << ns << "::" << iface.name
            << ">*>(handle);\n";
        out << "  delete holder;\n";
        out << "}\n\n";

        std::string createSig = "(";
        for (const auto &p : initParams) {
            createSig += jniSignatureType(p.type, pkgPath);
        }
        createSig += ")J";
        out << "const JNINativeMethod kMethods[] = {\n";
        out << "    {\"nativeCreate\", \"" << createSig
            << "\", reinterpret_cast<void*>(&nativeCreate)},\n";
        out << "    {\"nativeDispose\", \"(J)V\", reinterpret_cast<void*>(&nativeDispose)},\n";
        for (const auto &m : iface.methods) {
            std::string sig = "(J";
            for (const auto &p : m.params) {
                sig += jniSignatureType(p.type, pkgPath);
            }
            sig += ")";
            sig += jniSignatureType(m.returnType, pkgPath);
            out << "    {\"native" << toPascalCase(m.name) << "\", \"" << sig
                << "\", reinterpret_cast<void*>(&native" << toPascalCase(m.name) << ")},\n";
        }
        out << "};\n\n";
        out << "}  // namespace\n\n";
        out << "bool Register" << iface.name << "Jni(JNIEnv* env) {\n";
        out << "  jclass clazz = env->FindClass(\"" << pkgPath << "/" << iface.name << "\");\n";
        out << "  if (clazz == nullptr) {\n";
        out << "    unicxx::bridge::clearException(env);\n";
        out << "    return false;\n";
        out << "  }\n";
        out << "  jint rc = env->RegisterNatives(clazz, kMethods, static_cast<jint>(sizeof(kMethods) / "
               "sizeof(kMethods[0])));\n";
        out << "  env->DeleteLocalRef(clazz);\n";
        out << "  if (rc != JNI_OK) {\n";
        out << "    unicxx::bridge::clearException(env);\n";
        out << "    return false;\n";
        out << "  }\n";
        out << "  return true;\n";
        out << "}\n\n";
        out << "}  // namespace " << ns << "::jni\n";
        files.push_back({"android/jni/" + toSnakeCase(iface.name) + "_jni.cpp", out.str()});
    }

    // Module-level JNI type cache, converters, callback proxies, and registry entry
    {
        std::ostringstream out;
        out << "// Auto-generated by unicxx-idlgen. Do not edit manually.\n";
        out << "#include \"" << module.moduleName << "/" << module.moduleName << ".h\"\n";
        out << "#include \"unicxx/platform/android/android_jni_helper.h\"\n\n";
        out << "#include <jni.h>\n";
        out << "#include <map>\n";
        out << "#include <memory>\n";
        out << "#include <optional>\n";
        out << "#include <string>\n";
        out << "#include <utility>\n";
        out << "#include <vector>\n\n";

        out << "namespace " << ns << "::jni {\n\n";
        emitBridgeDeclarations(out, module, ns);
        for (const auto &iface : module.interfaces) {
            out << "bool Register" << iface.name << "Jni(JNIEnv* env);\n";
        }

        out << "\nnamespace {\n\n";
        out << "struct ModuleJniCache {\n";
        for (const auto &e : module.enums) {
            if (e.internal)
                continue;
            out << "  jclass cls" << e.name << " = nullptr;\n";
            out << "  jmethodID fromRaw" << e.name << " = nullptr;\n";
            out << "  jmethodID getRaw" << e.name << " = nullptr;\n";
        }
        for (const auto &s : module.structs) {
            if (s.internal)
                continue;
            out << "  jclass cls" << s.name << " = nullptr;\n";
            out << "  jmethodID ctor" << s.name << " = nullptr;\n";
            for (const auto &f : s.fields) {
                out << "  jmethodID get" << s.name << "_" << toPascalCase(f.name)
                    << " = nullptr;\n";
            }
        }
        for (const auto &cb : module.callbacks) {
            out << "  jclass cls" << cb.name << " = nullptr;\n";
            for (const auto &m : cb.methods) {
                out << "  jmethodID cb" << cb.name << "_" << toPascalCase(m.name)
                    << " = nullptr;\n";
            }
        }
        out << "};\n\n";
        out << "ModuleJniCache gCache;\n\n";

        out << "bool initModuleJniCache(JNIEnv* env) {\n";
        out << "  (void)env;\n";
        for (const auto &e : module.enums) {
            if (e.internal)
                continue;
            out << "  gCache.cls" << e.name << " = unicxx::bridge::findGlobalClass(env, \""
                << pkgPath << "/" << e.name << "\");\n";
            out << "  if (!gCache.cls" << e.name << ") return false;\n";
            out << "  gCache.fromRaw" << e.name << " = env->GetStaticMethodID(gCache.cls" << e.name
                << ", \"fromRaw\", \"(I)L" << pkgPath << "/" << e.name << ";\");\n";
            out << "  gCache.getRaw" << e.name << " = env->GetMethodID(gCache.cls" << e.name
                << ", \"getRawValue\", \"()I\");\n";
            out << "  if (!gCache.fromRaw" << e.name << " || !gCache.getRaw" << e.name
                << ") { unicxx::bridge::clearException(env); return false; }\n";
        }
        for (const auto &s : module.structs) {
            if (s.internal)
                continue;
            std::string ctorSig = "(";
            for (const auto &f : s.fields) {
                ctorSig += jniSignatureType(f.type, pkgPath);
            }
            ctorSig += ")V";
            out << "  gCache.cls" << s.name << " = unicxx::bridge::findGlobalClass(env, \""
                << pkgPath << "/" << s.name << "\");\n";
            out << "  if (!gCache.cls" << s.name << ") return false;\n";
            out << "  gCache.ctor" << s.name << " = env->GetMethodID(gCache.cls" << s.name
                << ", \"<init>\", \"" << ctorSig << "\");\n";
            out << "  if (!gCache.ctor" << s.name
                << ") { unicxx::bridge::clearException(env); return false; }\n";
            for (const auto &f : s.fields) {
                const std::string camel = toCamelCase(f.name);
                const std::string getter = kotlinGetterName(camel);
                const std::string retSig = "()" + jniSignatureType(f.type, pkgPath);
                out << "  gCache.get" << s.name << "_" << toPascalCase(f.name)
                    << " = env->GetMethodID(gCache.cls" << s.name << ", \"" << getter << "\", \""
                    << retSig << "\");\n";
                out << "  if (!gCache.get" << s.name << "_" << toPascalCase(f.name)
                    << ") { unicxx::bridge::clearException(env); return false; }\n";
            }
        }
        for (const auto &cb : module.callbacks) {
            out << "  gCache.cls" << cb.name << " = unicxx::bridge::findGlobalClass(env, \""
                << pkgPath << "/" << cb.name << "\");\n";
            out << "  if (!gCache.cls" << cb.name << ") return false;\n";
            for (const auto &m : cb.methods) {
                std::string sig = "(";
                for (const auto &p : m.params) {
                    sig += jniSignatureType(p.type, pkgPath);
                }
                sig += ")V";
                out << "  gCache.cb" << cb.name << "_" << toPascalCase(m.name)
                    << " = env->GetMethodID(gCache.cls" << cb.name << ", \"" << toCamelCase(m.name)
                    << "\", \"" << sig << "\");\n";
                out << "  if (!gCache.cb" << cb.name << "_" << toPascalCase(m.name)
                    << ") { unicxx::bridge::clearException(env); return false; }\n";
            }
        }
        out << "  return true;\n";
        out << "}\n\n";

        int tempCounter = 0;

        // Callback proxy classes
        for (const auto &cb : module.callbacks) {
            out << "class Jni" << cb.name << " final : public " << ns << "::" << cb.name << " {\n";
            out << " public:\n";
            out << "  Jni" << cb.name << "(JNIEnv* env, jobject target) : target_(env, target) {}\n\n";
            for (const auto &m : cb.methods) {
                out << "  void " << toCamelCase(m.name) << "(";
                for (size_t i = 0; i < m.params.size(); ++i) {
                    if (i > 0)
                        out << ", ";
                    out << cppParamTypeForJni(m.params[i].type, module, ns) << " "
                        << toCamelCase(m.params[i].name);
                }
                out << ") override {\n";
                out << "    unicxx::bridge::ScopedJniEnv scoped;\n";
                out << "    JNIEnv* env = scoped.get();\n";
                out << "    if (env == nullptr || target_.get() == nullptr || !gCache.cb"
                    << cb.name << "_" << toPascalCase(m.name) << ") return;\n";
                out << "    if (env->PushLocalFrame(64) != 0) return;\n";
                for (const auto &p : m.params) {
                    const std::string pName = toCamelCase(p.name);
                    emitCppToJni(out, p.type, pName, "_j_" + pName, module, ns, "    ", false,
                                 tempCounter);
                }
                out << "    env->CallVoidMethod(target_.get(), gCache.cb" << cb.name << "_"
                    << toPascalCase(m.name);
                for (const auto &p : m.params) {
                    out << ", _j_" << toCamelCase(p.name);
                }
                out << ");\n";
                out << "    unicxx::bridge::clearException(env);\n";
                out << "    env->PopLocalFrame(nullptr);\n";
                out << "  }\n";
            }
            out << " private:\n";
            out << "  unicxx::bridge::GlobalRef target_;\n";
            out << "};\n\n";
        }

        out << "}  // namespace\n\n";

        // Enum converters
        for (const auto &e : module.enums) {
            if (e.internal)
                continue;
            out << "jobject toJava" << e.name << "(JNIEnv* env, " << ns << "::" << e.name
                << " value) {\n";
            out << "  if (env == nullptr || !gCache.cls" << e.name << " || !gCache.fromRaw"
                << e.name << ") return nullptr;\n";
            out << "  jobject res = env->CallStaticObjectMethod(gCache.cls" << e.name
                << ", gCache.fromRaw" << e.name << ", static_cast<jint>(value));\n";
            out << "  unicxx::bridge::clearException(env);\n";
            out << "  return res;\n";
            out << "}\n\n";

            out << ns << "::" << e.name << " fromJava" << e.name
                << "(JNIEnv* env, jobject obj) {\n";
            out << "  if (env == nullptr || obj == nullptr || !gCache.getRaw" << e.name
                << ") return " << ns << "::" << e.name << "{};\n";
            out << "  jint raw = env->CallIntMethod(obj, gCache.getRaw" << e.name << ");\n";
            out << "  unicxx::bridge::clearException(env);\n";
            out << "  return static_cast<" << ns << "::" << e.name << ">(raw);\n";
            out << "}\n\n";
        }

        // Struct converters
        for (const auto &s : module.structs) {
            if (s.internal)
                continue;
            out << "jobject toJava" << s.name << "(JNIEnv* env, const " << ns << "::" << s.name
                << "& value) {\n";
            out << "  if (env == nullptr || !gCache.cls" << s.name << " || !gCache.ctor" << s.name
                << ") return nullptr;\n";
            for (const auto &f : s.fields) {
                const std::string fCamel = toCamelCase(f.name);
                emitCppToJni(out, f.type, "value." + fCamel, "_jf_" + fCamel, module, ns, "  ",
                             false, tempCounter);
            }
            out << "  jobject obj = env->NewObject(gCache.cls" << s.name << ", gCache.ctor"
                << s.name;
            for (const auto &f : s.fields) {
                out << ", _jf_" << toCamelCase(f.name);
            }
            out << ");\n";
            for (const auto &f : s.fields) {
                if (!isPrimitiveJniType(f.type)) {
                    const std::string fCamel = toCamelCase(f.name);
                    out << "  if (_jf_" << fCamel << " != nullptr) env->DeleteLocalRef(_jf_"
                        << fCamel << ");\n";
                }
            }
            out << "  unicxx::bridge::clearException(env);\n";
            out << "  return obj;\n";
            out << "}\n\n";

            out << ns << "::" << s.name << " fromJava" << s.name
                << "(JNIEnv* env, jobject obj) {\n";
            out << "  " << ns << "::" << s.name << " out{};\n";
            out << "  if (env == nullptr || obj == nullptr) return out;\n";
            for (const auto &f : s.fields) {
                const std::string fCamel = toCamelCase(f.name);
                const std::string fPascal = toPascalCase(f.name);
                const std::string rawVar = "_raw_" + fCamel;
                const std::string cppVar = "_cpp_" + fCamel;
                const std::string mid = "gCache.get" + s.name + "_" + fPascal;
                switch (f.type.kind) {
                    case TypeRef::Kind::Bool:
                        out << "  jboolean " << rawVar << " = env->CallBooleanMethod(obj, " << mid
                            << ");\n";
                        break;
                    case TypeRef::Kind::I32:
                        out << "  jint " << rawVar << " = env->CallIntMethod(obj, " << mid
                            << ");\n";
                        break;
                    case TypeRef::Kind::I64:
                        out << "  jlong " << rawVar << " = env->CallLongMethod(obj, " << mid
                            << ");\n";
                        break;
                    case TypeRef::Kind::F64:
                        out << "  jdouble " << rawVar << " = env->CallDoubleMethod(obj, " << mid
                            << ");\n";
                        break;
                    default:
                        out << "  jobject " << rawVar << " = env->CallObjectMethod(obj, " << mid
                            << ");\n";
                        break;
                }
                emitJniToCpp(out, f.type, rawVar, cppVar, module, ns, "  ", false, tempCounter);
                out << "  out." << fCamel << " = std::move(" << cppVar << ");\n";
                if (!isPrimitiveJniType(f.type)) {
                    out << "  if (" << rawVar << " != nullptr) env->DeleteLocalRef(" << rawVar
                        << ");\n";
                }
            }
            out << "  unicxx::bridge::clearException(env);\n";
            out << "  return out;\n";
            out << "}\n\n";
        }

        // Callback proxy factories
        for (const auto &cb : module.callbacks) {
            out << "std::shared_ptr<" << ns << "::" << cb.name << "> fromJava" << cb.name
                << "(JNIEnv* env, jobject obj) {\n";
            out << "  if (env == nullptr || obj == nullptr) return nullptr;\n";
            out << "  return std::make_shared<Jni" << cb.name << ">(env, obj);\n";
            out << "}\n\n";
        }

        out << "}  // namespace " << ns << "::jni\n\n";

        out << "namespace unicxx::registry {\n\n";
        out << "bool Register" << modulePascal << "Jni(JNIEnv* env) {\n";
        out << "  if (!" << ns << "::jni::initModuleJniCache(env)) return false;\n";
        for (const auto &iface : module.interfaces) {
            out << "  if (!" << ns << "::jni::Register" << iface.name << "Jni(env)) return false;\n";
        }
        out << "  return true;\n";
        out << "}\n\n";
        out << "}  // namespace unicxx::registry\n";
        files.push_back({"android/jni/" + module.moduleName + "_jni_register.cpp", out.str()});
    }

    return files;
}

class AndroidKotlinGenerator final : public ICodeGenerator {
  public:
    std::vector<GeneratedFile> generate(const ModuleSpec &module) const override {
        return generateKotlinFiles(module, "");
    }
};

class AndroidJniGenerator final : public ICodeGenerator {
  public:
    std::vector<GeneratedFile> generate(const ModuleSpec &module) const override {
        return generateJniFiles(module);
    }
};

class AndroidGenerator final : public ICodeGenerator {
  public:
    std::vector<GeneratedFile> generate(const ModuleSpec &module) const override {
        auto files = generateKotlinFiles(module, "android/");
        auto jniFiles = generateJniFiles(module);
        files.insert(files.end(), std::make_move_iterator(jniFiles.begin()),
                     std::make_move_iterator(jniFiles.end()));
        return files;
    }
};

}  // namespace

std::unique_ptr<ICodeGenerator> createAndroidGenerator() {
    return std::make_unique<AndroidGenerator>();
}

std::unique_ptr<ICodeGenerator> createAndroidKotlinGenerator() {
    return std::make_unique<AndroidKotlinGenerator>();
}

std::unique_ptr<ICodeGenerator> createAndroidJniGenerator() {
    return std::make_unique<AndroidJniGenerator>();
}

}  // namespace unicxx::idl
