#include "parser.h"

#include "generator.h"

#include <cctype>
#include <cstdint>
#include <limits>
#include <unordered_set>

namespace unicxx::idl {

bool ModuleSpec::hasEnum(const std::string &name) const {
    for (const auto &item : enums) {
        if (item.name == name) {
            return true;
        }
    }
    return false;
}

bool ModuleSpec::hasStruct(const std::string &name) const {
    for (const auto &item : structs) {
        if (item.name == name) {
            return true;
        }
    }
    return false;
}

bool ModuleSpec::hasCallback(const std::string &name) const {
    for (const auto &item : callbacks) {
        if (item.name == name) {
            return true;
        }
    }
    return false;
}

bool ModuleSpec::hasInterface(const std::string &name) const {
    for (const auto &item : interfaces) {
        if (item.name == name) {
            return true;
        }
    }
    return false;
}

const EnumSpec *ModuleSpec::findEnum(const std::string &name) const {
    for (const auto &item : enums) {
        if (item.name == name) {
            return &item;
        }
    }
    return nullptr;
}

const StructSpec *ModuleSpec::findStruct(const std::string &name) const {
    for (const auto &item : structs) {
        if (item.name == name) {
            return &item;
        }
    }
    return nullptr;
}

bool ModuleSpec::hasJsonStructs() const {
    for (const auto &item : structs) {
        if (item.json) {
            return true;
        }
    }
    return false;
}

bool ModuleSpec::hasPlatformApi() const {
    if (!interfaces.empty() || !callbacks.empty()) {
        return true;
    }
    for (const auto &item : enums) {
        if (!item.internal) {
            return true;
        }
    }
    for (const auto &item : structs) {
        if (!item.internal) {
            return true;
        }
    }
    return false;
}

namespace {

enum class TokenKind {
    EndOfFile,
    Identifier,
    StringLiteral,
    LBrace,
    RBrace,
    LParen,
    RParen,
    LAngle,
    RAngle,
    Colon,
    DoubleColon,
    Semicolon,
    Comma,
    Dot,
    At,
    Arrow,
    Equals,
    IntegerLiteral,
    Invalid,
};

struct Token {
    TokenKind kind = TokenKind::EndOfFile;
    std::string text;
    SourceLocation location;
};

std::string formatError(const SourceLocation &loc, const std::string &message) {
    return "line " + std::to_string(loc.line) + ":" + std::to_string(loc.column) + ": " + message;
}

class Lexer {
  public:
    explicit Lexer(std::string_view source)
        : source_(source) {
    }

