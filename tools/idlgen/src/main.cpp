#include "generator.h"
#include "parser.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {

void printUsage() {
    std::cerr << "Usage: unicxx-idlgen --idl <file.unicxx> --out <dir> [--targets cpp,android,apple,harmony]\n";
}

std::vector<std::string> splitComma(std::string_view input) {
    std::vector<std::string> items;
    size_t start = 0;
    while (start <= input.size()) {
        size_t comma = input.find(',', start);
        if (comma == std::string_view::npos) {
            if (start < input.size()) {
                items.emplace_back(input.substr(start));
            }
            break;
        }
        if (comma > start) {
            items.emplace_back(input.substr(start, comma - start));
        }
        start = comma + 1;
    }
    return items;
}

bool readFile(const std::filesystem::path &path, std::string &content) {
    std::ifstream file(path, std::ios::binary);
    if (!file.is_open()) {
        return false;
    }
    std::ostringstream buffer;
    buffer << file.rdbuf();
    content = buffer.str();
    return true;
}

bool writeFileIfChanged(const std::filesystem::path &path, const std::string &content) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    if (ec) {
        return false;
    }

    std::string existing;
    if (readFile(path, existing) && existing == content) {
        return true;
    }

    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        return false;
    }
    out << content;
    return out.good();
}

}  // namespace

int main(int argc, char *argv[]) {
    std::string idlPath;
    std::string outDir;
    std::string targetsArg = "cpp,android,apple,harmony";

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--idl" && i + 1 < argc) {
            idlPath = argv[++i];
        } else if (arg == "--out" && i + 1 < argc) {
            outDir = argv[++i];
        } else if (arg == "--targets" && i + 1 < argc) {
            targetsArg = argv[++i];
        } else if (arg == "-h" || arg == "--help") {
            printUsage();
            return 0;
        } else {
            std::cerr << "Unknown argument: " << arg << "\n";
            printUsage();
            return 1;
        }
    }

    if (idlPath.empty() || outDir.empty()) {
        printUsage();
        return 1;
    }

    std::string source;
    if (!readFile(idlPath, source)) {
        std::cerr << "unicxx-idlgen: failed to read IDL file: " << idlPath << "\n";
        return 1;
    }

    auto parsed = unicxx::idl::parseIdl(source);
    if (!parsed.ok()) {
        std::cerr << "unicxx-idlgen: " << idlPath << ": " << parsed.error << "\n";
        return 1;
    }

    auto targets = splitComma(targetsArg);
    std::vector<unicxx::idl::GeneratedFile> outputs;
    for (const auto &target : targets) {
        std::unique_ptr<unicxx::idl::ICodeGenerator> generator;
        if (target == "cpp") {
            generator = unicxx::idl::createCppGenerator();
        } else if (target == "android") {
            generator = unicxx::idl::createAndroidGenerator();
        } else if (target == "apple") {
            generator = unicxx::idl::createAppleGenerator();
        } else if (target == "harmony") {
            generator = unicxx::idl::createHarmonyGenerator();
        } else {
            std::cerr << "unicxx-idlgen: unknown target '" << target << "'\n";
            return 1;
        }
        auto generated = generator->generate(parsed.module);
        for (auto &file : generated) {
            outputs.push_back(std::move(file));
        }
    }

    for (const auto &file : outputs) {
        auto fullPath = std::filesystem::path(outDir) / file.relativePath;
        if (!writeFileIfChanged(fullPath, file.content)) {
            std::cerr << "unicxx-idlgen: failed to write: " << fullPath.string() << "\n";
            return 1;
        }
    }

    return 0;
}
