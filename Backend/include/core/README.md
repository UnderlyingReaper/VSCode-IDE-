# Person A Subsystems (`core/`, `editor/`, `compiler/`)

Owned by **Person A (Abdullah Saeed — BSCS25067)**.
Uses C++17 STL containers directly (no custom `dsa/` scratch implementations required):

- **`core/`**:
  - `request_queue.hpp`: Thread-safe **Circular Queue** (`std::vector<RequestJob>` ring buffer or `std::deque` + `std::mutex` + `std::condition_variable`) holding HTTP payloads + `std::promise<std::string>`.
  - `worker_engine.hpp`: Single worker thread loop executing all jobs sequentially without data races.
  - `http_routes.hpp`: `cpp-httplib` route definitions pushing jobs to the Circular Queue.
- **`editor/`**:
  - `editor_buffer.hpp`: **2D Dynamic Array** (`std::vector<std::string>` where `lines[row][col]` gives $O(1)$ coordinate access) + **Per-User Undo Stack** (`std::unordered_map<std::string, std::stack<EditDelta>>`).
  - `directory_tree.hpp`: **N-ary Directory Tree** (`std::vector<TreeNode>`) rebuilt from `files.bin` supporting **Pre-order** (UI folder tree JSON) and **Post-order** (total folder byte size & line count rollups).
  - `intellisense_bst.hpp`: **BST** (`std::set<std::string>` / `std::map<std::string, SymbolMeta>`) supporting $O(\log n + k)$ prefix autocomplete via `lower_bound(prefix)`.
  - `dependency_graph.hpp`: `#include "..."` Adjacency List (`std::unordered_map<std::string, std::vector<std::string>>`) supporting **BFS** (`std::queue` blast-radius recompilation list) and **DFS** (`std::stack` circular `#include` cycle detector & safe-delete guard).
- **`compiler/`**:
  - `gpp_runner.hpp`: Writes active buffer to temp workspace, invokes `timeout 2s g++` via `popen()`, captures `stderr`, parses `line:col` errors, and extracts optional execution/call frames.