    std::vector<Token> tokenize(std::string &error) {
        std::vector<Token> tokens;
        while (!eof()) {
            skipWhitespaceAndComments(error);
            if (!error.empty() || eof()) {
                break;
            }

            SourceLocation loc{line_, column_};
            char ch = peek();

            if (isIdentStart(ch)) {
                std::string ident;
                while (!eof() && isIdentPart(peek())) {
                    ident.push_back(advance());
                }
                tokens.push_back({TokenKind::Identifier, std::move(ident), loc});
                continue;
            }

            if (ch == '"') {
                advance();  // opening '"'
                std::string value;
                bool closed = false;
                while (!eof()) {
                    char next = advance();
                    if (next == '"') {
                        closed = true;
                        break;
                    }
                    if (next == '\n' || next == '\r') {
                        error = formatError(loc, "unterminated string literal");
                        return {};
                    }
                    if (next == '\\') {
                        if (eof()) {
                            error = formatError(loc, "unterminated escape sequence in string literal");
                            return {};
                        }
                        char escaped = advance();
                        switch (escaped) {
                            case '"':
                                value.push_back('"');
                                break;
                            case '\\':
                                value.push_back('\\');
                                break;
                            case '/':
                                value.push_back('/');
                                break;
                            case 'n':
                                value.push_back('\n');
                                break;
                            case 'r':
                                value.push_back('\r');
                                break;
                            case 't':
                                value.push_back('\t');
                                break;
                            default:
                                error = formatError(loc, std::string("unsupported escape '\\") + escaped + "'");
                                return {};
                        }
                        continue;
                    }
                    value.push_back(next);
                }
                if (!closed) {
                    error = formatError(loc, "unterminated string literal");
                    return {};
                }
                tokens.push_back({TokenKind::StringLiteral, std::move(value), loc});
                continue;
            }

            if (std::isdigit(static_cast<unsigned char>(ch)) != 0 ||
                (ch == '-' && std::isdigit(static_cast<unsigned char>(peek(1))) != 0)) {
                std::string digits;
                digits.push_back(advance());
                while (!eof() && std::isdigit(static_cast<unsigned char>(peek())) != 0) {
                    digits.push_back(advance());
                }
                tokens.push_back({TokenKind::IntegerLiteral, std::move(digits), loc});
                continue;
            }

            advance();
            switch (ch) {
                case '=':
                    tokens.push_back({TokenKind::Equals, "=", loc});
                    break;
                case '{':
                    tokens.push_back({TokenKind::LBrace, "{", loc});
                    break;
                case '}':
                    tokens.push_back({TokenKind::RBrace, "}", loc});
                    break;
                case '(':
                    tokens.push_back({TokenKind::LParen, "(", loc});
                    break;
                case ')':
                    tokens.push_back({TokenKind::RParen, ")", loc});
                    break;
                case '<':
                    tokens.push_back({TokenKind::LAngle, "<", loc});
                    break;
                case '>':
                    tokens.push_back({TokenKind::RAngle, ">", loc});
                    break;
                case ';':
                    tokens.push_back({TokenKind::Semicolon, ";", loc});
                    break;
                case ',':
                    tokens.push_back({TokenKind::Comma, ",", loc});
                    break;
                case '.':
                    tokens.push_back({TokenKind::Dot, ".", loc});
                    break;
                case '@':
                    tokens.push_back({TokenKind::At, "@", loc});
                    break;
                case ':':
                    if (!eof() && peek() == ':') {
                        advance();
                        tokens.push_back({TokenKind::DoubleColon, "::", loc});
                    } else {
                        tokens.push_back({TokenKind::Colon, ":", loc});
                    }
                    break;
                case '-':
                    if (!eof() && peek() == '>') {
                        advance();
                        tokens.push_back({TokenKind::Arrow, "->", loc});
                    } else {
                        error = formatError(loc, "unexpected character '-' (expected '->')");
                        return {};
                    }
                    break;
                default:
                    error = formatError(loc, std::string("unexpected character '") + ch + "'");
                    return {};
            }
        }

        tokens.push_back({TokenKind::EndOfFile, "", {line_, column_}});
        return tokens;
    }

  private:
    static bool isIdentStart(char ch) {
        return std::isalpha(static_cast<unsigned char>(ch)) != 0 || ch == '_';
    }

    static bool isIdentPart(char ch) {
        return std::isalnum(static_cast<unsigned char>(ch)) != 0 || ch == '_';
    }

    bool eof() const {
        return index_ >= source_.size();
    }
    char peek(size_t offset = 0) const {
        return (index_ + offset < source_.size()) ? source_[index_ + offset] : '\0';
    }

    char advance() {
        char ch = source_[index_++];
        if (ch == '\n') {
            ++line_;
            column_ = 1;
        } else {
            ++column_;
        }
        return ch;
    }

    void skipWhitespaceAndComments(std::string &error) {
        while (!eof()) {
            char ch = peek();
            if (std::isspace(static_cast<unsigned char>(ch)) != 0) {
                advance();
                continue;
            }
            if (ch == '/' && peek(1) == '/') {
                while (!eof() && peek() != '\n') {
                    advance();
                }
                continue;
            }
            if (ch == '/' && peek(1) == '*') {
                SourceLocation startLoc{line_, column_};
                advance();
                advance();
                bool closed = false;
                while (!eof()) {
                    if (peek() == '*' && peek(1) == '/') {
                        advance();
                        advance();
                        closed = true;
                        break;
                    }
                    advance();
                }
                if (!closed) {
                    error = formatError(startLoc, "unterminated block comment");
                    return;
                }
                continue;
            }
            break;
        }
    }

