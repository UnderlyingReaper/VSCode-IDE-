cmake_minimum_required(VERSION 3.16)

# ============================================================================
# CodeForge C++17 Backend — Beginner-Friendly CMakeLists.txt
# ============================================================================
# Think of this file as a cross-platform replacement for Visual Studio's
# .vcxproj file. It works identically on Windows and on your Linux Azure VM!
#
# HOW TO BUILD (run inside backend/):
#   1. cmake -B build          (Generates build files inside ./build)
#   2. cmake --build build     (Compiles your C++ code into an executable)
# ============================================================================

project(CodeForgeBackend VERSION 1.0 LANGUAGES CXX)

# Enforce C++17 (gives us std::filesystem, structured bindings, etc.)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Required for std::thread, std::mutex, std::condition_variable, and cpp-httplib
find_package(Threads REQUIRED)

# Collect our executable's .cpp source files
# (As Person A and Person B add new .cpp files under src/, list them here!)
add_executable(codeforge_server
    src/main.cpp
)

# Tell the compiler where to look for #include "..." header files
target_include_directories(codeforge_server PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/include/third_party
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party
)

# Link OS threading library (and Winsock2 automatically if compiling on Windows)
target_link_libraries(codeforge_server PRIVATE Threads::Threads)

if(WIN32)
    # On Windows, cpp-httplib uses Winsock2 (ws2_32) and crypt32
    target_link_libraries(codeforge_server PRIVATE ws2_32 crypt32)
    target_compile_definitions(codeforge_server PRIVATE _WIN32_WINNT=0x0A00 WIN32_LEAN_AND_MEAN NOMINMAX)
endif()

add_executable(test_phase1_storage_auth
    tests/test_phase1_storage_auth.cpp
)

target_include_directories(test_phase1_storage_auth PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/include/third_party
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party
)

target_link_libraries(test_phase1_storage_auth PRIVATE Threads::Threads)

if(WIN32)
    target_link_libraries(test_phase1_storage_auth PRIVATE ws2_32 crypt32)
    target_compile_definitions(test_phase1_storage_auth PRIVATE _WIN32_WINNT=0x0A00 WIN32_LEAN_AND_MEAN NOMINMAX)
endif()

add_executable(test_phase2_proctoring_audit
    tests/test_phase2_proctoring_audit.cpp
)

target_include_directories(test_phase2_proctoring_audit PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/include/third_party
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party
)

target_link_libraries(test_phase2_proctoring_audit PRIVATE Threads::Threads)

if(WIN32)
    target_link_libraries(test_phase2_proctoring_audit PRIVATE ws2_32 crypt32)
    target_compile_definitions(test_phase2_proctoring_audit PRIVATE _WIN32_WINNT=0x0A00 WIN32_LEAN_AND_MEAN NOMINMAX)
endif()

add_executable(test_phase3_4_person_b
    tests/test_phase3_4_person_b.cpp
)

target_include_directories(test_phase3_4_person_b PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/include/third_party
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party
)

target_link_libraries(test_phase3_4_person_b PRIVATE Threads::Threads)

if(WIN32)
    target_link_libraries(test_phase3_4_person_b PRIVATE ws2_32 crypt32)
    target_compile_definitions(test_phase3_4_person_b PRIVATE _WIN32_WINNT=0x0A00 WIN32_LEAN_AND_MEAN NOMINMAX)
endif()

add_executable(test_phase3_person_a
    tests/test_phase3_person_a.cpp
)

target_include_directories(test_phase3_person_a PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/include/third_party
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party
)

target_link_libraries(test_phase3_person_a PRIVATE Threads::Threads)

if(WIN32)
    target_link_libraries(test_phase3_person_a PRIVATE ws2_32 crypt32)
    target_compile_definitions(test_phase3_person_a PRIVATE _WIN32_WINNT=0x0A00 WIN32_LEAN_AND_MEAN NOMINMAX)
endif()
