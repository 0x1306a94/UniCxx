#pragma once

#include "ast.h"

#include <string>
#include <string_view>

namespace unicxx::idl {

struct ParseResult {
    ModuleSpec module;
    std::string error;

    bool ok() const {
        return error.empty();
    }
};

ParseResult parseIdl(std::string_view source);
std::string validateModule(const ModuleSpec &module);

}  // namespace unicxx::idl