    std::string_view source_;
    size_t index_ = 0;
    size_t line_ = 1;
    size_t column_ = 1;
};

class Parser {
  public:
    explicit Parser(std::vector<Token> tokens)
        : tokens_(std::move(tokens)) {
    }

    struct DeclAnnotations {
        bool json = false;
        bool jsonString = false;
        bool internal = false;
        bool any() const {
            return json || internal;
        }
    };

    ParseResult parse() {
        ParseResult result;
        while (!check(TokenKind::EndOfFile)) {
            SourceLocation declStartLoc = current().location;
            DeclAnnotations annotations;
            if (!parseDeclAnnotations(annotations, result.error)) {
                return result;
            }

            if (!check(TokenKind::Identifier)) {
                result.error = formatError(current().location,
                                           "expected top-level declaration, got '" + current().text + "'");
                return result;
            }

            const std::string &keyword = current().text;
            if (keyword == "enum") {
                if (!parseEnum(annotations, result))
                    return result;
            } else if (keyword == "struct") {
                if (!parseStruct(annotations, result))
                    return result;
            } else {
                if (annotations.any()) {
                    result.error = formatError(declStartLoc,
                                               "annotations @json/@internal are only allowed on enum or struct");
                    return result;
                }
                if (keyword == "module") {
                    if (!parseModuleDirective(result))
                        return result;
                } else if (keyword == "namespace") {
                    if (!parseNamespaceDirective(result))
                        return result;
                } else if (keyword == "objc_prefix") {
                    if (!parseObjcPrefixDirective(result))
                        return result;
                } else if (keyword == "java_package") {
                    if (!parseJavaPackageDirective(result))
                        return result;
                } else if (keyword == "callback") {
                    if (!parseCallback(result))
                        return result;
                } else if (keyword == "interface") {
                    if (!parseInterface(result))
                        return result;
                } else {
                    result.error = formatError(current().location, "unknown top-level keyword '" + keyword + "'");
                    return result;
                }
            }
        }

        result.error = validateModule(result.module);
        return result;
    }

  private:
    const Token &current() const {
        return tokens_[pos_];
    }
    bool check(TokenKind kind) const {
        return current().kind == kind;
    }

    const Token &advance() {
        if (pos_ + 1 < tokens_.size()) {
            return tokens_[pos_++];
        }
        return tokens_.back();
    }

    bool consume(TokenKind kind, const char *expected, std::string &error) {
        if (!check(kind)) {
            error = formatError(current().location,
                                std::string("expected ") + expected + ", got '" + current().text + "'");
            return false;
        }
        advance();
        return true;
    }

    bool consumeIdentifier(std::string &out, const char *expected, std::string &error) {
        if (!check(TokenKind::Identifier)) {
            error = formatError(current().location,
                                std::string("expected ") + expected + ", got '" + current().text + "'");
            return false;
        }
        out = current().text;
        advance();
        return true;
    }

    bool parseModuleDirective(ParseResult &result) {
        advance();  // 'module'
        if (!consumeIdentifier(result.module.moduleName, "module name", result.error))
            return false;
        return consume(TokenKind::Semicolon, "';'", result.error);
    }

    bool parseNamespaceDirective(ParseResult &result) {
        advance();  // 'namespace'
        std::string part;
        if (!consumeIdentifier(part, "namespace identifier", result.error))
            return false;
        std::string full = part;
        while (check(TokenKind::DoubleColon)) {
            advance();
            if (!consumeIdentifier(part, "namespace identifier", result.error))
                return false;
            full += "::";
            full += part;
        }
        result.module.cppNamespace = std::move(full);
        return consume(TokenKind::Semicolon, "';'", result.error);
    }

    bool parseObjcPrefixDirective(ParseResult &result) {
        advance();  // 'objc_prefix'
        if (!consumeIdentifier(result.module.objcPrefix, "objc_prefix value", result.error)) {
            return false;
        }
        return consume(TokenKind::Semicolon, "';'", result.error);
    }

