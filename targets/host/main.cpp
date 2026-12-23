#include <iostream>

namespace unicxx::registry {
bool RegisterAllCppModules();
}

int main() {
    if (!unicxx::registry::RegisterAllCppModules()) {
        std::cerr << "Failed to register UniCxx modules\n";
        return 1;
    }
    std::cout << "UniCxx host runtime initialized successfully.\n";
    return 0;
}
