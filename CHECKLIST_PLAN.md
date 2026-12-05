# CodeForge: Master Phased Checklist Plan (Person A & Person B)

> **Person A (Abdullah Saeed — `BSCS25067`):** Core HTTP/Worker Engine, Editor, Directory Tree, BST IntelliSense, `#include` BFS/DFS Graphs, `g++` Compiler Sandbox & Student IDE UI  
> **Person B (Aashir Khan — `BSCS25079`):** `"CFRG"` Binary Storage Engine, Auth/Subnet/Lockout Hash Table, Live 8-Setting `config.bin` Panel, Rate Limiter, Audit Chain, Bloom Filter Linter, Max-Heap Issues, Merge Sorter & TA Proctoring UI  
> **Reference Docs:** [`DOCS_ARCHITECTURE_AND_SPEC.md`](file:///c:/Users/Abdullah%20Saeed/Documents/ITU%20Work/DSA/Final%20Project/DOCS_ARCHITECTURE_AND_SPEC.md) · [`api_contract.md`](file:///c:/Users/Abdullah%20Saeed/Documents/ITU%20Work/DSA/Final%20Project/api_contract.md) · [`binary_records.hpp`](file:///c:/Users/Abdullah%20Saeed/Documents/ITU%20Work/DSA/Final%20Project/backend/include/common/binary_records.hpp)

---

## Quick Tracker: The 12–13 Data Structures Target (Out of 15)

Your instructor allows **C++17 STL** (so `backend/include/dsa/` is removed) and requires **any 12–13 Data Structures**. Complete **#1–#12 (Mandatory Core)** + **#13 (Easy 20-Min Buffer)**, and leave **#14 & #15** strictly optional!

### Required Core Structures (12 / 12)
- [ ] **1. 2D Dynamic Array** (`std::vector<std::string>` `lines[row][col]`) — *Person A (Phase 2)*
- [ ] **2. Stack** (`std::stack` Per-User Undo + Debugger Call Stack) — *Person A (Phase 2 & 3)*
- [x] **3. Thread-Safe Request Queue** (`std::queue` + `std::mutex` + `std::condition_variable`) — *Person A (Phase 1)*
- [ ] **4. Tree Traversal (Pre-order & Post-order)** (N-ary Directory Tree from `files.bin`) — *Person A (Phase 2)*
- [ ] **5. BST** (`std::set` / `std::map` `lower_bound` Live C++ Autocomplete) — *Person A (Phase 3)*
- [ ] **6. BFS** (`std::unordered_map` graph + `std::queue` Header `#include` Blast-Radius) — *Person A (Phase 3)*
- [ ] **7. DFS** (`std::unordered_map` graph + `std::stack` Circular `#include` & Safe-Delete Guard) — *Person A (Phase 3)*
- [ ] **8. Hash Table** (`std::unordered_map` Auth Sessions, Screen-Lock, Live Cursors, Rate Limiter & Watch Window) — *Person B (Phase 1 & 2)*
- [ ] **9. Doubly Linked List** (`std::list` Tamper-Evident Commit & Proctor Audit Chain with Rolling Hash) — *Person B (Phase 2)*
- [ ] **10. Max-Heap** (`std::priority_queue` Issues & TA Proctor Alert Triage `1–100` severity) — *Person B (Phase 4)*
- [ ] **11. Merge / Quick Sort** (`std::stable_sort` / Merge Sort for TA Roster & File Explorer) — *Person B (Phase 4)*
- [ ] **12. Bloom Filter** (`std::bitset<8192>` + 3 Hashes + Exact Set Confirm for Banned STL/Network Guard) — *Person B (Phase 3)*

### Recommended Safety Buffer (13 / 13 — High ROI, Very Easy)
- [ ] **13. [OPTIONAL BUFFER — RECOMMENDED] Ordered Tree / AVL Leaderboard** (`std::set<ScoreEntry>` ranking students by passed tests & lines committed) — *Person B (Phase 4)*

### Low-Priority Stretch Goals (14–15 — NOT REQUIRED, Skip Unless Early!)
- [ ] **14. [OPTIONAL — LOW PRIORITY] Skip List** (`edits.log` + `edits.idx` Time-Travel Playback Slider & `gdb -batch` trace injection) — *Phase 7 Stretch*
- [ ] **15. [OPTIONAL — LOW PRIORITY] Huffman Coding** (`snapshots.huff` Bit-Packed Submission Compression & Live Restore) — *Phase 7 Stretch*

---

## Phase 0: Environment Setup, Git Repo & "Hello CMake + HTTP" (Day 1)

### What We Learn Together First
1. How to run **WSL Ubuntu** right inside VS Code / Antigravity terminal so `cmake`, `g++`, and `timeout` match your Linux Azure VM 100%.
2. How `CMakeLists.txt` builds `codeforge_server` with just `cmake -B build` and `cmake --build build`.
3. How to drop the two single-header files (`httplib.h` and `json.hpp`) into `backend/third_party/` and return your first JSON response `{"status": "alive"}` on `http://localhost:8080/api/ping`.

### Together (Person A + Person B)
- [x] Initialize Git (`git init`) inside `Final Project` and connect it to a **brand-new GitHub repository** for Person A & Person B.
- [x] Open WSL Ubuntu terminal and install Linux C++ tools: `sudo apt update && sudo apt install -y build-essential cmake gdb curl`.
- [x] Download `httplib.h` (`yhirose/cpp-httplib`) and `json.hpp` (`nlohmann/json`) into `Backend/include/third_party/` (wired in `CMakeLists.txt`).
- [x] Run `cmake -B build` and `cmake --build build` inside `Backend/` to verify [`src/main.cpp`](file:///c:/Users/Abdullah%20Saeed/Documents/ITU%20Work/DSA/Final%20Project/Backend/src/main.cpp) compiles cleanly with zero errors.
- [ ] Review [`api_contract.md`](file:///c:/Users/Abdullah%20Saeed/Documents/ITU%20Work/DSA/Final%20Project/api_contract.md) and [`binary_records.hpp`](file:///c:/Users/Abdullah%20Saeed/Documents/ITU%20Work/DSA/Final%20Project/Backend/include/common/binary_records.hpp) together so both teammates agree on struct fields and JSON keys.

### Phase 0 Done Check
- [x] `./build/codeforge_server` compiles and runs cleanly on Abdullah's WSL machine *(pending verification on Aashir's machine)*.

---

## Phase 1: Single-Worker HTTP Pipeline & `"CFRG"` Binary Storage (Days 2–3)

### What We Learn Together First
- **For Person A:** How `std::mutex`, `std::condition_variable`, and `std::promise<std::string>` / `std::future<std::string>` pass HTTP jobs from `cpp-httplib` threads into **1 single worker thread** safely.
- **For Person B:** How `std::fstream` (`std::ios::binary | std::ios::in | std::ios::out`) writes the 12-byte `CFRGHeader` (`"CFRG"`, version, count) and performs **$O(1)$ byte-offset seeks** (`12 + index * sizeof(Record)`) without wiping the file.

### Person A Tasks (Abdullah — `core/`)
- [x] Implement **DSA #3 — Thread-Safe Request Queue** in [`include/core/request_queue.hpp`](file:///c:/Users/Abdullah%20Saeed/Documents/ITU%20Work/DSA/Final%20Project/Backend/include/core/request_queue.hpp):
  - Thread-safe STL queue (`std::queue<std::shared_ptr<RequestJob>>`) protected by `std::mutex` and `std::condition_variable`.
  - Implemented `push(job)`, `pop()` (blocking wait until a job arrives or server stops), and `shutdown()`.
- [x] Implement the **Single Worker Loop** in [`include/core/worker_engine.hpp`](file:///c:/Users/Abdullah%20Saeed/Documents/ITU%20Work/DSA/Final%20Project/Backend/include/core/worker_engine.hpp):
  - Spawns one `std::thread` at server startup that loops forever popping `RequestJob`, routing `job->action` to registered handlers, and fulfilling `job->responseBox.set_value(jsonString)` (with `404`/`500` JSON safety net).
- [x] Implement **HTTP Server & CORS Middleware** in [`include/core/http_routes.hpp`](file:///c:/Users/Abdullah%20Saeed/Documents/ITU%20Work/DSA/Final%20Project/Backend/include/core/http_routes.hpp) & [`src/main.cpp`](file:///c:/Users/Abdullah%20Saeed/Documents/ITU%20Work/DSA/Final%20Project/Backend/src/main.cpp):
  - Configured `httplib::Server`, CORS default headers, `OPTIONS .*` (`204 No Content`), and wired `/api/ping` through `RequestQueue` end-to-end (`GET /api/ping` → `200 OK {"status":"alive"}` & `OPTIONS /api/ping` → `204 No Content` verified live).

### Person B Tasks (Aashir — `storage/` & `proctoring/`)
- [ ] Implement **Generic `"CFRG"` Binary File Manager** in `include/storage/binary_manager.hpp`:
  - `initOrLoadHeader(path)`: Creates file with `CFRGHeader{"CFRG", 1, 0}` if missing, or validates magic bytes `"CFRG"` on startup.
  - `appendRecord<T>(path, record)`: Appends at end and increments `header.record_count` at byte 8.
  - `readRecordAt<T>(path, index)` & `updateRecordAt<T>(path, index, record)`: Seeks directly to `12 + index * sizeof(T)` in **$O(1)$**.
  - `readAllRecords<T>(path)`: Reads all records into a `std::vector<T>` on server startup.
- [ ] Implement **Live Config Manager (`config.bin`)** in `include/proctoring/config_manager.hpp`:
  - Persists all **8 Live Control Panel Settings** (`require_admin_approval`, `strict_screen_lock_mode`, `enforce_subnet_network_lock`, `workspace_lock_readonly`, `max_edits_per_window`, `rate_limit_window_sec`, `strict_dsa_linter_enabled`, `github_sync_and_bots_mode`).
  - Expose handler logic for `GET /admin/config` and `PUT /admin/config`.
- [ ] Implement **DSA #8 — Auth, Lockout & Rate-Limit Hash Table (`users.bin`)** in `include/proctoring/session_manager.hpp`:
  - Seed a default TA/Admin account (`admin` / `admin123`) into `users.bin` on first boot.
  - Use `std::unordered_map<std::string, ActiveSession>` for $O(1)$ token lookup, `std::unordered_map<std::string, uint32_t>` for `username -> user_id`, and per-account sliding/fixed window rate limiting ($X$ actions per $Y$ seconds).
  - Implement `POST /api/auth/register`, `POST /api/auth/login` (checks IP subnet if `enforce_subnet_network_lock` is true; sets `PENDING_APPROVAL` if `require_admin_approval` is true), and `GET /api/auth/me`.

### Phase 1 Integration & Verification Check
- [ ] Register a student via `curl`, restart `codeforge_server`, and verify the student still exists in `data/users.bin` with `"CFRG"` as the first 4 bytes (`xxd data/users.bin | head`).
- [ ] Toggle `max_edits_per_window` to `3` via `PUT /admin/config` and verify the 4th rapid request returns `429 Too Many Requests`.

---

## Phase 2: Multi-User Editor, N-ary Directory Tree & Exam Lockout (Days 4–6)

### What We Learn Together First
- **For Person A:** How to represent a code file as a 2D line/col grid (`std::vector<std::string>`), isolate per-user Undo stacks so User A undoing doesn't erase User B's edit cleanly, and run recursive **Pre-order** (folder tree JSON) + **Post-order** (folder size/line totals) traversals.
- **For Person B:** How rolling cryptographic/CRC32 hashes turn `std::list` into a tamper-evident blockchain-style audit log (reusing the `crc32` idea you already saw in `Project01`!).

### Person A Tasks (Abdullah — `editor/`)
- [ ] Implement **DSA #1 (2D Buffer) & DSA #2 (Per-User Undo Stack)** in `include/editor/editor_buffer.hpp`:
  - Store each open file's lines in `std::vector<std::string> grid` (`grid[row][col]` gives $O(1)$ character coordinate lookup) and flush edits to `workspace_files/<rel_path>`.
  - Maintain `std::unordered_map<std::string, std::stack<EditSnapshot>> userUndoStacks` so `POST /api/undo` pops only the requesting user's latest uncommitted edit in **$O(1)$**.
  - Wire `GET /api/editor/state`, `POST /api/edit`, and `POST /api/undo`.
- [ ] Implement **DSA #4 — N-ary Directory Tree (Pre-order & Post-order)** in `include/editor/directory_tree.hpp`:
  - Rebuild nested folder/file hierarchy in memory from `files.bin` on startup (seeding default `hello.cpp` if `files.bin` is empty).
  - Write explicit **Post-order traversal** (`postOrderComputeTotals`) to sum child `size_bytes` and `line_count` into every parent folder.
  - Write explicit **Pre-order traversal** (`preOrderToJson`) to serialize the nested workspace explorer for `GET /api/files/tree`.
  - Wire `POST /api/files/create`.

### Person B Tasks (Aashir — `proctoring/` & `storage/`)
- [ ] Wire `files.bin` persistence helpers so creating/editing files updates `FileRecord` in `data/files.bin` via $O(1)$ `updateRecordAt`.
- [ ] Implement **Live Proctoring Lockout & Multi-User Cursors** in `include/proctoring/session_manager.hpp`:
  - `POST /api/violation`: Immediately sets `approval_status = STATUS_LOCKED_OUT` and `is_screen_locked = 1`, increments `violation_count`, persists to `users.bin` in $O(1)$, and blocks all student edit/compile actions when `strict_screen_lock_mode` is enabled.
  - `POST /admin/users/action`: Allows TA to `APPROVE`, `LOCK`, or `UNLOCK` any student in `O(1)`.
  - `POST /api/cursor`: Stores `{file_id, row, col, updated_at}` in the session Hash Table so `GET /api/editor/state` returns live cursors of all teammates viewing that file.
- [ ] Implement **DSA #9 — Tamper-Evident Audit Chain (`std::list`)** in `include/proctoring/audit_chain.hpp`:
  - Use `std::list<AuditNode>` (Doubly Linked List) appending every `Approved`, `Tab-Switched`, `Locked`, `Unlocked`, and `File-Edit/Commit` event in $O(1)$ at the tail.
  - Each node computes `curr_hash = hash(prev_hash + timestamp + actor + event_type + details)` and appends a fixed-size record to `data/audit.bin`.
  - Expose `GET /admin/audit` and `GET /admin/audit/verify` (walks the doubly linked list verifying no historical node was tampered with!).

### Phase 2 Integration & Verification Check
- [ ] Simulate Student A & Student B editing `hello.cpp`, verify `POST /api/undo` reverts Student A's last edit, then fire `POST /api/violation` for Student A and confirm their next `POST /api/edit` is rejected with `403 Locked Out` until Admin calls `UNLOCK`!

---

## Phase 3: Bloom Filter Linter, `g++` Sandbox, BST IntelliSense & `#include` Graphs (Days 7–9)

### What We Learn Together First
- **For Person A:** Running `timeout 2s g++ ... 2>&1` safely via Linux `popen()`, parsing compiler `stderr` line/column numbers, `std::set::lower_bound(prefix)` for $O(\log n + k)$ autocomplete, and 3-color **DFS** cycle detection (`UNVISITED`, `VISITING`, `VISITED`).
- **For Person B:** How a **Bloom Filter** (`std::bitset<8192>` + 3 hash functions) checks tokens in $O(1)$ bit lookups and eliminates false positives by double-checking `"maybe"` hits against an exact `std::unordered_set<std::string>`.

### Person A Tasks (Abdullah — `compiler/` & `editor/`)
- [ ] Implement **Sandboxed `g++` Compiler Wrapper** in `include/compiler/gpp_runner.hpp`:
  - Copy active workspace files into an isolated temporary compile directory, invoke `timeout 2s g++ -std=c++17 ... 2>&1` (and optional `timeout 2s ./a.out` when compile succeeds).
  - Parse `g++` `stderr` lines (`filename:line:col: error: ...`) into structured JSON `{line, col, message}` for editor red-squiggly highlighting.
  - Populate lightweight execution trace / function frames into **DSA #2 Call Stack (`std::stack<CallFrame>`)** and variable values for the Watch Window.
- [ ] Implement **DSA #5 — BST Live IntelliSense** in `include/editor/intellisense_bst.hpp`:
  - Pre-load C++ keywords/STD identifiers + dynamically parsed function/variable names from workspace `.cpp`/`.h` files into `std::set<std::string>` (Red-Black BST) + student directory map.
  - Implement `GET /api/autocomplete?prefix=...` using `bst.lower_bound(prefix)` iterating while `it->rfind(prefix, 0) == 0` in **$O(\log n + k)$**.
- [ ] Implement **DSA #6 (BFS) & DSA #7 (DFS) `#include` Dependency Graph** in `include/editor/dependency_graph.hpp`:
  - Scan `#include "..."` lines across workspace files into `std::unordered_map<std::string, std::vector<std::string>>`.
  - **DFS (#7):** Before `POST /api/compile`, detect circular `#include` loops (`a.h -> b.h -> a.h`) using `std::stack` / recursion state; before `DELETE /api/files/:id`, block deletion if any active file includes the target file and name the exact blocker!
  - **BFS (#6):** Expose `GET /api/deps/blast-radius?file_id=...&hops=...` using `std::queue` to list all dependent files within $N$ hops requiring recompilation.

### Person B Tasks (Aashir — `proctoring/`)
- [ ] Implement **DSA #12 — Bloom Filter Banned-Token Guard (`blacklist.bin`)** in `include/proctoring/linter_guard.hpp`:
  - Seed `data/blacklist.bin` on first startup with banned exam tokens: `std::stack`, `std::priority_queue`, `<stack>`, `<queue>`, `<sys/socket.h>`, `<netinet/in.h>`, `system(`, `popen(`, `fork(`.
  - Build `BloomFilter` using `std::bitset<8192>` with 3 independent hash seeds + `std::unordered_set<std::string> exactBlacklist`.
  - Expose `scanSourceCode(code)`: When `strict_dsa_linter_enabled == true` (or `enforce_subnet_network_lock == true` for network headers), tokenize student code -> test Bloom Filter in $O(1)$ -> confirm against `exactBlacklist` -> block `POST /api/compile` with exact offending line & reason!
- [ ] Expose Admin endpoints `GET /admin/blacklist` & `POST /admin/blacklist` so TAs can add custom banned headers live during an exam.

### Phase 3 Integration & Verification Check
- [ ] Write `#include <stack>` in `hello.cpp` -> verify `POST /api/compile` is blocked by the **Bloom Filter** when `strict_dsa_linter_enabled` is ON, and compiles cleanly with `g++` when toggled OFF!
- [ ] Create `a.h` including `b.h` and `b.h` including `a.h` -> verify **DFS** catches the circular include before `g++` even runs!
- [ ] Query `GET /api/autocomplete?prefix=vec` -> verify **BST** returns `vector` in microseconds.

---

## Phase 4: Max-Heap Issues, GitHub Sync, Merge Sort & Scoreboard (Days 10–11)

### What We Learn Together First
- Custom priority comparators in `std::priority_queue`, stable Merge Sort via `std::stable_sort`, and syncing JSON tickets to GitHub's REST API (`POST https://api.github.com/repos/<owner>/<repo>/issues`).

### Person B Tasks (Aashir — `issues/`)
- [ ] Implement **DSA #10 — Max-Heap Issues & TA Alert Triage (`issues.bin`)** in `include/issues/issue_triage.hpp`:
  - Store open bug reports and auto-generated proctor lockout alerts (`severity = 95` when a student tabs out!) in `std::priority_queue<IssueRecord, std::vector<IssueRecord>, SeverityComparator>` persisted to `data/issues.bin`.
  - Wire `GET /api/issues` (returns open items sorted highest severity `100 -> 1`), `POST /api/issues`, and `POST /api/issues/:id/resolve`.
- [ ] Implement **GitHub Issues REST Mirroring** (when `github_pat` and `github_repo_slug` are set in `config.bin`):
  - Mirror newly created issues to GitHub Issues API (via `curl` subprocess or `httplib::SSLClient`) and save the returned `github_issue_number` in `issues.bin`.
- [ ] Implement **DSA #11 — Merge Sort Roster & Explorer Sorter** in `include/issues/roster_sorter.hpp`:
  - Write a clean template `mergeSort(std::vector<T>& arr, Compare cmp)` (or `std::stable_sort`) sorting `GET /admin/roster` by `violations`, `passed_tests`, `lines_committed`, or `username`, and sorting workspace files by `line_count`, `size_bytes`, or `updated_at_epoch`.
- [ ] Implement **DSA #13 [RECOMMENDED BUFFER] — Live Scoreboard (`std::set`)** in `include/issues/leaderboard.hpp`:
  - Maintain self-balancing ordered `std::set<LeaderboardEntry>` ranking students by `(passed_tests DESC, lines_committed DESC, username ASC)` and expose `GET /api/leaderboard`.

### Person A Tasks (Abdullah — Integration & Load Bot Mode)
- [ ] Wire Person B's Phase 4 handlers (`issues`, `roster`, `leaderboard`) cleanly into `worker_engine.hpp` and `http_routes.hpp`.
- [ ] Update `POST /api/compile` so successful compiles increment `lines_committed` / `passed_tests` in Person B's user record & scoreboard.
- [ ] Add lightweight **Simulated Bot Mode** (controlled by Setting #8 `github_sync_and_bots_mode` or a small test script) simulating concurrent student cursors/edits so during your Viva demo with 2 laptops, the IDE looks alive with 15–30 active lab students!

### Phase 4 Integration & Verification Check
- [ ] Trigger a low-severity bug (`severity: 30`) and a tab-switch violation (`severity: 95`) -> verify `GET /api/issues` puts the `95` alert right at index `0` from the **Max-Heap**.
- [ ] Call `GET /admin/roster?sort_by=violations&order=desc` -> verify **Merge Sort** ranks violators accurately.

---

## Phase 5: Vibe-Coding & Connecting the React + Monaco Web IDE (Days 12–13)

### What We Learn Together First
- How to scaffold Vite + React + Tailwind + `@monaco-editor/react` in `frontend/`, wire 1-second `setInterval` polling cleanly without flickering Monaco's cursor, and trigger the Fullscreen Kiosk Red-Screen Lockout on `visibilitychange` / `fullscreenchange`.

### Frontend Split (Zero Merge Conflicts!)
- [ ] **Together:** Initialize Vite React + Tailwind + `@monaco-editor/react` in `frontend/` and create `src/api/client.ts` strictly matching [`api_contract.md`](file:///c:/Users/Abdullah%20Saeed/Documents/ITU%20Work/DSA/Final%20Project/api_contract.md).
- [ ] **Person A Frontend Pages/Components (Student IDE Workspace):**
  - [ ] Nested **Directory Explorer Sidebar** (renders Pre-order tree + Post-order folder line/byte badges + Safe-Delete error toast + BFS Blast-Radius badge).
  - [ ] **Monaco Code Editor Pane** with 1-second polling for live teammate cursors/badges, **Server Undo Button** (`POST /api/undo`), and **BST Autocomplete** provider (`GET /api/autocomplete`).
  - [ ] **Compiler Output, Red Error Line Decorations, Call Stack & Watch Panel** (`POST /api/compile`).
- [ ] **Person B Frontend Pages/Components (Auth, Kiosk Lock & TA Dashboard):**
  - [ ] **Login / Register Screen** + **`PENDING_APPROVAL` Waiting Lobby** (polls `GET /api/auth/me` every 1s until TA clicks Approve).
  - [ ] **Exam Fullscreen Kiosk Wrapper & Red-Screen `LOCKED_OUT` Overlay** (`document.documentElement.requestFullscreen()`, listeners on `fullscreenchange` & `visibilitychange` -> fires `POST /api/violation` -> locks screen bright red until TA unlocks!).
  - [ ] **TA / Admin Proctoring Control Center** (Live toggles for all **8 `config.bin` settings**, Merge-Sorted Student Roster with 1-click `Approve` / `Lock` / `Unlock`, **Audit Chain `Verify Integrity` button**, **Max-Heap Issues & Violation Triage Sidebar**, and **Live Leaderboard**).

### Phase 5 End-to-End Browser Check
- [ ] Open two browser windows side-by-side: Window 1 as **TA Admin**, Window 2 as **Student (`BSCS25067`)**.
- [ ] Student logs in -> lands in Waiting Lobby -> TA clicks **Approve** -> Student enters Fullscreen IDE -> Student & Teammate type and see live cursors -> Student presses `Esc` or `Alt+Tab` -> Screen instantly turns **RED (`LOCKED_OUT`)** + Max-Heap alert pops on TA screen -> TA clicks **Unlock** -> Student resumes coding!

---

## Phase 6: Azure 2-Tier VM Deployment & Viva Defense Prep (Day 14)

- [ ] **Tier 2 VM (Linux Backend + `g++`):** Clone repo, run `cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j`, open backend port in Azure NSG only to Tier 1 / allowed IP, and run server inside `tmux` or `systemd`.
- [ ] **Tier 1 VM (Web IDE Frontend):** Configure `VITE_API_BASE_URL`, run `npm run build`, and serve via `nginx` or `npx serve -s dist`.
- [ ] **Persistence Reboot Test (Crucial Viva Demo!):** Create users, files, issues, audit logs, and config changes -> kill `codeforge_server` with `Ctrl+C` -> restart `codeforge_server` -> refresh browser and prove **100% of state rebuilt from raw `"CFRG"` `.bin` files with zero JSON/SQL on disk!**
- [ ] **Viva Rehearsal (Person A & Person B):** Practice explaining all **12–13 Data Structures**, time complexities ($O(1)$, $O(\log n)$, $O(\log n + k)$, $O(V+E)$, $O(n \log n)$), why the Single-Worker + Circular Queue eliminates race conditions, and how `12 + n * sizeof(Record)` seeks work in `users.bin`.

---

## Phase 7: OPTIONAL / LOW PRIORITY Stretch Structures (Skip Unless Early!)

> [!NOTE]
> **Instructor Rule Reminder:** You only need **12–13 Data Structures**. Completing Phases 1–6 already gives you **13 complete, rock-solid Data Structures**. Do **NOT** touch Phase 7 until Phases 1–6 are 100% tested and Viva-ready!

- [ ] **[OPTIONAL — LOW PRIORITY] #14 Skip List (`Time-Travel Debugger & Playback Slider`):**
  - Append edit/trace snapshots to `data/edits.log` with byte offsets in `data/edits.idx`.
  - Index timestamps in an in-memory multi-level probabilistic `SkipList` supporting $O(\log n)$ floor queries (`latest state <= T`) for a UI playback slider + optional `gdb -batch` line trace hooks.
- [ ] **[OPTIONAL — LOW PRIORITY] #15 Huffman Coding (`snapshots.huff` Archive & Restore):**
  - Build frequency table + Huffman binary tree (`std::priority_queue`), bit-pack completed lab submissions into `data/snapshots.huff`, display compression ratio `%` in UI, and decode live on restore.