    bool parseJavaPackageDirective(ParseResult &result) {
        advance();  // 'java_package'
        std::string part;
        if (!consumeIdentifier(part, "java package segment", result.error))
            return false;
        std::string full = part;
        while (check(TokenKind::Dot)) {
            advance();
            if (!consumeIdentifier(part, "java package segment", result.error))
                return false;
            full += ".";
            full += part;
        }
        result.module.javaPackage = std::move(full);
        return consume(TokenKind::Semicolon, "';'", result.error);
    }

    bool consumeStringLiteral(std::string &out, const char *expected, std::string &error) {
        if (!check(TokenKind::StringLiteral)) {
            error = formatError(current().location,
                                std::string("expected ") + expected + ", got '" + current().text + "'");
            return false;
        }
        out = current().text;
        advance();
        return true;
    }

    bool parseDeclAnnotations(DeclAnnotations &annotations, std::string &error) {
        while (check(TokenKind::At)) {
            SourceLocation atLoc = current().location;
            advance();
            std::string name;
            if (!consumeIdentifier(name, "annotation name", error)) {
                return false;
            }
            if (name == "json") {
                if (annotations.json) {
                    error = formatError(atLoc, "duplicate annotation '@json'");
                    return false;
                }
                if (check(TokenKind::LParen)) {
                    // Only `@json(string)` is accepted (string-encoded enums).
                    advance();
                    std::string mode;
                    if (!consumeIdentifier(mode, "'string'", error)) {
                        return false;
                    }
                    if (mode != "string") {
                        error = formatError(atLoc, "top-level '@json' only accepts '(string)'");
                        return false;
                    }
                    if (!consume(TokenKind::RParen, "')'", error)) {
                        return false;
                    }
                    annotations.jsonString = true;
                }
                annotations.json = true;
            } else if (name == "internal") {
                if (annotations.internal) {
                    error = formatError(atLoc, "duplicate annotation '@internal'");
                    return false;
                }
                if (check(TokenKind::LParen)) {
                    error = formatError(current().location, "top-level '@internal' does not accept arguments");
                    return false;
                }
                annotations.internal = true;
            } else {
                error = formatError(atLoc, "unknown declaration annotation '@" + name + "' (expected @json or @internal)");
                return false;
            }
        }
        return true;
    }

    bool parseMemberJsonName(std::string &jsonName, std::string &error) {
        if (!check(TokenKind::At)) {
            return true;
        }
        SourceLocation atLoc = current().location;
        advance();
        std::string name;
        if (!consumeIdentifier(name, "member annotation", error)) {
            return false;
        }
        if (name != "json") {
            error = formatError(atLoc, "unknown member annotation '@" + name + "' (expected @json(\"...\"))");
            return false;
        }
        if (!consume(TokenKind::LParen, "'('", error)) {
            return false;
        }
        if (!consumeStringLiteral(jsonName, "string literal", error)) {
            return false;
        }
        if (jsonName.empty()) {
            error = formatError(atLoc, "@json name cannot be empty");
            return false;
        }
        if (!consume(TokenKind::RParen, "')'", error)) {
            return false;
        }
        return true;
    }

    bool parseEnum(const DeclAnnotations &annotations, ParseResult &result) {
        EnumSpec spec;
        spec.location = current().location;
        spec.json = annotations.json;
        spec.jsonString = annotations.jsonString;
        spec.internal = annotations.internal;
        advance();  // 'enum'
        if (!consumeIdentifier(spec.name, "enum name", result.error))
            return false;
        if (!consume(TokenKind::LBrace, "'{'", result.error))
            return false;

        int64_t nextValue = 0;
        while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
            EnumValueSpec value;
            value.location = current().location;
            if (!parseMemberJsonName(value.jsonName, result.error))
                return false;
            if (!consumeIdentifier(value.name, "enum value", result.error))
                return false;
            if (check(TokenKind::Equals)) {
                advance();
                if (!check(TokenKind::IntegerLiteral)) {
                    result.error = formatError(current().location, "expected integer after '='");
                    return false;
                }
                const std::string &text = current().text;
                // Bounded digit count keeps stoll in range; int32 range is checked below.
                nextValue = text.size() > 12 ? std::numeric_limits<int64_t>::max() : std::stoll(text);
                advance();
            }
            if (nextValue < std::numeric_limits<int32_t>::min() ||
                nextValue > std::numeric_limits<int32_t>::max()) {
                result.error = formatError(value.location,
                                           "enum value '" + value.name + "' is out of i32 range");
                return false;
            }
            value.value = static_cast<int32_t>(nextValue);
            ++nextValue;
            spec.values.push_back(std::move(value));
            if (check(TokenKind::Comma)) {
                advance();
            } else if (!check(TokenKind::RBrace)) {
                result.error = formatError(current().location, "expected ',' or '}' in enum");
                return false;
            }
        }

