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
                        return " = " + e.name + "::" + toPascalCase(e.values[0].name);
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

std::string escapeCppString(std::string_view input) {
    std::string out;
    out.reserve(input.size());
    for (char ch : input) {
        switch (ch) {
            case '\\':
                out += "\\\\";
                break;
            case '"':
                out += "\\\"";
                break;
            case '\n':
                out += "\\n";
                break;
            case '\r':
                out += "\\r";
                break;
            case '\t':
                out += "\\t";
                break;
            default:
                out.push_back(ch);
                break;
        }
    }
    return out;
}

void emitJsonFiles(const ModuleSpec &module,
                   const std::string &ns,
                   const std::string &dirPrefix,
                   std::vector<GeneratedFile> &files) {
    if (!module.hasJsonTypes()) {
        return;
    }

    const std::string headerName = module.moduleName + "_json.h";
    const std::string sourceName = module.moduleName + "_json.cpp";

    // Header: string-only API, zero <yyjson.h> include
    {
        std::ostringstream out;
        out << "// Auto-generated by unicxx-idlgen. Do not edit manually.\n";
        out << "#pragma once\n\n";
        for (const auto &e : module.enums) {
            if (e.json) {
                out << "#include \"" << module.moduleName << "/" << toSnakeCase(e.name) << ".h\"\n";
            }
        }
        for (const auto &s : module.structs) {
            if (s.json) {
                out << "#include \"" << module.moduleName << "/" << toSnakeCase(s.name) << ".h\"\n";
            }
        }
        out << "#include \"unicxx/runtime/result.h\"\n\n";
        out << "#include <string>\n";
        out << "#include <string_view>\n";
        out << "#include <type_traits>\n\n";
        out << "namespace " << ns << " {\n\n";
        for (const auto &e : module.enums) {
            if (!e.json) {
                continue;
            }
            out << "std::string toJsonString(" << e.name << " value);\n";
            out << "unicxx::Result<" << e.name << "> fromJsonString(std::string_view text, std::type_identity<"
                << e.name << ">);\n\n";
        }
        for (const auto &s : module.structs) {
            if (!s.json) {
                continue;
            }
            out << "std::string toJsonString(const " << s.name << "& value);\n";
            out << "unicxx::Result<" << s.name << "> fromJsonString(std::string_view text, std::type_identity<"
                << s.name << ">);\n\n";
        }
        out << "template <typename T>\n";
        out << "unicxx::Result<T> fromJsonString(std::string_view text) {\n";
        out << "  return fromJsonString(text, std::type_identity<T>{});\n";
        out << "}\n\n";
        out << "}  // namespace " << ns << "\n";
        files.push_back({dirPrefix + headerName, out.str()});
    }

    // Source: exception-free yyjson implementation
    {
        std::ostringstream out;
        out << "// Auto-generated by unicxx-idlgen. Do not edit manually.\n";
        out << "#include \"" << module.moduleName << "/" << headerName << "\"\n\n";
        out << "#include <yyjson.h>\n\n";
        out << "#include <cstdint>\n";
        out << "#include <cstdlib>\n";
        out << "#include <limits>\n";
        out << "#include <map>\n";
        out << "#include <optional>\n";
        out << "#include <string>\n";
        out << "#include <string_view>\n";
        out << "#include <type_traits>\n";
        out << "#include <vector>\n\n";
        out << "namespace " << ns << " {\n";
        out << "namespace {\n\n";

        out << "struct MutDoc {\n";
        out << "  yyjson_mut_doc* doc = yyjson_mut_doc_new(nullptr);\n";
        out << "  ~MutDoc() { if (doc) yyjson_mut_doc_free(doc); }\n";
        out << "  std::string dump(yyjson_mut_val* root) {\n";
        out << "    if (!doc || !root) return {};\n";
        out << "    yyjson_mut_doc_set_root(doc, root);\n";
        out << "    size_t len = 0;\n";
        out << "    char* raw = yyjson_mut_write(doc, 0, &len);\n";
        out << "    if (!raw) return {};\n";
        out << "    std::string out(raw, len);\n";
        out << "    std::free(raw);\n";
        out << "    return out;\n";
        out << "  }\n";
        out << "};\n\n";

        out << "struct ReadDoc {\n";
        out << "  yyjson_doc* doc = nullptr;\n";
        out << "  explicit ReadDoc(std::string_view text)\n";
        out << "      : doc(yyjson_read(text.data(), text.size(), 0)) {}\n";
        out << "  ~ReadDoc() { if (doc) yyjson_doc_free(doc); }\n";
        out << "  yyjson_val* root() const { return doc ? yyjson_doc_get_root(doc) : nullptr; }\n";
        out << "};\n\n";

        out << "std::string childPath(const std::string& base, std::string_view key) {\n";
        out << "  if (base.empty()) {\n";
        out << "    return std::string(key);\n";
        out << "  }\n";
        out << "  std::string result;\n";
        out << "  result.reserve(base.size() + 1 + key.size());\n";
        out << "  result.append(base);\n";
        out << "  result.push_back('.');\n";
        out << "  result.append(key);\n";
        out << "  return result;\n";
        out << "}\n\n";

        out << "std::string indexPath(const std::string& base, size_t index) {\n";
        out << "  return base + \"[\" + std::to_string(index) + \"]\";\n";
        out << "}\n\n";

        out << "unicxx::BizError jsonError(const std::string& path, const char* expected) {\n";
        out << "  if (path.empty()) {\n";
        out << "    return unicxx::BizError{-2, std::string(\"JSON type mismatch: expected \") + expected};\n";
        out << "  }\n";
        out << "  return unicxx::BizError{-2, \"JSON field '\" + path + \"' expected \" + expected};\n";
        out << "}\n\n";

        // Forward declare custom type codecs before container templates so two-phase lookup finds them.
        for (const auto &e : module.enums) {
            if (!e.json) {
                continue;
            }
            out << "yyjson_mut_val* encodeValue(yyjson_mut_doc* doc, " << e.name << " value);\n";
            out << "unicxx::Result<" << e.name << "> decodeValue(yyjson_val* j, std::type_identity<"
                << e.name << ">, const std::string& path);\n";
        }
        for (const auto &s : module.structs) {
            if (!s.json) {
                continue;
            }
            out << "yyjson_mut_val* encodeValue(yyjson_mut_doc* doc, const " << s.name << "& value);\n";
            out << "unicxx::Result<" << s.name << "> decodeValue(yyjson_val* j, std::type_identity<"
                << s.name << ">, const std::string& path);\n";
        }
        out << "\n";

        // Primitive codecs
        out << "yyjson_mut_val* encodeValue(yyjson_mut_doc* doc, bool value) { return yyjson_mut_bool(doc, value); }\n";
        out << "yyjson_mut_val* encodeValue(yyjson_mut_doc* doc, int32_t value) { return yyjson_mut_sint(doc, static_cast<int64_t>(value)); }\n";
        out << "yyjson_mut_val* encodeValue(yyjson_mut_doc* doc, int64_t value) { return yyjson_mut_sint(doc, value); }\n";
        out << "yyjson_mut_val* encodeValue(yyjson_mut_doc* doc, double value) { return yyjson_mut_real(doc, value); }\n";
        out << "yyjson_mut_val* encodeValue(yyjson_mut_doc* doc, const std::string& value) { return yyjson_mut_strn(doc, value.data(), value.size()); }\n\n";

        out << "unicxx::Result<bool> decodeValue(yyjson_val* j, std::type_identity<bool>, "
               "const std::string& path) {\n";
        out << "  if (yyjson_is_bool(j)) {\n";
        out << "    return unicxx::Result<bool>::ok(yyjson_get_bool(j));\n";
        out << "  }\n";
        out << "  return unicxx::Result<bool>::err(jsonError(path, \"bool\"));\n";
        out << "}\n\n";

        out << "unicxx::Result<int32_t> decodeValue(yyjson_val* j, std::type_identity<int32_t>, "
               "const std::string& path) {\n";
        out << "  if (yyjson_is_sint(j)) {\n";
        out << "    const int64_t v = yyjson_get_sint(j);\n";
        out << "    if (v >= std::numeric_limits<int32_t>::min() && "
               "v <= std::numeric_limits<int32_t>::max()) {\n";
        out << "      return unicxx::Result<int32_t>::ok(static_cast<int32_t>(v));\n";
        out << "    }\n";
        out << "    return unicxx::Result<int32_t>::err(jsonError(path, \"i32 in range\"));\n";
        out << "  }\n";
        out << "  if (yyjson_is_uint(j)) {\n";
        out << "    const uint64_t v = yyjson_get_uint(j);\n";
        out << "    if (v <= static_cast<uint64_t>(std::numeric_limits<int32_t>::max())) {\n";
        out << "      return unicxx::Result<int32_t>::ok(static_cast<int32_t>(v));\n";
        out << "    }\n";
        out << "    return unicxx::Result<int32_t>::err(jsonError(path, \"i32 in range\"));\n";
        out << "  }\n";
        out << "  return unicxx::Result<int32_t>::err(jsonError(path, \"i32\"));\n";
        out << "}\n\n";

        out << "unicxx::Result<int64_t> decodeValue(yyjson_val* j, std::type_identity<int64_t>, "
               "const std::string& path) {\n";
        out << "  if (yyjson_is_sint(j)) {\n";
        out << "    return unicxx::Result<int64_t>::ok(yyjson_get_sint(j));\n";
        out << "  }\n";
        out << "  if (yyjson_is_uint(j)) {\n";
        out << "    const uint64_t v = yyjson_get_uint(j);\n";
        out << "    if (v <= static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {\n";
        out << "      return unicxx::Result<int64_t>::ok(static_cast<int64_t>(v));\n";
        out << "    }\n";
        out << "    return unicxx::Result<int64_t>::err(jsonError(path, \"i64 in range\"));\n";
        out << "  }\n";
        out << "  return unicxx::Result<int64_t>::err(jsonError(path, \"i64\"));\n";
        out << "}\n\n";

        out << "unicxx::Result<double> decodeValue(yyjson_val* j, std::type_identity<double>, "
               "const std::string& path) {\n";
        out << "  if (yyjson_is_num(j)) {\n";
        out << "    return unicxx::Result<double>::ok(yyjson_get_num(j));\n";
        out << "  }\n";
        out << "  return unicxx::Result<double>::err(jsonError(path, \"number\"));\n";
        out << "}\n\n";

        out << "unicxx::Result<std::string> decodeValue(yyjson_val* j, "
               "std::type_identity<std::string>, const std::string& path) {\n";
        out << "  if (yyjson_is_str(j)) {\n";
        out << "    return unicxx::Result<std::string>::ok(std::string(yyjson_get_str(j), yyjson_get_len(j)));\n";
        out << "  }\n";
        out << "  return unicxx::Result<std::string>::err(jsonError(path, \"string\"));\n";
        out << "}\n\n";

        // Forward declare container codecs to allow arbitrary nesting
        out << "template <typename T>\n";
        out << "yyjson_mut_val* encodeValue(yyjson_mut_doc* doc, const std::optional<T>& value);\n";
        out << "template <typename T>\n";
        out << "yyjson_mut_val* encodeValue(yyjson_mut_doc* doc, const std::vector<T>& value);\n";
        out << "template <typename V>\n";
        out << "yyjson_mut_val* encodeValue(yyjson_mut_doc* doc, const std::map<std::string, V>& value);\n\n";

        out << "template <typename T>\n";
        out << "unicxx::Result<std::optional<T>> decodeValue(yyjson_val* j, "
               "std::type_identity<std::optional<T>>, const std::string& path);\n";
        out << "template <typename T>\n";
        out << "unicxx::Result<std::vector<T>> decodeValue(yyjson_val* j, "
               "std::type_identity<std::vector<T>>, const std::string& path);\n";
        out << "template <typename V>\n";
        out << "unicxx::Result<std::map<std::string, V>> decodeValue(yyjson_val* j, "
               "std::type_identity<std::map<std::string, V>>, const std::string& path);\n\n";

        out << "template <typename T>\n";
        out << "yyjson_mut_val* encodeValue(yyjson_mut_doc* doc, const std::optional<T>& value) {\n";
        out << "  if (!value.has_value()) {\n";
        out << "    return yyjson_mut_null(doc);\n";
        out << "  }\n";
        out << "  return encodeValue(doc, *value);\n";
        out << "}\n\n";

        out << "template <typename T>\n";
        out << "yyjson_mut_val* encodeValue(yyjson_mut_doc* doc, const std::vector<T>& value) {\n";
        out << "  yyjson_mut_val* arr = yyjson_mut_arr(doc);\n";
        out << "  for (const auto& item : value) {\n";
        out << "    yyjson_mut_arr_append(arr, encodeValue(doc, item));\n";
        out << "  }\n";
        out << "  return arr;\n";
        out << "}\n\n";

        out << "template <typename V>\n";
        out << "yyjson_mut_val* encodeValue(yyjson_mut_doc* doc, const std::map<std::string, V>& value) {\n";
        out << "  yyjson_mut_val* obj = yyjson_mut_obj(doc);\n";
        out << "  for (const auto& [k, v] : value) {\n";
        out << "    yyjson_mut_obj_add(obj, yyjson_mut_strn(doc, k.data(), k.size()), encodeValue(doc, v));\n";
        out << "  }\n";
        out << "  return obj;\n";
        out << "}\n\n";

        out << "template <typename T>\n";
        out << "unicxx::Result<std::optional<T>> decodeValue(yyjson_val* j, "
               "std::type_identity<std::optional<T>>, const std::string& path) {\n";
        out << "  if (yyjson_is_null(j)) {\n";
        out << "    return unicxx::Result<std::optional<T>>::ok(std::nullopt);\n";
        out << "  }\n";
        out << "  auto inner = decodeValue(j, std::type_identity<T>{}, path);\n";
        out << "  if (!inner.isOk()) {\n";
        out << "    return unicxx::Result<std::optional<T>>::err(inner.error());\n";
        out << "  }\n";
        out << "  return unicxx::Result<std::optional<T>>::ok(inner.takeValue());\n";
        out << "}\n\n";

        out << "template <typename T>\n";
        out << "unicxx::Result<std::vector<T>> decodeValue(yyjson_val* j, "
               "std::type_identity<std::vector<T>>, const std::string& path) {\n";
        out << "  if (!yyjson_is_arr(j)) {\n";
        out << "    return unicxx::Result<std::vector<T>>::err(jsonError(path, \"array\"));\n";
        out << "  }\n";
        out << "  std::vector<T> result;\n";
        out << "  result.reserve(yyjson_arr_size(j));\n";
        out << "  size_t idx = 0;\n";
        out << "  size_t max = 0;\n";
        out << "  yyjson_val* item = nullptr;\n";
        out << "  yyjson_arr_foreach(j, idx, max, item) {\n";
        out << "    auto elem = decodeValue(item, std::type_identity<T>{}, indexPath(path, idx));\n";
        out << "    if (!elem.isOk()) {\n";
        out << "      return unicxx::Result<std::vector<T>>::err(elem.error());\n";
        out << "    }\n";
        out << "    result.push_back(elem.takeValue());\n";
        out << "  }\n";
        out << "  return unicxx::Result<std::vector<T>>::ok(std::move(result));\n";
        out << "}\n\n";

        out << "template <typename V>\n";
        out << "unicxx::Result<std::map<std::string, V>> decodeValue(yyjson_val* j, "
               "std::type_identity<std::map<std::string, V>>, const std::string& path) {\n";
        out << "  if (!yyjson_is_obj(j)) {\n";
        out << "    return unicxx::Result<std::map<std::string, V>>::err(jsonError(path, \"object\"));\n";
        out << "  }\n";
        out << "  std::map<std::string, V> result;\n";
        out << "  size_t idx = 0;\n";
        out << "  size_t max = 0;\n";
        out << "  yyjson_val* key = nullptr;\n";
        out << "  yyjson_val* item = nullptr;\n";
        out << "  yyjson_obj_foreach(j, idx, max, key, item) {\n";
        out << "    std::string_view keyView(yyjson_get_str(key), yyjson_get_len(key));\n";
        out << "    auto val = decodeValue(item, std::type_identity<V>{}, childPath(path, keyView));\n";
        out << "    if (!val.isOk()) {\n";
        out << "      return unicxx::Result<std::map<std::string, V>>::err(val.error());\n";
        out << "    }\n";
        out << "    result.emplace(std::string(keyView), val.takeValue());\n";
        out << "  }\n";
        out << "  return unicxx::Result<std::map<std::string, V>>::ok(std::move(result));\n";
        out << "}\n\n";

        // Enum codecs
        for (const auto &e : module.enums) {
            if (!e.json) {
                continue;
            }
            out << "yyjson_mut_val* encodeValue(yyjson_mut_doc* doc, " << e.name << " value) {\n";
            out << "  switch (value) {\n";
            for (const auto &v : e.values) {
                const std::string &jsonVal = v.jsonName.empty() ? v.name : v.jsonName;
                out << "    case " << e.name << "::" << toPascalCase(v.name) << ":\n";
                out << "      return yyjson_mut_str(doc, \"" << escapeCppString(jsonVal) << "\");\n";
            }
            out << "  }\n";
            const std::string &fallbackVal =
                e.values[0].jsonName.empty() ? e.values[0].name : e.values[0].jsonName;
            out << "  return yyjson_mut_str(doc, \"" << escapeCppString(fallbackVal) << "\");\n";
            out << "}\n\n";

            out << "unicxx::Result<" << e.name << "> decodeValue(yyjson_val* j, std::type_identity<"
                << e.name << ">, const std::string& path) {\n";
            out << "  if (!yyjson_is_str(j)) {\n";
            out << "    return unicxx::Result<" << e.name << ">::err(jsonError(path, \"string enum "
                << e.name << "\"));\n";
            out << "  }\n";
            out << "  std::string_view sv(yyjson_get_str(j), yyjson_get_len(j));\n";
            for (const auto &v : e.values) {
                const std::string &jsonVal = v.jsonName.empty() ? v.name : v.jsonName;
                out << "  if (sv == \"" << escapeCppString(jsonVal) << "\") {\n";
                out << "    return unicxx::Result<" << e.name << ">::ok(" << e.name
                    << "::" << toPascalCase(v.name) << ");\n";
                out << "  }\n";
            }
            out << "  return unicxx::Result<" << e.name << ">::err(jsonError(path, \"valid " << e.name
                << " value\"));\n";
            out << "}\n\n";
        }

        // Struct codecs
        for (const auto &s : module.structs) {
            if (!s.json) {
                continue;
            }
            out << "yyjson_mut_val* encodeValue(yyjson_mut_doc* doc, const " << s.name << "& value) {\n";
            out << "  yyjson_mut_val* obj = yyjson_mut_obj(doc);\n";
            if (s.fields.empty()) {
                out << "  (void)value;\n";
            }
            for (const auto &f : s.fields) {
                const std::string fieldName = toCamelCase(f.name);
                const std::string jsonKey = escapeCppString(f.jsonName.empty() ? f.name : f.jsonName);
                if (f.type.kind == TypeRef::Kind::Optional) {
                    out << "  if (value." << fieldName << ".has_value()) {\n";
                    out << "    yyjson_mut_obj_add(obj, yyjson_mut_str(doc, \"" << jsonKey
                        << "\"), encodeValue(doc, *value." << fieldName << "));\n";
                    out << "  }\n";
                } else {
                    out << "  yyjson_mut_obj_add(obj, yyjson_mut_str(doc, \"" << jsonKey
                        << "\"), encodeValue(doc, value." << fieldName << "));\n";
                }
            }
            out << "  return obj;\n";
            out << "}\n\n";

            out << "unicxx::Result<" << s.name << "> decodeValue(yyjson_val* j, std::type_identity<"
                << s.name << ">, const std::string& path) {\n";
            out << "  if (!yyjson_is_obj(j)) {\n";
            out << "    return unicxx::Result<" << s.name << ">::err(jsonError(path, \"object\"));\n";
            out << "  }\n";
            out << "  " << s.name << " out;\n";
            if (s.fields.empty()) {
                out << "  (void)path;\n";
            }
            for (const auto &f : s.fields) {
                const std::string fieldName = toCamelCase(f.name);
                const std::string rawKey = f.jsonName.empty() ? f.name : f.jsonName;
                const std::string jsonKey = escapeCppString(rawKey);
                const TypeRef &targetType =
                    (f.type.kind == TypeRef::Kind::Optional) ? f.type.typeArgs[0] : f.type;
                out << "  if (yyjson_val* fieldVal = yyjson_obj_getn(j, \"" << jsonKey << "\", "
                    << rawKey.size() << "); fieldVal != nullptr && !yyjson_is_null(fieldVal)) {\n";
                out << "    auto decoded = decodeValue(fieldVal, std::type_identity<" << cppType(targetType, module)
                    << ">{}, childPath(path, \"" << jsonKey << "\"));\n";
                out << "    if (!decoded.isOk()) {\n";
                out << "      return unicxx::Result<" << s.name << ">::err(decoded.error());\n";
                out << "    }\n";
                out << "    out." << fieldName << " = decoded.takeValue();\n";
                out << "  }\n";
            }
            out << "  return unicxx::Result<" << s.name << ">::ok(std::move(out));\n";
            out << "}\n\n";
        }

        out << "}  // namespace\n\n";

        // Public string-only entrypoints
        for (const auto &e : module.enums) {
            if (!e.json) {
                continue;
            }
            out << "std::string toJsonString(" << e.name << " value) {\n";
            out << "  MutDoc doc;\n";
            out << "  return doc.dump(encodeValue(doc.doc, value));\n";
            out << "}\n\n";

            out << "unicxx::Result<" << e.name << "> fromJsonString(std::string_view text, std::type_identity<"
                << e.name << ">) {\n";
            out << "  ReadDoc doc(text);\n";
            out << "  if (!doc.root()) {\n";
            out << "    return unicxx::Result<" << e.name << ">::err(unicxx::BizError{-2, \"Invalid JSON\"});\n";
            out << "  }\n";
            out << "  return decodeValue(doc.root(), std::type_identity<" << e.name << ">{}, {});\n";
            out << "}\n\n";
        }

        for (const auto &s : module.structs) {
            if (!s.json) {
                continue;
            }
            out << "std::string toJsonString(const " << s.name << "& value) {\n";
            out << "  MutDoc doc;\n";
            out << "  return doc.dump(encodeValue(doc.doc, value));\n";
            out << "}\n\n";

            out << "unicxx::Result<" << s.name << "> fromJsonString(std::string_view text, std::type_identity<"
                << s.name << ">) {\n";
            out << "  ReadDoc doc(text);\n";
            out << "  if (!doc.root()) {\n";
            out << "    return unicxx::Result<" << s.name << ">::err(unicxx::BizError{-2, \"Invalid JSON\"});\n";
            out << "  }\n";
            out << "  return decodeValue(doc.root(), std::type_identity<" << s.name << ">{}, {});\n";
            out << "}\n\n";
        }

        out << "}  // namespace " << ns << "\n";
        files.push_back({dirPrefix + sourceName, out.str()});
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
                out << "  " << toPascalCase(e.values[i].name) << " = " << i << ",\n";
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

        // 6. Optional JSON serializer/deserializer (only emitted if any @json declaration exists)
        emitJsonFiles(module, ns, dirPrefix, files);

        return files;
    }
};

}  // namespace

std::unique_ptr<ICodeGenerator> createCppGenerator() {
    return std::make_unique<CppGenerator>();
}

}  // namespace unicxx::idl
