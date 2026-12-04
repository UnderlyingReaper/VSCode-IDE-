#include <iostream>
#include <filesystem>

// ============================================================================
// CodeForge Backend Entry Point (Phase 0 Starter Skeleton)
// ============================================================================
// Notice: This starter compiles right now using ONLY the C++17 Standard Library
// so you can test CMake immediately!
//
// In Phase 1, we will drop `httplib.h` and `json.hpp` into `backend/third_party/`
// and wire up:
//   1. Binary Storage Manager (`CFRG` 12-byte header + `.bin` files) [Person B]
//   2. Thread-Safe Circular Request Queue + Single Worker Thread     [Person A]
//   3. `cpp-httplib` HTTP Server Routes                              [Person A & B]
// ============================================================================

int main() {
    std::filesystem::create_directories("data");
    std::filesystem::create_directories("workspace_files");

    std::cout << "====================================================\n";
    std::cout << "  CodeForge C++17 Backend — Build Verified!         \n";
    std::cout << "  Data dir:      ./data                             \n";
    std::cout << "  Workspace dir: ./workspace_files                  \n";
    std::cout << "====================================================\n";
    return 0;
}