        if (!consume(TokenKind::RBrace, "'}'", result.error))
            return false;
        if (check(TokenKind::Semicolon)) {
            advance();
        }
        result.module.enums.push_back(std::move(spec));
        return true;
    }

    bool parseStruct(const DeclAnnotations &annotations, ParseResult &result) {
        StructSpec spec;
        spec.location = current().location;
        if (annotations.jsonString) {
            result.error = formatError(spec.location, "'@json(string)' is only allowed on enum");
            return false;
        }
        spec.json = annotations.json;
        spec.internal = annotations.internal;
        advance();  // 'struct'
        if (!consumeIdentifier(spec.name, "struct name", result.error))
            return false;
        if (!consume(TokenKind::LBrace, "'{'", result.error))
            return false;

        while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
            FieldSpec field;
            field.location = current().location;
            if (!parseMemberJsonName(field.jsonName, result.error))
                return false;
            if (!consumeIdentifier(field.name, "field name", result.error))
                return false;
            if (!consume(TokenKind::Colon, "':'", result.error))
                return false;
            if (!parseType(field.type, result.error))
                return false;
            if (!consume(TokenKind::Semicolon, "';'", result.error))
                return false;
            spec.fields.push_back(std::move(field));
        }

        if (!consume(TokenKind::RBrace, "'}'", result.error))
            return false;
        if (check(TokenKind::Semicolon)) {
            advance();
        }
        result.module.structs.push_back(std::move(spec));
        return true;
    }

    bool parseCallback(ParseResult &result) {
        CallbackSpec spec;
        spec.location = current().location;
        advance();  // 'callback'
        if (!consumeIdentifier(spec.name, "callback name", result.error))
            return false;
        if (!consume(TokenKind::LBrace, "'{'", result.error))
            return false;

        while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
            CallbackMethodSpec method;
            method.location = current().location;
            if (check(TokenKind::At)) {
                advance();
                std::string annotation;
                if (!consumeIdentifier(annotation, "thread annotation", result.error))
                    return false;
                if (annotation == "main") {
                    method.thread = CallbackThread::Main;
                } else if (annotation == "any") {
                    method.thread = CallbackThread::Any;
                } else {
                    result.error = formatError(method.location,
                                               "unknown callback annotation '@" + annotation +
                                                   "' (expected @main or @any)");
                    return false;
                }
            }
            if (!consumeIdentifier(method.name, "callback method name", result.error))
                return false;
            if (!parseParamList(method.params, result.error))
                return false;
            if (!consume(TokenKind::Semicolon, "';'", result.error))
                return false;
            spec.methods.push_back(std::move(method));
        }

