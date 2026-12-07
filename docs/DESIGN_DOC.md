# CodeForge — System Architecture & Technical Design Document

> **Course:** Data Structures & Algorithms (Option B) — Group #3 Final Project  
> **Person A (Core Engine, Editor & Compiler):** Abdullah Saeed (`BSCS25067`)  
> **Person B (Storage, Proctoring, Issues & History):** Aashir Khan (`BSCS25079`)  
> **Target Architecture:** Tier 1 Web IDE (`React` + `Tailwind` + `Monaco`) + Tier 2 C++17 Single-Worker Backend (`cpp-httplib` + `g++` Sandbox + `"CFRG"` Raw Binary Storage)  
> **Companion Docs:** [PRD](./PRD.md) · [API Contract](./API_CONTRACT.md) · [Security & Access](./SECURITY_AND_ACCESS.md) · [Frontend Spec](./FRONTEND_SPEC.md) · [Checklist](./checklist.md)

---

## 1. Instructor Rule Updates & Core Architectural Constraints

Your Course Instructor approved two major simplifications compared to the original raw proposal, alongside one strict persistence constraint:

1. **C++17 STL Library is Allowed (`dsa/` Folder Removed):**
   - You do **not** need to hand-roll raw pointer containers from scratch in a `dsa/` directory. You can use standard C++17 STL containers (`std::vector`, `std::stack`, `std::deque`/`std::queue`, `std::priority_queue`, `std::list`, `std::map`/`std::set`, `std::unordered_map`, `std::bitset`, `std::stable_sort`) directly inside clean domain subsystems.
   - **Important Distinction for Viva:** *CodeForge's own backend server* uses the C++17 STL freely. Meanwhile, *CodeForge's Bloom Filter Linter* inspects **student exam code** submitted inside the browser IDE and blocks banned tokens (like `std::stack` or `<sys/socket.h>`) when `strict_dsa_linter_enabled` is turned on by the TA.
