# Third-Party Single-Header Libraries (`backend/third_party/`)

CodeForge uses **two single-header libraries** so you never have to fight package managers (`vcpkg`, `conan`, etc.) on Windows or Linux!

## Files to Place Here in Phase 0 / Phase 1

1. **`httplib.h`** — from [`yhirose/cpp-httplib`](https://github.com/yhirose/cpp-httplib)
   - Raw file: `https://raw.githubusercontent.com/yhirose/cpp-httplib/master/httplib.h`
   - Purpose: Gives C++17 an HTTP web server (`httplib::Server`) and HTTP client (`httplib::Client`).

2. **`json.hpp`** — from [`nlohmann/json`](https://github.com/nlohmann/json)
   - Raw file: `https://raw.githubusercontent.com/nlohmann/json/develop/single_include/nlohmann/json.hpp`
   - Purpose: Parses incoming HTTP JSON bodies and builds HTTP JSON responses (**transport only — never write JSON to disk!**).