        if (!consume(TokenKind::RBrace, "'}'", result.error))
            return false;
        if (check(TokenKind::Semicolon)) {
            advance();
        }
        result.module.callbacks.push_back(std::move(spec));
        return true;
    }

    bool parseInterface(ParseResult &result) {
        InterfaceSpec spec;
        spec.location = current().location;
        advance();  // 'interface'
        if (!consumeIdentifier(spec.name, "interface name", result.error))
            return false;
        if (!consume(TokenKind::LBrace, "'{'", result.error))
            return false;

        while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
            SourceLocation methodLoc = current().location;
            std::string methodName;
            if (!consumeIdentifier(methodName, "interface method name", result.error))
                return false;

            if (methodName == "init") {
                if (spec.init.has_value()) {
                    result.error = formatError(methodLoc,
                                               "duplicate init declaration in interface '" + spec.name + "'");
                    return false;
                }
                InitSpec initSpec;
                initSpec.location = methodLoc;
                if (!parseParamList(initSpec.params, result.error))
                    return false;
                if (check(TokenKind::Arrow)) {
                    result.error = formatError(current().location, "init cannot declare a return type");
                    return false;
                }
                if (!consume(TokenKind::Semicolon, "';'", result.error))
                    return false;
                spec.init = std::move(initSpec);
                continue;
            }

            InterfaceMethodSpec method;
            method.location = methodLoc;
            method.name = std::move(methodName);
            if (!parseParamList(method.params, result.error))
                return false;
            if (check(TokenKind::Arrow)) {
                advance();
                if (!parseType(method.returnType, result.error))
                    return false;
            } else {
                method.returnType.kind = TypeRef::Kind::Void;
            }
            if (!consume(TokenKind::Semicolon, "';'", result.error))
                return false;
            spec.methods.push_back(std::move(method));
        }

        if (!consume(TokenKind::RBrace, "'}'", result.error))
            return false;
        if (check(TokenKind::Semicolon)) {
            advance();
        }
        result.module.interfaces.push_back(std::move(spec));
        return true;
    }

    bool parseParamList(std::vector<ParamSpec> &params, std::string &error) {
        if (!consume(TokenKind::LParen, "'('", error))
            return false;
        while (!check(TokenKind::RParen) && !check(TokenKind::EndOfFile)) {
            ParamSpec param;
            param.location = current().location;
            if (!consumeIdentifier(param.name, "parameter name", error))
                return false;
            if (!consume(TokenKind::Colon, "':'", error))
                return false;
            if (!parseType(param.type, error))
                return false;
            params.push_back(std::move(param));

            if (check(TokenKind::Comma)) {
                advance();
            } else if (!check(TokenKind::RParen)) {
                error = formatError(current().location, "expected ',' or ')' in parameter list");
                return false;
            }
        }
        return consume(TokenKind::RParen, "')'", error);
    }

    bool parseType(TypeRef &type, std::string &error) {
        type.location = current().location;
        std::string name;
        if (!consumeIdentifier(name, "type name", error))
            return false;

        if (name == "bool") {
            type.kind = TypeRef::Kind::Bool;
            return true;
        }
        if (name == "i32") {
            type.kind = TypeRef::Kind::I32;
            return true;
        }
        if (name == "i64") {
            type.kind = TypeRef::Kind::I64;
            return true;
        }
        if (name == "f64") {
            type.kind = TypeRef::Kind::F64;
            return true;
        }
        if (name == "string") {
            type.kind = TypeRef::Kind::String;
            return true;
        }
        if (name == "bytes") {
            type.kind = TypeRef::Kind::Bytes;
            return true;
        }
        if (name == "list") {
            type.kind = TypeRef::Kind::List;
            if (!consume(TokenKind::LAngle, "'<'", error))
                return false;
            TypeRef elem;
            if (!parseType(elem, error))
                return false;
            type.typeArgs.push_back(std::move(elem));
            return consume(TokenKind::RAngle, "'>'", error);
        }
        if (name == "optional") {
            type.kind = TypeRef::Kind::Optional;
            if (!consume(TokenKind::LAngle, "'<'", error))
                return false;
            TypeRef elem;
            if (!parseType(elem, error))
                return false;
            type.typeArgs.push_back(std::move(elem));
            return consume(TokenKind::RAngle, "'>'", error);
        }
        if (name == "map") {
            type.kind = TypeRef::Kind::Map;
            if (!consume(TokenKind::LAngle, "'<'", error))
                return false;
            TypeRef key;
            if (!parseType(key, error))
                return false;
            if (!consume(TokenKind::Comma, "','", error))
                return false;
            TypeRef val;
            if (!parseType(val, error))
                return false;
            type.typeArgs.push_back(std::move(key));
            type.typeArgs.push_back(std::move(val));
            return consume(TokenKind::RAngle, "'>'", error);
        }

        type.kind = TypeRef::Kind::Named;
        type.name = std::move(name);
        return true;
    }

    std::vector<Token> tokens_;
    size_t pos_ = 0;
};