2. **12–13 Data Structures Required (Out of 15):**
   - Instead of building all 15 structures under crunch, we classify **12 Core Required Structures** (all clean and fast to build with STL), **1 Easy Buffer Structure (#13 Ordered Leaderboard via `std::set`)** for extra Viva safety margin, and **2 Low-Priority Optional Structures (#14 Skip List & #15 Huffman Coding)** that you only touch if Phases 1–6 finish early.
3. **Strict Raw Binary Persistence Rule:**
   - JSON (`nlohmann/json`) is **ONLY allowed over HTTP** between React and C++. **Never save `.json`, `.csv`, or `.txt` databases on disk** (except actual `.cpp`/`.h` source files in `Backend/workspace_files/` compiled by `g++`). All metadata and application state must rebuild on startup from `"CFRG"` raw binary files inside `Backend/data/`.

### Two-Tier System Architecture

```mermaid
flowchart TB
    subgraph Tier1["Tier 1: Web IDE Frontend (Nginx / Vite React + Tailwind + Monaco)"]
        UI_S["Student IDE Workbench\n(1s Poll / Monaco / Kiosk Guard)"]
        UI_TA["TA Control Center\n(Config / Roster / Max-Heap Alerts / Audit)"]
    end

    subgraph Tier2["Tier 2: Linux Backend Server (Backend/ — C++17 CMake)"]
        HTTP["cpp-httplib Listener Threads\n(HTTP + CORS + JSON Parse)"]
        Q["RequestQueue (std::mutex + std::condition_variable)"]
        W["Single WorkerEngine Thread\n(100% Lock-Free State & File I/O)"]
        subgraph Subsystems["Domain Subsystems"]
            PA["Person A: editor/ & compiler/\n(2D Buffer, Undo Stack, N-ary Tree,\nBST, BFS/DFS, g++ Sandbox)"]
            PB["Person B: storage/, proctoring/ & issues/\n(CFRG Binary I/O, Session Hash Table,\nAudit std::list, Bloom Filter,\nMax-Heap, Merge Sort, Scoreboard)"]
        end
        DISK[("Backend/data/*.bin (CFRG)\nBackend/workspace_files/*.cpp,.h")]
    end

    UI_S -->|"HTTP/JSON (Authorization Bearer)"| HTTP
    UI_TA -->|"HTTP/JSON (Authorization Bearer)"| HTTP
    HTTP -->|"Push RequestJob + std::promise"| Q
    Q -->|"Pop 1 job sequentially"| W
    W --> PA
    W --> PB
    PA <--> DISK
    PB <--> DISK
    PB -.->|"Optional HTTPS Mirror"| GH["GitHub Issues REST API"]
```

---

## 2. Core Concurrency Design: Single-Worker Serialization

Why do multi-threaded C++ backend servers commonly crash with segfaults? Because `cpp-httplib` spawns a pool of threads for incoming HTTP requests — if two students edit the same `std::vector` or `std::unordered_map` at the exact same microsecond, heap memory corrupts.

**CodeForge eliminates data races across every domain structure with one pattern:**

```mermaid
flowchart LR
    U1["Student 1 Browser\n(1s Poll / Edit)"] -->|HTTP JSON| H["cpp-httplib Listener Threads"]
    U2["Student 2 Browser\n(Compile / Undo)"] -->|HTTP JSON| H
    TA["TA Dashboard\n(Approve / Unlock)"] -->|HTTP JSON| H
    H -->|"Push RequestJob +\nstd::promise<string>"| CQ["Thread-Safe RequestQueue\n(ONLY place with std::mutex)"]
    CQ -->|"Pop 1 job at a time"| W["Single Worker Thread\n(100% Lock-Free Execution!)"]
    W --> E["Editor 2D Buffer, BST,\nN-ary Tree, BFS/DFS, g++"]
    W --> P["Auth Hash Table, Audit List,\nBloom Filter, Max-Heap, .bin Files"]
    W -->|"promise.set_value(json)"| H
```

- **Only `RequestQueue` uses `std::mutex` and `std::condition_variable`.**
- Every other data structure (all 12–13 of them) and every `.bin` file seek runs inside **one single `WorkerEngine` thread**, guaranteeing **zero race conditions** and **zero deadlocks**.
- **Per-Account Rate Limiter:** To stop a student or script from flooding the queue with rapid edits or `g++` compiles, mutating/compute actions are capped at `max_edits_per_window` (`X`, default `60`) per `rate_limit_window_sec` (`Y`, default `60s`), returning `HTTP 429 Too Many Requests`. Read/cursor polling endpoints (`GET /api/auth/me`, `GET /api/editor/state`, `POST /api/cursor`, `GET /api/files/tree`, `GET /api/autocomplete`, `GET /api/issues`, `GET /api/leaderboard`) are **exempt** so `1s` polling never triggers false-positive lockouts.

### Audit of Existing Phase 1 Code (`Backend/include/core/` & `Backend/src/main.cpp`)

The following Phase 1 foundation is already implemented in the repository:
- **Namespace Convention:** Core headers use `namespace include::core`. New subsystems should follow matching sibling namespaces (`include::storage`, `include::proctoring`, `include::editor`, `include::compiler`, `include::issues`).
- [`Backend/include/core/request_queue.hpp`](../Backend/include/core/request_queue.hpp): Implements `RequestJob` and thread-safe `RequestQueue` using `std::queue<std::shared_ptr<RequestJob>>`, `std::mutex`, `std::condition_variable` (`push`, blocking `pop`, `shutdown`).
- [`Backend/include/core/worker_engine.hpp`](../Backend/include/core/worker_engine.hpp): Spawns one `std::thread` running `runLoop()`, routes `job->action` via `_handlers`, and returns `404`/`500` JSON errors.
- [`Backend/include/core/http_routes.hpp`](../Backend/include/core/http_routes.hpp) & [`Backend/src/main.cpp`](../Backend/src/main.cpp): Configures CORS headers, `OPTIONS .* -> 204 No Content`, and wires `GET /api/ping` -> `"PING"` -> `200 OK {"status":"alive"}`.

#### Required Phase 1/2 Extensions & Hardening (Tracked in [checklist.md](./checklist.md))
1. **Extend `RequestJob` (`request_queue.hpp` & `dispatchToWorker` in `http_routes.hpp`):**
   Currently `RequestJob` only carries `action`, `payload`, `params`, `httpStatus`, and `responseBox`. Phase 1/2 auth, proctoring, and parameterized routes require adding:
   - `std::string httpMethod` (e.g., `"GET"`, `"POST"`, `"PUT"`, `"DELETE"`)
   - `std::string clientIp` (captured from `req.remote_addr`, optionally honoring `X-Forwarded-For` only when received from trusted Tier 1 proxy IP)
   - `std::string authToken` (extracted from `Authorization: Bearer <token>` or `X-Session-Token`)
   - `std::unordered_map<std::string, std::string> pathParams` (for `:id` path captures from `req.matches`, e.g. `/api/files/(\d+)`)
   - `bool responded = false` (prevents duplicate `responseBox.set_value(...)` calls)
2. **Harden `WorkerEngine::runLoop()` (`worker_engine.hpp`):**
   - Introduce a safe `reply(job, status, jsonObj)` helper that checks `if (!job->responded)` before setting `job->httpStatus`, `job->responseBox.set_value(...)`, and `job->responded = true`.
   - In `catch (const std::exception& e)` and `catch (...)`, only call `job->responseBox.set_value(...)` when `!job->responded` — otherwise calling `set_value()` twice throws `std::future_error` and aborts the single worker thread!
3. **Bound Queue & HTTP Payload Size:**
   - Set `server.set_payload_max_length(1024 * 1024)` (1 MB) in `setupRoutes` and optionally cap `RequestQueue` depth (e.g., `512` jobs -> `503 Server Busy`) to prevent unbounded memory growth under bursty traffic.
4. **Add `AuditRecord` to [`Backend/include/common/binary_records.hpp`](../Backend/include/common/binary_records.hpp):**
   - `CFRGHeader`, `ConfigRecord`, `UserRecord`, `FileRecord`, `IssueRecord`, and `BlacklistRecord` are defined; `AuditRecord` must be added for `audit.bin` (exact 390-byte packed definition in Section 4).

### Worker Middleware / Request Execution Pipeline

Before executing any domain handler, the single worker thread runs a uniform guard chain:

```text
RequestJob
  ├── 1. Public Route? (/api/ping, /api/auth/login, /api/auth/register)
  │        └── Apply auth rate limit (login/register) -> Execute Handler
  ├── 2. Authenticate Token (SessionManager::authenticate(job->authToken))
  │        └── Missing/invalid -> 401 UNAUTHORIZED
  ├── 3. Admin Route? (/admin/*)
  │        └── Require user.role == ROLE_ADMIN -> else 403 FORBIDDEN_ROLE
  ├── 4. Student Policy Guards (for ROLE_STUDENT)
  │        ├── /api/auth/me & /api/violation & /api/auth/logout -> Allow regardless of PENDING/LOCKED_OUT
  │        ├── Approval & Lock Check:
  │        │     ├── STATUS_LOCKED_OUT / is_screen_locked -> 403 LOCKED_OUT
  │        │     └── STATUS_PENDING_APPROVAL -> 403 PENDING_APPROVAL
  │        ├── Subnet & IP Binding Check (if enforce_subnet_network_lock):
  │        │     └── Client IP != bound_ip OR outside prefix -> trigger violation & 403 SUBNET_BLOCKED
  │        └── Mutating Action Check:
  │              ├── workspace_lock_readonly == true -> 403 WORKSPACE_READONLY
  │              └── Rate limiter exceeded (X actions in Ys) -> 429 RATE_LIMITED
  └── 5. Execute Domain Handler -> replyJson(...)
```

---

## 3. Data Structures Priority Matrix & Subsystem Detailed Designs

### Complete Priority Matrix (12 Core + 1 Buffer + 2 Optional)

| # | PDF Structure | Priority Tier | Owner | C++17 STL / Implementation | Target Header | Complexity | CodeForge Feature & Viva Justification |
| :-: | :--- | :--- | :-: | :--- | :--- | :--- | :--- |
| **1** | **2D Dynamic Array** | **CORE (1/12)** | **Person A** | `std::vector<std::string>` (`lines[row][col]`) | `editor/editor_buffer.hpp` | $O(1)$ line/col read | **2D Editor Line/Col Buffer:** Direct coordinate access for line edits, cursor bounds checks, and `g++` error line highlighting. |
| **2** | **Stack** | **CORE (2/12)** | **Person A** | `std::stack<EditDelta>` & `std::stack<CallFrame>` | `editor/editor_buffer.hpp` & `compiler/gpp_runner.hpp` | $O(1)$ push/pop | **Per-User Undo & Call Stack:** `POST /api/undo` pops only *that* user's latest edit in LIFO order without erasing teammates' work; compiler trace populates active call frames. |
| **3** | **Circular / Thread-Safe Queue** | **CORE (3/12)** | **Person A** | `std::queue<std::shared_ptr<RequestJob>>` + `std::mutex` + `std::condition_variable` *(or bounded ring buffer)* | `core/request_queue.hpp` *(Implemented)* | $O(1)$ enqueue/dequeue | **Request Serialization Queue:** Buffers concurrent HTTP edit/compile/proctor jobs from 30+ users safely for the single worker thread. |
| **4** | **Tree Traversal (Pre & Post)** | **CORE (4/12)** | **Person A** | N-ary `FolderNode` with `std::vector<std::unique_ptr<FolderNode>> children` | `editor/directory_tree.hpp` | $O(N)$ tree nodes | **Workspace Directory Explorer:** Rebuilt from `files.bin`. **Pre-order** builds nested UI JSON; **Post-order** rolls up child byte sizes & line counts into parent folders. |
| **5** | **BST** | **CORE (5/12)** | **Person A** | `std::set<std::string>` / `std::map<std::string, SymbolMeta>` | `editor/intellisense_bst.hpp` | $O(\log n + k)$ | **Live C++ IntelliSense:** Ordered BST `lower_bound(prefix)` delivers alphabetical prefix autocomplete — impossible with an unordered hash table. |
| **6** | **BFS** | **CORE (6/12)** | **Person A** | `std::unordered_map<std::string, std::vector<std::string>>` + `std::queue<std::string>` | `editor/dependency_graph.hpp` | $O(V + E)$ | **Header `#include` Blast-Radius:** Level-order BFS from a modified `.h` file finds all dependent `.cpp` files within $N$ hops requiring recompilation. |
| **7** | **DFS** | **CORE (7/12)** | **Person A** | Adjacency list + `std::stack` / 3-color cycle check | `editor/dependency_graph.hpp` | $O(V + E)$ | **Circular `#include` & Safe-Delete Guard:** Catches `#include` cycles before `g++` runs and blocks deleting a header still included by active `.cpp` files. |
| **8** | **Hash Table** | **CORE (8/12)** | **Person B** | `std::unordered_map` (sessions, username index, cursors, rate windows, watch vars) | `proctoring/session_manager.hpp` & `compiler/gpp_runner.hpp` | $O(1)$ avg | **Auth, Lock State, Cursors, Rate Limiter & Watch Window:** Constant-time token validation, `PENDING`/`APPROVED`/`LOCKED_OUT` guards, live cursors, and variable watch state. |
| **9** | **Doubly Linked List** | **CORE (9/12)** | **Person B** | `std::list<AuditNode>` | `proctoring/audit_chain.hpp` | $O(1)$ tail append / $O(N)$ verify | **Tamper-Evident Audit Chain:** Bidirectional chain of `Approved`, `Tab-Switched`, `Locked`, `Unlocked`, `Commit` events with rolling hash verified via `GET /admin/audit/verify`. |
| **10** | **Max-Heap** | **CORE (10/12)** | **Person B** | `std::priority_queue<IssueRecord, std::vector<IssueRecord>, SeverityCmp>` | `issues/issue_triage.hpp` | $O(\log n)$ push / $O(1)$ peek | **Issues & TA Alert Triage:** Ranks bug tickets and exam violation alerts (`1–100`) so `severity: 95` lockouts bubble immediately to the top. |
| **11** | **Merge Sort** | **CORE (11/12)** | **Person B** | `mergeSort()` template / `std::stable_sort` | `issues/roster_sorter.hpp` | $O(n \log n)$ worst-case | **Roster & Explorer Sorter:** Stable worst-case $O(n \log n)$ sorting of students (`violations`, `passed_tests`, `lines_committed`, `username`) and workspace files. |
| **12** | **Bloom Filter** | **CORE (12/12)** | **Person B** | `std::bitset<8192>` + 3 hash seeds + `std::unordered_set<std::string>` confirm | `proctoring/linter_guard.hpp` | $O(1)$ per token | **Banned STL & Network Call Guard:** Probabilistic pre-screen against `blacklist.bin` (`std::stack`, `<sys/socket.h>`, `system(`) with zero false negatives and exact-set false-positive elimination. |
| **13** | **Ordered Tree Leaderboard** | **BUFFER (#13 — Recommended)** | **Person B** | `std::set<LeaderboardEntry>` | `issues/leaderboard.hpp` | $O(\log n)$ insert/erase | **Live Lab Scoreboard:** Self-balancing Red-Black tree ranking students dynamically by `passed_tests DESC`, `lines_committed DESC`, `username ASC`. |
| **14** | **Skip List** | **OPTIONAL (Low Priority)** | *Stretch* | Multi-level probabilistic node list (`edits.log` + `edits.idx`) | `Phase 7` | $O(\log n)$ floor query | **Time-Travel Playback Slider:** Only attempt if Phases 1–6 pass 100%. |
| **15** | **Huffman Coding** | **OPTIONAL (Low Priority)** | *Stretch* | Frequency tree + bit-packed `snapshots.huff` | `Phase 7` | $O(k \log k)$ tree build | **Submission Snapshot Compression:** Only attempt if Phases 1–6 pass 100%. |

---

### Person A Subsystem Designs (`Backend/include/`)

#### A1. `editor/editor_buffer.hpp` — 2D Buffer & Per-User Undo Stack (`include::editor`)
- **Structures Powered:** #1 2D Dynamic Array (`std::vector<std::string>`) + #2 Stack (`std::unordered_map<std::string, std::stack<EditDelta>>`).
- **Core Data Model:**
  - `FileBuffer`: `{ uint32_t file_id; uint64_t version; std::vector<std::string> lines; std::string disk_rel_path; }`
  - `EditDelta`: `{ uint32_t file_id; std::vector<std::string> previous_lines; std::string summary; uint64_t timestamp; }`
    *(Storing exact pre-edit line snapshots or line-range inverse diffs bounded to e.g. last 50 edits per user guarantees clean $O(1)$ LIFO stack pop without corrupting multi-line edits.)*
- **Key Operations:**
  - `loadFileFromDisk(file_id, disk_rel_path)`: Reads `.cpp`/`.h` into `lines` (`std::vector<std::string>`). Ensures empty files have at least `[""]`.
  - `applyEdit(file_id, username, op, row, col, lines_payload)`: Validates `op` (`REPLACE_FILE_LINES`, `SET_LINE`, `INSERT_LINE`, `DELETE_LINE`), pushes previous state onto `userUndoStacks[username][file_id]` (or per-user stack checking top `file_id`), updates `lines`, increments `version`, flushes file to `Backend/workspace_files/<rel_path>`, and triggers `files.bin` `size_bytes`/`line_count` update + BST symbol re-index + DependencyGraph rescan.
  - `undoLastEdit(file_id, username)`: Pops top `EditDelta` belonging to `username` on `file_id` in $O(1)$, restores lines, increments `version`, flushes to disk, and updates `files.bin`. Returns `404`/`400` if user stack for that file is empty.

#### A2. `editor/directory_tree.hpp` — N-ary Directory Tree (`include::editor`)
- **Structure Powered:** #4 N-ary Tree (`FolderNode` + explicit Pre-order & Post-order traversals).
- **Core Data Model:**
  - `FolderNode`: `{ FileRecord meta; uint64_t rolled_bytes; uint64_t rolled_lines; std::vector<std::unique_ptr<FolderNode>> children; }`
- **Key Operations:**
  - `rebuildFromRecords(const std::vector<FileRecord>& records)`: Filters out `is_deleted == 1`, indexes nodes by `file_id`, attaches each child to `parent_id`, seeds default root (`file_id = 0`, `parent_id = -1`, `is_folder = 1`, `name = "workspace"`) and `hello.cpp` (`file_id = 1`, `parent_id = 0`) if `files.bin` is empty.
  - `postOrderComputeTotals(FolderNode* node)`: Visits all children first (Post-order), sums `child->rolled_bytes` and `child->rolled_lines` into parent folders.
  - `preOrderToJson(const FolderNode* node)`: Emits current node first then recurses into children (Pre-order), optionally applying `RosterSorter` comparator on sibling slices.
  - `createEntry(...)` & `markDeleted(file_id)`: Validates relative path safety (strict allowlist + canonical check inside `Backend/workspace_files/`), creates physical file/dir, updates `files.bin` via `BinaryManager`, and refreshes tree totals.

#### A3. `editor/intellisense_bst.hpp` — BST Prefix Autocomplete (`include::editor`)
- **Structure Powered:** #5 Binary Search Tree (`std::set<std::string>`).
- **Key Operations:**
  - `seedCppKeywords()`: Loads C++17 keywords (`int`, `const`, `class`, `struct`, `template`, `return`, `while`, `for`, `namespace`, etc.) and common STL identifiers (`std::cout`, `std::cin`, `std::endl`, `std::string`, `std::vector`, `std::map`, `std::set`, `std::unordered_map`, `std::sort`, `std::stack`, `std::queue`, etc.).
  - `reindexWorkspaceSymbols(const std::vector<FileBuffer>& buffers)`: Regex/token scan extracting declared function names, structs, and variables from active workspace buffers into a separate workspace symbol set merged with base keywords.
  - `autocomplete(const std::string& prefix, size_t limit = 15)`: Runs `auto it = symbols.lower_bound(prefix);` and iterates while `it != symbols.end() && it->rfind(prefix, 0) == 0 && results.size() < limit`, achieving **$O(\log n + k)$**.

#### A4. `editor/dependency_graph.hpp` — `#include` BFS & DFS Graphs (`include::editor`)
- **Structures Powered:** #6 BFS (`std::queue`) + #7 DFS (`std::stack` / 3-color cycle check).
- **Graphs Maintained:**
  - `includesAdj`: `file_name -> list of included headers` (directed edge `A -> B` means `A` contains `#include "B"`).
  - `reverseAdj`: `header_name -> list of files including it` (for blast-radius and safe-delete).
- **Key Operations:**
  - `rebuildFromBuffers(...)`: Scans `#include "..."` lines across all non-deleted files.
  - `detectCycleDFS(std::vector<std::string>& cyclePath)`: Classic 3-color DFS (`0 = UNVISITED`, `1 = VISITING`, `2 = VISITED`) over `includesAdj` in $O(V + E)$. If a `VISITING` back-edge is encountered, reconstructs `cyclePath` (e.g., `["a.h", "b.h", "a.h"]`) and blocks `g++`.
  - `findDeleteBlockers(const std::string& targetName)`: Queries `reverseAdj[targetName]` (or DFS reachability) so `DELETE /api/files/:id` returns `409 Conflict` naming every file that `#include`s the target.
  - `computeBlastRadiusBFS(const std::string& startFile, int maxHops)`: Uses `std::queue<std::pair<std::string, int>>` and `std::unordered_set<std::string> visited` over `reverseAdj` in $O(V + E)$ up to `maxHops`, returning all impacted dependent files excluding the start file itself.

#### A5. `compiler/gpp_runner.hpp` — Sandboxed `g++` Compiler & Trace Runner (`include::compiler`)
- **Execution Pipeline:**
  1. Run `DependencyGraph::detectCycleDFS`. If cycle detected -> return `{ circular_include: true, cycle_path }`.
  2. Run `LinterGuard::scanSourceCode` across target `.cpp` and locally included headers -> if blocked, return `{ linter_blocked: true, linter_violations }`.
  3. Create an isolated per-compile temp directory under `/tmp/codeforge_run_<id>/`, materialize all non-deleted workspace `.cpp`/`.h` files cleanly (rejecting any unsafe filenames).
  4. **Safe Process Execution (No Shell Interpolation!):** Execute compilation via POSIX `fork` + `execvp` (or `timeout 2s` wrapping fixed arguments `g++ -std=c++17 -O0 -Wall <target_rel_path> -o a.out`) with `stdout`/`stderr` redirected to pipes/temp files capped at 64 KB. Never concatenate raw user strings or `stdin_input` into a shell string!
  5. Parse `g++` `stderr` lines matching `^([^:]+):(\d+):(\d+):\s*(error|fatal error|warning):\s*(.+)$` into structured `{ line, col, severity, message }` entries.
  6. If compile succeeds, run compiled `./a.out` inside the temp dir with `timeout 2s` + `RLIMIT_AS` (`256 MB`) / `RLIMIT_CPU` (`2s`) / `RLIMIT_FSIZE` (`1 MB`) / `RLIMIT_NPROC` (`32`), feeding `stdin_input` via a temporary file descriptor and capping output at 64 KB. Detect exit code `124` / `SIGXCPU` as `timed_out: true`.
  7. Populate lightweight `call_stack` (`std::stack<CallFrame>`) and `watch_vars` (`std::unordered_map<std::string, std::string>`) from compile/execution metadata (or optional debug trace hook if instrumented).
  8. Remove temp directory completely before returning JSON.

---

### Person B Subsystem Designs (`Backend/include/`)

#### B1. `storage/binary_manager.hpp` — `"CFRG"` Binary Persistence Engine (`include::storage`)
- **Core Helper Functions (`namespace include::storage`):**
  - `copyFixedString(char* dest, size_t destSize, const std::string& src)`: Copies up to `destSize - 1` chars and guarantees null-termination `dest[destSize - 1] = '\0'`.
  - `initOrLoadHeader(const std::string& path)`: Creates parent dirs (`Backend/data/`), writes `CFRGHeader{{'C','F','R','G'}, 1, 0}` if file does not exist; otherwise reads byte `0..11` and verifies `memcmp(hdr.magic, "CFRG", 4) == 0`.
  - `readAllRecords<T>(const std::string& path)`: Reads `header.record_count` records sequentially into `std::vector<T>`.
  - `readRecordAt<T>(const std::string& path, uint32_t index)`: Seeks directly to `sizeof(CFRGHeader) + static_cast<std::streamoff>(index) * sizeof(T)` in **$O(1)$**.
  - `updateRecordAt<T>(const std::string& path, uint32_t index, const T& rec)`: Opens with `std::ios::binary | std::ios::in | std::ios::out` (NEVER `ios::out` alone!), verifies `index < header.record_count`, seeks to `12 + index * sizeof(T)`, writes `sizeof(T)` bytes, flushes.
  - `appendRecord<T>(const std::string& path, const T& rec)`: Opens with `std::ios::binary | std::ios::in | std::ios::out`, reads `CFRGHeader`, seeks to `12 + header.record_count * sizeof(T)`, writes `rec`, increments `header.record_count`, seeks to byte `0` (or `8`), writes updated header, flushes.

#### B2. `proctoring/config_manager.hpp` — Live 8-Setting Config (`config.bin`, `include::proctoring`)
- Loads `ConfigRecord` from `Backend/data/config.bin` on startup; seeds default `ConfigRecord` (see PRD `FR-CFG-01` defaults) if `record_count == 0`.
- `toPublicJson()` serializes all settings **except** raw `github_pat`; instead returns `"has_github_pat": (strlen(cfg.github_pat) > 0)`.
- `applyUpdate(const json& body)` validates numeric ranges (`max_edits_per_window >= 1`, `rate_limit_window_sec >= 1`), updates fields (only overwriting `github_pat` when a non-empty string key is supplied or explicit clear requested), persists via `updateRecordAt<ConfigRecord>(path, 0, cfg)`, and returns updated config.

#### B3. `proctoring/session_manager.hpp` — Auth, Lockout, Cursors & Rate Limiter (`include::proctoring`)
- **Structure Powered:** #8 Hash Table (`std::unordered_map`).
- **In-Memory Maps:**
  - `std::vector<UserRecord> users_` (indexed by `user_id` for $O(1)$ RAM + $O(1)$ disk offset `12 + user_id * sizeof(UserRecord)`).
  - `std::unordered_map<std::string, uint32_t> usernameToId_` ($O(1)$ login/register lookup).
  - `std::unordered_map<std::string, ActiveSession> sessionsByToken_` ($O(1)$ bearer token auth).
  - `std::unordered_map<uint32_t, std::string> activeTokenByUserId_` (single-session tracking / quick invalidation).
  - `std::unordered_map<uint32_t, CursorState> cursorsByUserId_` (`{ file_id, username, row, col, updated_at }`).
  - `std::unordered_map<uint32_t, RateWindow> rateWindowsByUserId_` (`{ window_start_epoch, action_count }`).
- **Startup Behavior:** Reads `users.bin` into `users_`, populates `usernameToId_`. If empty, seeds TA/Admin account `admin` (`ROLE_ADMIN`, `STATUS_APPROVED`, password from `CODEFORGE_ADMIN_PASSWORD` env var or default `"admin123"` stored as salted SHA-256/HMAC hex in `password_hash[65]`).
- **Critical Security Rules:**
  - Public `registerUser()` unconditionally sets `role = ROLE_STUDENT`.
  - Session tokens generated using `/dev/urandom` / `std::random_device` 32 random bytes -> `"tok_" + 64 hex chars`.
  - Subnet matching normalizes `::ffff:x.x.x.x` to `x.x.x.x` before prefix match against `cfg.allowed_subnet_prefix`.
  - `recordViolation(user_id, reason, file_id)` updates `approval_status = STATUS_LOCKED_OUT`, `is_screen_locked = 1`, `violation_count++`, writes `updateRecordAt<UserRecord>(..., user_id, rec)` in $O(1)$, appends `AuditChain`, and pushes `severity = 95` proctor alert into `IssueTriage`.

#### B4. `proctoring/audit_chain.hpp` — Tamper-Evident Audit Chain (`audit.bin`, `include::proctoring`)
- **Structure Powered:** #9 Doubly Linked List (`std::list<AuditRecord>`).
- **Hash Chaining:**
  - Genesis `prev_hash`: 64 `'0'` chars (`"0000...0000"`).
  - `curr_hash = sha256Hex(prev_hash + "|" + std::to_string(event_id) + "|" + std::to_string(ts) + "|" + actor + "|" + event_type + "|" + details)`.
  - Appends node to `chain_.push_back(rec)` in **$O(1)$** and persists via `appendRecord<AuditRecord>("Backend/data/audit.bin", rec)`.
- **Verification (`verifyIntegrity()`):**
  - Walks `chain_` from `begin()` to `end()`: checks node `0` `prev_hash == genesis`, every node `i > 0` `prev_hash == chain[i-1].curr_hash`, and recomputes `sha256Hex(...) == node.curr_hash`. Any disk byte tampering immediately causes verification failure with the exact `tampered_event_id`.

#### B5. `proctoring/linter_guard.hpp` — Bloom Filter Banned-Token Guard (`blacklist.bin`, `include::proctoring`)
- **Structure Powered:** #12 Bloom Filter (`std::bitset<8192>` + 3 hash seeds + `std::unordered_set<std::string>` exact confirmation).
- **Default Seeded Blacklist (`blacklist.bin`):**
  `std::stack`, `std::priority_queue`, `<stack>`, `<queue>`, `<sys/socket.h>`, `<netinet/in.h>`, `system(`, `popen(`, `fork(`.
- **Algorithm:**
  - Each active token `t` computes 3 independent 32-bit FNV-1a / Murmur-style seeded hashes mod `8192` and sets those 3 bits in `bloomBits_`. Also inserts `t` into `exactBlacklist_`.
  - `scanSourceCode(code, strictDsaLinter, enforceNetworkLock)`:
    - Checks preprocessor headers (`<stack>`, `<sys/socket.h>`, etc.) and lexical tokens (`std::stack`, `system(`, etc.) line by line.
    - Tests `bloomBits_` in $O(1)$ (3 bit lookups). If all 3 bits are `1` ("maybe"), checks `exactBlacklist_` in $O(1)$ to eliminate false positives!
    - Network/process headers (`<sys/socket.h>`, `<netinet/in.h>`, `system(`, `popen(`, `fork(`) are enforced whenever `strictDsaLinter || enforceNetworkLock`; STL bans (`std::stack`, `<stack>`, `<queue>`, `std::priority_queue`) are enforced when `strictDsaLinter == true`.
  - **Delete/Disable Rule:** Standard Bloom Filters do not support bit deletion cleanly; when `DELETE /admin/blacklist/:id` marks a `BlacklistRecord` `is_active = 0` in `blacklist.bin`, call `rebuildFilter()` to reset `bloomBits_` and re-insert all active rules.

#### B6. `issues/issue_triage.hpp` — Max-Heap Issues & GitHub Sync (`issues.bin`, `include::issues`)
- **Structure Powered:** #10 Max-Heap (`std::priority_queue<IssueRecord, std::vector<IssueRecord>, SeverityComparator>`).
- **Comparator:** Higher `severity` first; tie-break by older/newer `created_at_epoch` or `issue_id` deterministically.
- **Operations:**
  - `loadFromDisk()`: Reads `issues.bin`, inserts all records into `std::vector<IssueRecord> allIssues_` and pushes all `is_open == 1` records into `maxHeap_`.
  - `createIssue(...)`: Appends to `issues.bin`, pushes to `maxHeap_`. If `sync_github && cfg.github_sync_and_bots_mode > 0 && !github_pat.empty()`, sends HTTPS `POST` to `api.github.com/repos/<slug>/issues` (via `httplib::SSLClient` if OpenSSL enabled or safe `curl` fork/exec with auth header file) and updates `github_issue_number` in `issues.bin`.
  - `getOpenIssuesSorted(bool includeProctorAlerts)`: Copies/pops from a temporary copy of `maxHeap_` in descending severity order (`100 -> 1`), stripping `is_proctor_alert == 1` when called by students!
  - `resolveIssue(issue_id)`: Updates `is_open = 0` in `allIssues_[issue_id]` + `updateRecordAt<IssueRecord>(..., issue_id, rec)` in $O(1)$ seek, then rebuilds `maxHeap_` over open issues.

#### B7. `issues/roster_sorter.hpp` & `issues/leaderboard.hpp` (`include::issues`)
- **#11 Merge Sort (`roster_sorter.hpp`):** Explicit template `mergeSort(std::vector<T>& arr, Compare cmp)` (dividing range recursively and merging in $O(n \log n)$ worst-case time, stable) supporting `GET /admin/roster?sort_by=username|violations|lines_committed|passed_tests&order=asc|desc` and directory file sorting.
- **#13 Ordered Scoreboard (`leaderboard.hpp`):** Maintains `std::set<ScoreEntry>` ordered by `(passed_tests DESC, lines_committed DESC, username ASC)`. On student compile success or lines committed update, erases the student's old `ScoreEntry` ($O(\log n)$) and inserts the updated `ScoreEntry` ($O(\log n)$).

---

## 4. Binary Storage Layout (`std::fstream` + `"CFRG"` Header)

All persistent binary tables live in `Backend/data/` and are defined with `#pragma pack(push, 1)` inside [`Backend/include/common/binary_records.hpp`](../Backend/include/common/binary_records.hpp).

### Mandatory 12-Byte `CFRGHeader` (Bytes `0..11` of Every `.bin` File)
- Bytes `0..3`: `char magic[4]` = `'C', 'F', 'R', 'G'`
- Bytes `4..7`: `uint32_t version` = `1`
- Bytes `8..11`: `uint32_t record_count` = $N$ fixed-size records after byte `12` (`static_assert(sizeof(CFRGHeader) == 12)`)

### Exact Packed Record Sizes & Byte Offsets

| File (`Backend/data/`) | Struct Name | Packed Size | Byte Offset of Record `i` | DSA / Subsystem Rebuilt on Startup |
| :--- | :--- | :---: | :--- | :--- |
| `config.bin` | `ConfigRecord` | **241 bytes** | `12 + 0 * 241` (1 record) | Live 8-setting `ConfigManager` |
| `users.bin` | `UserRecord` | **162 bytes** | `12 + i * 162` | Auth/Session `unordered_map` + Merge-Sorted Roster + Leaderboard `std::set` |
| `files.bin` | `FileRecord` | **282 bytes** | `12 + i * 282` | N-ary `DirectoryTree` + 2D `EditorBuffer` + BST Symbols + BFS/DFS `#include` Graph |
| `issues.bin` | `IssueRecord` | **435 bytes** | `12 + i * 435` | `IssueTriage` Max-Heap (`std::priority_queue`) |
| `blacklist.bin` | `BlacklistRecord` | **197 bytes** | `12 + i * 197` | `LinterGuard` Bloom Filter (`std::bitset<8192>`) + `unordered_set` |
| `audit.bin` | `AuditRecord` *(to add)* | **390 bytes** | `12 + i * 390` | `AuditChain` Doubly Linked List (`std::list`) |

### `AuditRecord` Specification (Add to `Backend/include/common/binary_records.hpp`)

```cpp
// 7. audit.bin — Tamper-Evident Doubly Linked List Node (390 bytes packed)
struct AuditRecord {
    uint32_t event_id;           // 0-based sequential index
    uint64_t timestamp_epoch;    // Unix epoch seconds
    char     actor[32];          // Username or "SYSTEM"
    char     event_type[24];     // e.g., "APPROVED", "VIOLATION", "LOCKED", "UNLOCKED"
    char     details[192];       // Human-readable context
    char     prev_hash[65];      // 64-char hex SHA-256 of previous node + '\0'
    char     curr_hash[65];      // 64-char hex SHA-256 of this node + '\0'
};
static_assert(sizeof(AuditRecord) == 390, "AuditRecord must be exactly 390 bytes!");
```

### Server Startup Reconstruction Sequence (`src/main.cpp`)
1. `ConfigManager::init("Backend/data/config.bin")` (seeds defaults if empty).
2. `SessionManager::init("Backend/data/users.bin")` (seeds `admin` if empty; loads user map).
3. `Leaderboard::rebuild(sessionManager.getAllUsers())`.
4. `AuditChain::init("Backend/data/audit.bin")`.
5. `LinterGuard::init("Backend/data/blacklist.bin")` (seeds 9 default banned tokens if empty).
6. `IssueTriage::init("Backend/data/issues.bin")`.
7. `DirectoryTree::init("Backend/data/files.bin", "Backend/workspace_files/")` (seeds `hello.cpp` if empty).
8. `EditorBuffer::loadWorkspace(...)` -> `IntelliSenseBST::reindex(...)` -> `DependencyGraph::rebuild(...)`.
9. Register all handlers on `WorkerEngine` -> `setupRoutes(server, queue)` -> `worker.start()` -> `server.listen("0.0.0.0", 8080)`.

*(Optional Phase 7 Stretch Files: `Backend/data/edits.log` + `Backend/data/edits.idx` for #14 Skip List playback, and `Backend/data/snapshots.huff` for #15 Huffman archive — strictly deferred until Phases 1–6 pass.)*

---

## 5. Repository Folder Layout & 2-Person Ownership

Notice how `dsa/` is removed, and Person A & Person B own **separate header directories** to minimize Git merge conflicts:

```text
VSCode-IDE-/
├── README.md                             # Project overview, docs index & build quickstart
├── LICENSE
├── docs/                                 # Complete specification & progress suite
│   ├── PRD.md
│   ├── DESIGN_DOC.md
│   ├── API_CONTRACT.md
│   ├── SECURITY_AND_ACCESS.md
│   ├── FRONTEND_SPEC.md
│   └── checklist.md
├── Backend/
│   ├── CMakeLists.txt                    # Cross-platform C++17 build config
│   ├── include/
│   │   ├── third_party/                  # httplib.h & json.hpp live here
│   │   ├── common/
│   │   │   └── binary_records.hpp        # [SHARED] 12-byte CFRGHeader + packed structs
│   │   ├── core/                         # [PERSON A] RequestQueue, WorkerEngine, HTTP Router
│   │   ├── editor/                       # [PERSON A] 2D Buffer, Undo Stack, N-ary Tree, BST, BFS/DFS
│   │   ├── compiler/                     # [PERSON A] Sandboxed timeout 2s g++ wrapper
│   │   ├── storage/                      # [PERSON B] Generic CFRG BinaryFileManager
│   │   ├── proctoring/                   # [PERSON B] Config, Session Hash Table, Audit List, Bloom Filter
│   │   └── issues/                       # [PERSON B] Max-Heap Triage, Merge Sort, GitHub Sync, Leaderboard
│   ├── src/
│   │   └── main.cpp                      # Server startup & wiring
│   ├── tests/                            # Independent unit & integration test programs
│   ├── data/                             # Runtime .bin files (gitignored except .gitkeep)
│   └── workspace_files/                  # Student .cpp/.h files compiled by g++ (hello.cpp)
└── Frontend/                             # React 18 + TypeScript + Tailwind + Monaco Editor
```

---

## 6. Beginner Crash Course (CMake + HTTPLib + Raw Binary I/O)

Each core tool in CodeForge's C++17 stack is simpler than standard C++ tutorials make it look. Here is the complete mental model:

### Part A: CMake & WSL Ubuntu
Unlike Visual Studio `.vcxproj` files (Windows-only), `CMakeLists.txt` generates native Linux/macOS/Windows builds cleanly so your WSL Ubuntu environment behaves **100% identically** to a Tier-2 Linux VM (where `timeout 2s g++` exists):

```bash
# One-time install in Ubuntu / WSL:
sudo apt update && sudo apt install -y build-essential cmake gdb curl

# Inside Backend/:
# 1. Configure (creates ./build — only needed once or when adding .cpp files in CMakeLists.txt)
cmake -B build

# 2. Compile (turns C++ code into ./build/codeforge_server)
cmake --build build -j

# 3. Run!
./build/codeforge_server
```

Whenever you edit `.hpp` or `.cpp` files, just re-run `cmake --build build -j`.

### Part B: `cpp-httplib` + `nlohmann/json` + The Worker Promise Pattern
CodeForge avoids C++ package managers (`vcpkg`, `conan`) by dropping two single-header libraries directly into `Backend/include/third_party/`: `httplib.h` and `json.hpp`.

Here is how an HTTP request flows through `cpp-httplib` -> `RequestQueue` -> `WorkerEngine` -> HTTP response:

```cpp
// Inside Backend/include/core/http_routes.hpp (actual implemented pattern):
auto job = std::make_shared<RequestJob>();
job->action = "VIOLATION";
job->clientIp = req.remote_addr;
job->payload = nlohmann::json::parse(req.body);

// Grab a "receipt" (std::future) BEFORE pushing the job into the queue
std::future<std::string> receipt = job->responseBox.get_future();

// Push into our thread-safe RequestQueue (ONLY place with std::mutex!)
queue.push(job);

// Wait (milliseconds) for the Single Worker Thread to process it safely in order
std::string replyJson = receipt.get();
res.status = job->httpStatus;
res.set_content(replyJson, "application/json");
```

Think of `std::promise` + `std::future` like **ordering food at a counter**:
1. The HTTP listener thread pushes the `job` onto the queue and holds the buzzer (`receipt = get_future()`).
2. `receipt.get()` pauses *that HTTP request* for fractions of a millisecond until the Single Worker Thread finishes executing the handler and calls `job->responseBox.set_value(jsonString)`.
3. Because the Worker Thread processes one job at a time, two requests **never** touch `users.bin` or `editor_buffer` concurrently.

### Part C: Raw Binary Files (`std::fstream` & $O(1)$ Byte-Offset Seeks)

#### The #1 Trap Beginners Hit (Already Prevented in `binary_records.hpp`)
- **BAD (Crashes immediately on restart):**
  ```cpp
  struct BadUser {
      std::string username; // DANGER! std::string holds a heap pointer, NOT the letters!
  };
  ```
- **GOOD (Used in `Backend/include/common/binary_records.hpp`):**
  ```cpp
  struct UserRecord {
      uint32_t user_id;
      char username[32]; // SAFE! Always 32 raw bytes inline inside the struct
      ...
  };
  ```
  Always copy strings safely with guaranteed null termination:
  ```cpp
  std::strncpy(rec.username, s.c_str(), sizeof(rec.username) - 1);
  rec.username[sizeof(rec.username) - 1] = '\0';
  ```

#### How $O(1)$ Byte-Offset Seeks Work in `users.bin`
Every `UserRecord` is **162 bytes** (`#pragma pack(push, 1)`):
```text
Byte 0..11   : [ CFRGHeader (12 bytes: "CFRG", version=1, record_count=3) ]
Byte 12..173 : [ UserRecord #0 (162 bytes) ]   <-- offset = 12 + 0 * 162
Byte 174..335: [ UserRecord #1 (162 bytes) ]   <-- offset = 12 + 1 * 162
Byte 336..497: [ UserRecord #2 (162 bytes) ]   <-- offset = 12 + 2 * 162
```
To update User `#n`'s `LOCKED_OUT` status without reading users `0..n-1`, jump directly to byte `12 + n * sizeof(UserRecord)` in **$O(1)$**:

```cpp
bool updateRecordAt(const std::string& path, uint32_t index, const UserRecord& rec) {
    // Open with BOTH ios::in AND ios::out so std::fstream does NOT wipe existing contents!
    std::fstream file(path, std::ios::binary | std::ios::in | std::ios::out);
    if (!file.is_open()) return false;

    std::streamoff offset = sizeof(CFRGHeader) + static_cast<std::streamoff>(index) * sizeof(UserRecord);
    file.seekp(offset, std::ios::beg);
    file.write(reinterpret_cast<const char*>(&rec), sizeof(UserRecord));
    file.flush();
    return file.good();
}
```
> [!WARNING]
> **Classic C++ `std::fstream` Gotcha:** Opening an existing file with ONLY `std::ios::binary | std::ios::out` (omitting `std::ios::in`) **truncates the entire file to 0 bytes!** Always open existing `.bin` files for random-access updates with `std::ios::binary | std::ios::in | std::ios::out`.

---

## 7. Testing Strategy & Azure 2-Tier Deployment Topology

### Testing Layers
1. **Header Unit Tests (`Backend/tests/`):** Standalone C++17 test executables verifying:
   - `test_storage.cpp`: `"CFRG"` header validation, $O(1)$ `updateRecordAt`, restart persistence.
   - `test_proctoring.cpp`: Rate limiter (`429`), subnet match, rolling-hash `AuditChain` tamper detection, Bloom Filter zero false negatives + exact set confirmation.
   - `test_editor_compiler.cpp`: 2D buffer multi-user Undo isolation, Pre/Post-order tree rollups, BST `lower_bound`, DFS cycle detection, BFS hops, and `g++` `2s` timeout kill.
2. **HTTP Integration Checks (`curl`):** Scripted tests hitting live `codeforge_server` endpoints (`register`, `login`, `edit`, `undo`, `violation`, `compile`, `audit/verify`, `Ctrl+C` restart check).
3. **Simulated Bot Load Script (Phase 4):** Concurrent Python/shell script spawning 15–30 simulated student sessions (`github_sync_and_bots_mode`) polling `1s` and editing files to validate queue latency and UI responsiveness.

### Azure 2-Tier Production Topology

```text
[Student / TA Browser]
        │  HTTPS (Ports 80/443)
        ▼
[Tier 1 VM — Frontend (Nginx)]
   - Serves Vite production bundle (`Frontend/dist/`)
   - Optional `/api/` & `/admin/` reverse proxy -> Tier 2 Private IP:8080
        │  Private VNet TCP:8080 (NSG restricts 8080 to Tier 1 IP only)
        ▼
[Tier 2 VM — Backend (Ubuntu Linux)]
   - Runs `./build/codeforge_server` (`CMAKE_BUILD_TYPE=Release`) under unprivileged user + `systemd`/`tmux`
   - Hosts `g++`, `timeout`, `Backend/data/*.bin`, `Backend/workspace_files/`
```
