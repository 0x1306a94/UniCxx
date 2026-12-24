#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace unicxx::idl {

struct SourceLocation {
    size_t line = 1;
    size_t column = 1;
};

struct TypeRef {
    enum class Kind {
        Void,
        Bool,
        I32,
        I64,
        F64,
        String,
        Bytes,
        List,
        Map,
        Optional,
        Named,
    };

    Kind kind = Kind::Void;
    std::string name;
    std::vector<TypeRef> typeArgs;
    SourceLocation location;
};

struct EnumValueSpec {
    std::string name;
    std::string jsonName;
    int32_t value = 0;  // explicit `NAME = N`, otherwise previous + 1 (first = 0)
    SourceLocation location;
};

struct EnumSpec {
    std::string name;
    std::vector<EnumValueSpec> values;
    bool json = false;
    bool jsonString = false;  // @json(string): encode by name instead of numeric value
    bool internal = false;
    SourceLocation location;
};

struct FieldSpec {
    std::string name;
    std::string jsonName;
    TypeRef type;
    SourceLocation location;
};

struct StructSpec {
    std::string name;
    std::vector<FieldSpec> fields;
    bool json = false;
    bool internal = false;
    SourceLocation location;
};

enum class CallbackThread {
    Any,
    Main,
};

struct ParamSpec {
    std::string name;
    TypeRef type;
    SourceLocation location;
};

struct CallbackMethodSpec {
    std::string name;
    std::vector<ParamSpec> params;
    CallbackThread thread = CallbackThread::Any;
    SourceLocation location;
};

struct CallbackSpec {
    std::string name;
    std::vector<CallbackMethodSpec> methods;
    SourceLocation location;
};

struct InterfaceMethodSpec {
    std::string name;
    std::vector<ParamSpec> params;
    TypeRef returnType;
    SourceLocation location;
};

struct InitSpec {
    std::vector<ParamSpec> params;
    SourceLocation location;
};

struct InterfaceSpec {
    std::string name;
    std::optional<InitSpec> init;
    std::vector<InterfaceMethodSpec> methods;
    SourceLocation location;
};

struct ModuleSpec {
    std::string moduleName;
    std::string cppNamespace;
    std::string objcPrefix;
    std::string javaPackage;

    std::vector<EnumSpec> enums;
    std::vector<StructSpec> structs;
    std::vector<CallbackSpec> callbacks;
    std::vector<InterfaceSpec> interfaces;

    bool hasEnum(const std::string &name) const;
    bool hasStruct(const std::string &name) const;
    bool hasCallback(const std::string &name) const;
    bool hasInterface(const std::string &name) const;

    const EnumSpec *findEnum(const std::string &name) const;
    const StructSpec *findStruct(const std::string &name) const;
    bool hasJsonStructs() const;
    // True if any declaration is exposed to platform bindings (non-@internal type,
    // callback, or interface). Modules without one only need C++ generation.
    bool hasPlatformApi() const;
};

}  // namespace unicxx::idl