std::string validateType(const ModuleSpec &module,
                         const TypeRef &type,
                         bool allowCallback,
                         bool allowInternal) {
    switch (type.kind) {
        case TypeRef::Kind::Void:
        case TypeRef::Kind::Bool:
        case TypeRef::Kind::I32:
        case TypeRef::Kind::I64:
        case TypeRef::Kind::F64:
        case TypeRef::Kind::String:
        case TypeRef::Kind::Bytes:
            return {};
        case TypeRef::Kind::List:
        case TypeRef::Kind::Optional:
            if (type.typeArgs.size() != 1) {
                return formatError(type.location, "container expects exactly 1 type argument");
            }
            return validateType(module, type.typeArgs[0], false, allowInternal);
        case TypeRef::Kind::Map:
            if (type.typeArgs.size() != 2) {
                return formatError(type.location, "map expects exactly 2 type arguments");
            }
            if (type.typeArgs[0].kind != TypeRef::Kind::String) {
                return formatError(type.typeArgs[0].location, "map key type must be 'string'");
            }
            return validateType(module, type.typeArgs[1], false, allowInternal);
        case TypeRef::Kind::Named:
            if (const auto *e = module.findEnum(type.name)) {
                if (!allowInternal && e->internal) {
                    return formatError(type.location,
                                       "non-internal declaration cannot reference @internal enum '" +
                                           type.name + "'");
                }
                return {};
            }
            if (const auto *s = module.findStruct(type.name)) {
                if (!allowInternal && s->internal) {
                    return formatError(type.location,
                                       "non-internal declaration cannot reference @internal struct '" +
                                           type.name + "'");
                }
                return {};
            }
            if (allowCallback && module.hasCallback(type.name)) {
                return {};
            }
            if (module.hasCallback(type.name)) {
                return formatError(type.location,
                                   "callback type '" + type.name + "' can only be used as interface parameter");
            }
            return formatError(type.location, "unknown type '" + type.name + "'");
    }
    return {};
}

std::string validateJsonType(const ModuleSpec &module,
                             const TypeRef &type,
                             const std::string &ownerStruct) {
    switch (type.kind) {
        case TypeRef::Kind::Void:
        case TypeRef::Kind::Bool:
        case TypeRef::Kind::I32:
        case TypeRef::Kind::I64:
        case TypeRef::Kind::F64:
        case TypeRef::Kind::String:
            return {};
        case TypeRef::Kind::Bytes:
            return formatError(type.location,
                               "bytes type is not supported in @json struct '" + ownerStruct + "'");
        case TypeRef::Kind::List:
        case TypeRef::Kind::Optional:
            return validateJsonType(module, type.typeArgs[0], ownerStruct);
        case TypeRef::Kind::Map:
            return validateJsonType(module, type.typeArgs[1], ownerStruct);
        case TypeRef::Kind::Named:
            if (const auto *e = module.findEnum(type.name)) {
                if (!e->json) {
                    return formatError(type.location,
                                       "enum '" + type.name + "' referenced by @json struct '" +
                                           ownerStruct + "' must also be annotated with @json");
                }
                return {};
            }
            if (const auto *s = module.findStruct(type.name)) {
                if (!s->json) {
                    return formatError(type.location,
                                       "struct '" + type.name + "' referenced by @json struct '" +
                                           ownerStruct + "' must also be annotated with @json");
                }
                return {};
            }
            return {};
    }
    return {};
}

}  // namespace

ParseResult parseIdl(std::string_view source) {
    ParseResult result;
    Lexer lexer(source);
    auto tokens = lexer.tokenize(result.error);
    if (!result.error.empty()) {
        return result;
    }

    Parser parser(std::move(tokens));
    return parser.parse();
}

std::string validateModule(const ModuleSpec &module) {
    if (module.moduleName.empty()) {
        return "missing required directive: module <name>;";
    }

    std::unordered_set<std::string> definedNames;
    auto registerName = [&](const std::string &name, const SourceLocation &loc) -> std::string {
        if (!definedNames.insert(name).second) {
            return formatError(loc, "duplicate declaration '" + name + "'");
        }
        // Each declaration generates <snake_name>.h next to the <module>.h umbrella header.
        if (toSnakeCase(name) == module.moduleName) {
            return formatError(loc, "declaration '" + name + "' conflicts with module '" +
                                        module.moduleName + "' umbrella header '" +
                                        module.moduleName + ".h'");
        }
        return {};
    };

    for (const auto &e : module.enums) {
        if (auto err = registerName(e.name, e.location); !err.empty())
            return err;
        if (e.values.empty()) {
            return formatError(e.location, "enum '" + e.name + "' must declare at least one value");
        }
        std::unordered_set<std::string> values;
        std::unordered_set<int32_t> numericValues;
        std::unordered_set<std::string> jsonValues;
        for (const auto &v : e.values) {
            if (!values.insert(v.name).second) {
                return formatError(v.location, "duplicate enum value '" + v.name + "' in '" + e.name + "'");
            }
            if (!numericValues.insert(v.value).second) {
                return formatError(v.location, "duplicate enum number " + std::to_string(v.value) +
                                                   " for '" + v.name + "' in '" + e.name + "'");
            }
            if (!e.jsonString && !v.jsonName.empty()) {
                return formatError(v.location,
                                   "enum value '@json' requires enclosing enum '" + e.name +
                                       "' to be annotated with @json(string)");
            }
            if (e.jsonString) {
                const std::string &key = v.jsonName.empty() ? v.name : v.jsonName;
                if (!jsonValues.insert(key).second) {
                    return formatError(v.location,
                                       "duplicate JSON enum value '" + key + "' in '" + e.name + "'");
                }
            }
        }
    }

    for (const auto &s : module.structs) {
        if (auto err = registerName(s.name, s.location); !err.empty())
            return err;
    }
    for (const auto &c : module.callbacks) {
        if (auto err = registerName(c.name, c.location); !err.empty())
            return err;
    }
    for (const auto &i : module.interfaces) {
        if (auto err = registerName(i.name, i.location); !err.empty())
            return err;
    }

    for (const auto &s : module.structs) {
        std::unordered_set<std::string> fieldNames;
        std::unordered_set<std::string> jsonKeys;
        for (const auto &f : s.fields) {
            if (!fieldNames.insert(f.name).second) {
                return formatError(f.location, "duplicate field '" + f.name + "' in struct '" + s.name + "'");
            }
            if (!s.json && !f.jsonName.empty()) {
                return formatError(f.location,
                                   "field '@json' requires enclosing struct '" + s.name +
                                       "' to be annotated with @json");
            }
            if (auto err = validateType(module, f.type, false, s.internal); !err.empty())
                return err;
            if (s.json) {
                const std::string &key = f.jsonName.empty() ? f.name : f.jsonName;
                if (!jsonKeys.insert(key).second) {
                    return formatError(f.location,
                                       "duplicate JSON key '" + key + "' in struct '" + s.name + "'");
                }
                if (auto err = validateJsonType(module, f.type, s.name); !err.empty())
                    return err;
            }
        }
    }

    for (const auto &c : module.callbacks) {
        for (const auto &m : c.methods) {
            for (const auto &p : m.params) {
                if (auto err = validateType(module, p.type, false, false); !err.empty())
                    return err;
            }
        }
    }

    for (const auto &i : module.interfaces) {
        if (i.init.has_value()) {
            for (const auto &p : i.init->params) {
                if (auto err = validateType(module, p.type, true, false); !err.empty())
                    return err;
            }
        }
        for (const auto &m : i.methods) {
            for (const auto &p : m.params) {
                if (auto err = validateType(module, p.type, true, false); !err.empty())
                    return err;
            }
            if (auto err = validateType(module, m.returnType, false, false); !err.empty())
                return err;
        }
    }

    return {};
}

}  // namespace unicxx::idl
