# CodeForge: Master Phased Checklist & Progress Tracker

> **Person A (Abdullah Saeed — `BSCS25067`):** Core HTTP/Worker Engine, Editor, Directory Tree, BST IntelliSense, `#include` BFS/DFS Graphs, `g++` Compiler Sandbox & Student IDE UI  
> **Person B (Aashir Khan — `BSCS25079`):** `"CFRG"` Binary Storage Engine, Auth/Subnet/Lockout Hash Table, Live 8-Setting `config.bin` Panel, Rate Limiter, Audit Chain, Bloom Filter Linter, Max-Heap Issues, Merge Sorter & TA Proctoring UI  
> **Reference Docs:** [PRD](./PRD.md) · [Design Doc](./DESIGN_DOC.md) · [API Contract](./API_CONTRACT.md) · [Security & Access](./SECURITY_AND_ACCESS.md) · [Frontend Spec](./FRONTEND_SPEC.md) · [Binary Records](../Backend/include/common/binary_records.hpp)

---

## Overall Progress Summary

| Phase | Milestone Focus | Primary Owners | Status |
| :---: | :--- | :---: | :--- |
| **Phase 0** | Repo Setup, CMake/WSL Toolchain & `docs/` Spec Suite | A + B | **Mostly Complete** *(both machines verified; joint spec review pending)* |
| **Phase 1** | Single-Worker HTTP Pipeline, `"CFRG"` Binary I/O, Config & Core Auth | A + B | **Complete** |
| **Phase 2** | 2D Buffer, Undo Stack, N-ary Directory Tree, Lockout & Audit Chain | A + B | **Complete** *(Person A & Person B Complete)* |
| **Phase 3** | Bloom Filter Linter, Sandboxed `g++`, BST IntelliSense & `#include` Graphs | A + B | **Complete** *(Person A & Person B Complete)* |
| **Phase 4** | Max-Heap Issues, GitHub Sync, Merge Sort, Scoreboard & Bot Load | B + A | **In Progress** *(Person B Complete; Person A Pending)* |
| **Phase 5** | React + TypeScript + Tailwind + Monaco Web IDE (`Frontend/`) | A + B | Not Started |
| **Phase 6** | Security Verification (`SEC-01..08`), Azure 2-Tier Deploy & Viva Defense | A + B | Not Started |
| **Phase 7** | Optional Stretch (`#14` Skip List & `#15` Huffman Coding) | Stretch | Deferred Until Phases 1–6 Pass |

---

## Quick Tracker: The 12–13 Data Structures Target (Out of 15)

Your instructor allows **C++17 STL** (so `Backend/include/dsa/` is removed) and requires **any 12–13 Data Structures**. Complete **#1–#12 (Mandatory Core)** + **#13 (Easy 20-Min Buffer)**, and leave **#14 & #15** strictly optional!

### Required Core Structures (12 / 12)
- [x] **1. 2D Dynamic Array** (`std::vector<std::string>` `lines[row][col]`) — *Person A (Phase 2)*
- [x] **2. Stack** (`std::stack` Per-User Undo + Debugger Call Stack) — *Person A (Phase 2 & 3)*
- [x] **3. Thread-Safe Request Queue** (`std::queue` + `std::mutex` + `std::condition_variable`) — *Person A (Phase 1)*
- [x] **4. Tree Traversal (Pre-order & Post-order)** (N-ary Directory Tree from `files.bin`) — *Person A (Phase 2)*
- [x] **5. BST** (`std::set` / `std::map` `lower_bound` Live C++ Autocomplete) — *Person A (Phase 3)*
- [x] **6. BFS** (`std::unordered_map` graph + `std::queue` Header `#include` Blast-Radius) — *Person A (Phase 3)*
- [x] **7. DFS** (`std::unordered_map` graph + `std::stack` Circular `#include` & Safe-Delete Guard) — *Person A (Phase 3)*
- [x] **8. Hash Table** (`std::unordered_map` Auth Sessions, Screen-Lock, Live Cursors, Rate Limiter & Watch Window) — *Person B & A (Phase 1–3 Complete)*
- [x] **9. Doubly Linked List** (`std::list` Tamper-Evident Commit & Proctor Audit Chain with Rolling Hash) — *Person B (Phase 2)*
- [x] **10. Max-Heap** (`std::priority_queue` Issues & TA Proctor Alert Triage `1–100` severity) — *Person B (Phase 4)*
- [x] **11. Merge Sort** (`mergeSort()` template / `std::stable_sort` for TA Roster & File Explorer) — *Person B (Phase 4)*
- [x] **12. Bloom Filter** (`std::bitset<8192>` + 3 Hashes + Exact Set Confirm for Banned STL/Network Guard) — *Person B (Phase 3)*

### Recommended Safety Buffer (13 / 13 — High ROI, Very Easy)
- [x] **13. [OPTIONAL BUFFER — RECOMMENDED] Ordered Tree Leaderboard** (`std::set<ScoreEntry>` ranking students by passed tests & lines committed) — *Person B (Phase 4)*

### Low-Priority Stretch Goals (14–15 — NOT REQUIRED, Skip Unless Early!)
- [ ] **14. [OPTIONAL — LOW PRIORITY] Skip List** (`edits.log` + `edits.idx` Time-Travel Playback Slider & `gdb -batch` trace injection) — *Phase 7 Stretch*
- [ ] **15. [OPTIONAL — LOW PRIORITY] Huffman Coding** (`snapshots.huff` Bit-Packed Submission Compression & Live Restore) — *Phase 7 Stretch*

---

## Phase 0: Environment Setup, Git Repo & Documentation Suite

### Together (Person A + Person B)
- [x] Initialize Git (`git init`) and connect to the team GitHub repository.
- [x] Open Ubuntu / WSL terminal and install Linux C++ tools: `sudo apt update && sudo apt install -y build-essential cmake gdb curl`.
- [x] Download `httplib.h` (`yhirose/cpp-httplib`) and `json.hpp` (`nlohmann/json`) into `Backend/include/third_party/` (wired in `Backend/CMakeLists.txt`).
- [x] Run `cmake -B build` and `cmake --build build` inside `Backend/` to verify [`Backend/src/main.cpp`](../Backend/src/main.cpp) compiles cleanly with zero errors.
- [x] Consolidate and author complete `docs/` suite (`PRD.md`, `DESIGN_DOC.md`, `API_CONTRACT.md`, `SECURITY_AND_ACCESS.md`, `FRONTEND_SPEC.md`, `checklist.md`).
- [ ] Review [API_CONTRACT.md](./API_CONTRACT.md) and [`binary_records.hpp`](../Backend/include/common/binary_records.hpp) together so both teammates agree on struct fields, packed sizes, and JSON keys.

### Phase 0 Done Check
- [x] `./build/codeforge_server` compiles and runs cleanly on Abdullah's WSL machine.
- [x] `./build/codeforge_server` compiles and runs cleanly on Aashir's Linux/WSL machine.

---

## Phase 1: Single-Worker HTTP Pipeline, `"CFRG"` Binary Storage & Core Auth

### Person A Tasks (Abdullah — `Backend/include/core/` & Shared `binary_records.hpp`)
- [x] Implement **DSA #3 — Thread-Safe Request Queue** in [`Backend/include/core/request_queue.hpp`](../Backend/include/core/request_queue.hpp):
  - Thread-safe STL queue (`std::queue<std::shared_ptr<RequestJob>>`) protected by `std::mutex` and `std::condition_variable`.
  - Implemented `push(job)`, `pop()` (blocking wait until a job arrives or server stops), and `shutdown()`.
- [x] Implement the **Single Worker Loop** in [`Backend/include/core/worker_engine.hpp`](../Backend/include/core/worker_engine.hpp):
  - Spawns one `std::thread` at startup popping `RequestJob`, routing `job->action` to registered handlers, and fulfilling `job->responseBox.set_value(jsonString)` with `404`/`500` JSON safety nets.
- [x] Implement **HTTP Server & CORS Middleware** in [`Backend/include/core/http_routes.hpp`](../Backend/include/core/http_routes.hpp) & [`Backend/src/main.cpp`](../Backend/src/main.cpp):
  - Configured `httplib::Server`, CORS default headers, `OPTIONS .*` (`204 No Content`), and wired `GET /api/ping` -> `200 OK {"status":"alive"}`.
- [x] **Phase 1 Core Extensions & Hardening (Audit Findings):**
  - [x] Extend `RequestJob` (`request_queue.hpp`) and `dispatchToWorker` (`http_routes.hpp`) with `httpMethod`, `clientIp` (`req.remote_addr`), `authToken` (parsed from `Authorization: Bearer <token>` or `X-Session-Token`), `pathParams` (`:id` captures), and `bool responded = false`.
  - [x] Harden `WorkerEngine::runLoop()` (`worker_engine.hpp`) with a `responded` guard + `catch(...)` so a handler exception after setting `responseBox` never throws `std::future_error` and crashes the worker thread.
  - [x] Add `server.set_payload_max_length(1024 * 1024)` (1 MB) in `http_routes.hpp` and optionally cap `RequestQueue` depth (e.g., `512` jobs -> `503 SERVER_BUSY`).
  - [x] Add packed 390-byte `AuditRecord` struct (with `static_assert(sizeof(AuditRecord) == 390)`) to [`Backend/include/common/binary_records.hpp`](../Backend/include/common/binary_records.hpp).

### Person B Tasks (Aashir — `Backend/include/storage/` & `proctoring/`)
- [x] Implement **Generic `"CFRG"` Binary File Manager** in [`Backend/include/storage/binary_manager.hpp`](../Backend/include/storage/binary_manager.hpp) (`namespace include::storage`):
  - `initOrLoadHeader(path)`: Creates `CFRGHeader{"CFRG", 1, 0}` if missing, or validates magic bytes `"CFRG"` on startup.
  - `appendRecord<T>(path, record)`: Appends record and increments `header.record_count` at byte 8 (`std::ios::binary | std::ios::in | std::ios::out`).
  - `readRecordAt<T>(path, index)` & `updateRecordAt<T>(path, index, record)`: Seeks directly to `12 + index * sizeof(T)` in **$O(1)$**.
  - `readAllRecords<T>(path)` & `copyFixedString(...)` safe null-terminated buffer helper.
- [x] Implement **Live Config Manager (`Backend/data/config.bin`)** in [`Backend/include/proctoring/config_manager.hpp`](../Backend/include/proctoring/config_manager.hpp):
  - Persists all **8 Live Control Panel Settings** + `allowed_subnet_prefix`, `github_repo_slug`, `github_pat`.
  - Implement `GET /admin/config` (masks `github_pat` via `has_github_pat: bool`) and `PUT /admin/config`.
- [x] Implement **DSA #8 — Auth, Lockout & Rate-Limit Hash Table (`Backend/data/users.bin`)** in [`Backend/include/proctoring/session_manager.hpp`](../Backend/include/proctoring/session_manager.hpp):
  - Seed default TA/Admin account (`admin`, password from `CODEFORGE_ADMIN_PASSWORD` or `"admin123"`) on first boot with salted SHA-256 hash.
  - Force `role = ROLE_STUDENT` unconditionally on `POST /api/auth/register` (ignore client `role` field).
  - Use `std::unordered_map<std::string, ActiveSession>` for $O(1)$ CSPRNG bearer token lookup (`tok_...`), `std::unordered_map<std::string, uint32_t>` for `username -> user_id`, and mutating/compute-scoped rate limiting (`max_edits_per_window` per `rate_limit_window_sec`, exempting `1s` read/cursor polls).
  - Implement `POST /api/auth/register`, `POST /api/auth/login` (normalizes `::ffff:` IPv4-mapped IPv6, enforces `allowed_subnet_prefix`, binds `bound_ip`, sets `PENDING_APPROVAL` when `require_admin_approval` is true), `POST /api/auth/logout`, and `GET /api/auth/me`.

### Phase 1 Integration & Verification Check
- [x] Register a student via `curl` (confirming `"role":"admin"` in payload still creates `"role":"student"`), restart `codeforge_server`, and verify the student persists in `Backend/data/users.bin` with `"CFRG"` as the first 4 bytes (`xxd Backend/data/users.bin | head`).
- [x] Set `max_edits_per_window` to `3` via `PUT /admin/config`, verify the 4th rapid mutating call returns `429 RATE_LIMITED`, and verify `GET /api/auth/me` polling remains exempt.

---

## Phase 2: Multi-User Editor, N-ary Directory Tree, Exam Lockout & Audit Chain

### Person A Tasks (Abdullah — `Backend/include/editor/`)
- [x] Implement **DSA #1 (2D Buffer) & DSA #2 (Per-User Undo Stack)** in [`Backend/include/editor/editor_buffer.hpp`](../Backend/include/editor/editor_buffer.hpp):
  - Stored each open file's lines in `std::vector<std::string>` (`lines[row][col]` $O(1)$ coordinate lookup), incremented `version`, flushed edits to `Backend/workspace_files/<rel_path>`, and synced `files.bin` stats via `DirectoryTree::updateFileStats`.
  - Maintained bounded (`MAX_UNDO_DEPTH = 50`) line-range `EditDelta` stacks (`std::unordered_map<std::string, std::unordered_map<uint32_t, std::stack<EditDelta>>>`) with `adjustOtherUsersStacks` row-offset adjustment so out-of-order `POST /api/undo` pops only the requesting user's latest edit on `file_id` in **$O(1)$** without clobbering teammates' edits, using write-first `flushLinesToDisk` rollback before mutating RAM/version/stacks.
  - Wired `GET /api/editor/state`, `POST /api/edit` (`REPLACE_FILE_LINES`, `SET_LINE`, `INSERT_LINE`, `DELETE_LINE`), and `POST /api/undo` (`testOutOfOrderConcurrentUndo`, `testEditorWriteFirstAtomicity`, `files.bin` sync, `404` checks, and live HTTP round-trip verified).
- [x] Implement **DSA #4 — N-ary Directory Tree (Pre-order & Post-order)** in [`Backend/include/editor/directory_tree.hpp`](../Backend/include/editor/directory_tree.hpp):
  - Rebuild folder/file hierarchy from `Backend/data/files.bin` on startup (seeding root `workspace` + `hello.cpp` if empty).
  - Explicit **Post-order traversal** (`postOrderComputeTotals`) summing child `size_bytes` and `line_count` into parent folders.
  - Explicit **Pre-order traversal** (`preOrderToJson`) serializing `GET /api/files/tree`.
  - Strict filename/extension allowlist + `std::filesystem::weakly_canonical` traversal guard inside `POST /api/files/create` (`SEC-03`, `409 CONFLICT`, and `files.bin` reboot persistence verified live).

### Person B Tasks (Aashir — `Backend/include/proctoring/` & `storage/`)
- [x] Wire `files.bin` persistence helpers so creating/editing/deleting files updates `FileRecord` in `Backend/data/files.bin` via $O(1)$ `updateRecordAt` / `appendRecord`.
- [x] Implement **Live Proctoring Lockout & Multi-User Cursors** in `Backend/include/proctoring/session_manager.hpp`:
  - `POST /api/violation`: Sets `approval_status = STATUS_LOCKED_OUT` and `is_screen_locked = 1`, increments `violation_count`, persists to `users.bin` in $O(1)$, and blocks student edit/compile actions when `strict_screen_lock_mode` is enabled.
  - `POST /admin/users/action`: Allows `ROLE_ADMIN` to `APPROVE`, `LOCK`, or `UNLOCK` any student in $O(1)$.
  - `POST /api/cursor`: Stores `{file_id, row, col, updated_at}` in the session Hash Table so `GET /api/editor/state` returns active teammate cursors.
  - Worker policy middleware checking `ROLE_ADMIN` vs `PENDING_APPROVAL` vs `LOCKED_OUT` vs `bound_ip` mismatch vs `workspace_lock_readonly`.
- [x] Implement **DSA #9 — Tamper-Evident Audit Chain (`std::list`)** in `Backend/include/proctoring/audit_chain.hpp`:
  - Use `std::list<AuditRecord>` appending every auth, approval, violation, lock/unlock, config, file, and issue event in $O(1)$ at the tail.
  - Compute SHA-256 rolling hash `curr_hash` chained from `prev_hash` and persist to `Backend/data/audit.bin`.
  - Wire `GET /admin/audit` and `GET /admin/audit/verify` (`verifyIntegrity()`).

### Phase 2 Integration & Verification Check
- [x] Simulate Student A and Student B editing `hello.cpp`, verify `POST /api/undo` reverts only Student A's last edit, then fire `POST /api/violation` for Student A and confirm their next `POST /api/edit` fails with `403 LOCKED_OUT` until Admin runs `UNLOCK`.
- [x] Call `GET /admin/audit/verify` and confirm `integrity_valid: true`.

---

## Phase 3: Bloom Filter Linter, Sandboxed `g++` Compiler, BST IntelliSense & `#include` Graphs

### Person A Tasks (Abdullah — `Backend/include/compiler/` & `editor/`)
- [x] Implement **Sandboxed `g++` Compiler Wrapper** in [`Backend/include/compiler/gpp_runner.hpp`](../Backend/include/compiler/gpp_runner.hpp):
  - Copies active workspace files to isolated temp dir `/tmp/codeforge_compile_<id>/`, invokes `g++ -std=c++17` and `./a.out` using **safe non-shell `fork`/`execvp`** with `2s` timeout, POSIX `setrlimit` (`256MB` AS, `2s/3s` CPU, `1MB` fsize, `32` nproc, `0` core), `stdin_input` file redirection, 64 KB output cap, and RAII temp dir cleanup.
  - Parses `g++` `stderr` (`file:line:col: error: ...`) into structured `{file, line, col, severity, message}` objects.
  - Populates execution trace frames into **DSA #2 Call Stack (`std::stack<CallFrame>`)** and variables into **DSA #8 Watch Map (`std::unordered_map`)**.
- [x] Implement **DSA #5 — BST Live IntelliSense** in [`Backend/include/editor/intellisense_bst.hpp`](../Backend/include/editor/intellisense_bst.hpp):
  - Pre-loads C++17 keywords/STL identifiers + dynamically parsed workspace symbols into `std::set<std::string>`.
  - Wired `GET /api/autocomplete?prefix=...&limit=...` using `lower_bound(prefix)` in **$O(\log n + k)$**.
- [x] Implement **DSA #6 (BFS) & DSA #7 (DFS) `#include` Dependency Graph** in [`Backend/include/editor/dependency_graph.hpp`](../Backend/include/editor/dependency_graph.hpp):
  - Scans `#include "..."` lines across active workspace buffers into adjacency lists.
  - **DFS (#7):** Before `POST /api/compile`, catches circular `#include` cycles (`a.h -> b.h -> a.h`); before `DELETE /api/files/:id`, blocks deletion (`409 DELETE_BLOCKED`) naming every blocker file.
  - **BFS (#6):** Wired `GET /api/deps/blast-radius?file_id=...&hops=...` using `std::queue` to list affected dependent files within $N$ hops.

### Person B Tasks (Aashir — `Backend/include/proctoring/`)
- [x] Implement **DSA #12 — Bloom Filter Banned-Token Guard (`Backend/data/blacklist.bin`)** in `Backend/include/proctoring/linter_guard.hpp`:
  - Seed `blacklist.bin` on first boot with `std::stack`, `std::priority_queue`, `<stack>`, `<queue>`, `<sys/socket.h>`, `<netinet/in.h>`, `system(`, `popen(`, `fork(`.
  - Build `std::bitset<8192>` with 3 hash seeds + exact `std::unordered_set<std::string>` confirmation.
  - Expose `scanSourceCode()` blocking `POST /api/compile` with `linter_blocked: true` and offending line/reason when `strict_dsa_linter_enabled == true` (or `enforce_subnet_network_lock == true` for network/process tokens).
- [x] Wire `GET /admin/blacklist`, `POST /admin/blacklist`, and `DELETE /admin/blacklist/:id` (rebuilding `std::bitset<8192>` when a token is deactivated).

### Phase 3 Integration & Verification Check
- [x] Write `#include <stack>` in `hello.cpp` -> verified `POST /api/compile` is blocked by the Bloom Filter when `strict_dsa_linter_enabled` is ON, and compiles cleanly when toggled OFF (`test_phase3_person_a`).
- [x] Create `a.h` including `b.h` and `b.h` including `a.h` -> verified DFS catches the circular include before `g++` spawns (`test_phase3_person_a`).
- [x] Compile `int main(){ while(true){} }` -> verified sandbox kills process cleanly at `2s` (`timed_out: true`) without hanging server (`test_phase3_person_a`).
- [x] Query `GET /api/autocomplete?prefix=std::vec` -> verified BST returns `std::vector` (`test_phase3_person_a`).

---

## Phase 4: Max-Heap Issues, GitHub Sync, Merge Sort, Scoreboard & Bot Load

### Person B Tasks (Aashir — `Backend/include/issues/`)
- [x] Implement **DSA #10 — Max-Heap Issues & TA Alert Triage (`Backend/data/issues.bin`)** in `Backend/include/issues/issue_triage.hpp`:
  - Store open code issues and auto-generated proctor alerts (`is_proctor_alert = 1`, `severity = 95`) in `std::priority_queue<IssueRecord, std::vector<IssueRecord>, SeverityComparator>`.
  - Wire `GET /api/issues` (stripping `is_proctor_alert == 1` for `ROLE_STUDENT`), `POST /api/issues`, and `POST /api/issues/:id/resolve` (`ROLE_ADMIN`).
- [x] Implement **Optional GitHub Issues REST Mirroring** when `github_sync_and_bots_mode > 0`, `github_pat`, and `github_repo_slug` are set (securely via HTTPS without exposing PAT in CLI args), saving `github_issue_number` in `issues.bin`.
- [x] Implement **DSA #11 — Merge Sort Roster & Explorer Sorter** in `Backend/include/issues/roster_sorter.hpp`:
  - Write template `mergeSort(std::vector<T>& arr, Compare cmp)` sorting `GET /admin/roster` by `username`, `violations`, `lines_committed`, or `passed_tests`, and supporting `GET /api/files/tree` sorting.
- [x] Implement **DSA #13 [RECOMMENDED BUFFER] — Live Scoreboard (`std::set`)** in `Backend/include/issues/leaderboard.hpp`:
  - Rank students by `(passed_tests DESC, lines_committed DESC, username ASC)` and expose `GET /api/leaderboard`.

### Person A Tasks (Abdullah — Integration & Load Bot Mode)
- [ ] Wire Phase 4 handlers (`issues`, `roster`, `leaderboard`) cleanly into `worker_engine.hpp` and `http_routes.hpp`.
- [ ] Update `POST /api/compile` so successful compilation/runs increment `passed_tests` / `lines_committed` in `users.bin` and update the `Leaderboard` `std::set`.
- [ ] Add lightweight **Simulated Bot Script / Mode** (`github_sync_and_bots_mode`) simulating 15–30 concurrent student cursors and edits for Viva load demos.

### Phase 4 Integration & Verification Check
- [ ] Create a low-severity bug (`severity: 30`) and trigger a tab-switch violation (`severity: 95`) -> verify TA `GET /api/issues` places the `95` alert at index `0` from the Max-Heap while student `GET /api/issues` hides the proctor alert.
- [ ] Call `GET /admin/roster?sort_by=violations&order=desc` -> verify Merge Sort orders students accurately.

---

## Phase 5: React + Tailwind + Monaco Web IDE (`Frontend/`)

### Together (Person A + Person B)
- [ ] Initialize Vite + React + TypeScript + Tailwind CSS + `@monaco-editor/react` + `lucide-react` inside `Frontend/`.
- [ ] Implement `Frontend/src/api/types.ts` and `Frontend/src/api/client.ts` strictly matching [API_CONTRACT.md](./API_CONTRACT.md) (Bearer auth, global `401`/`403`/`409`/`429` error handling).

### Person A Frontend Components (`Frontend/src/components/ide/`)
- [ ] **`StudentWorkspace.tsx`:** 4-zone dark IDE layout, top bar with collaborator pills, read-only freeze badge, Undo, and Compile & Run controls.
- [ ] **`DirectoryExplorer.tsx`:** Pre-order folder tree, Post-order `lines · bytes` badges, Merge-Sort dropdown, Create modal, Safe-Delete `409` blocker toast, and BFS Blast-Radius highlights.
- [ ] **`CodeEditorPane.tsx`:** Monaco editor (`vs-dark`, `cpp`), 1s anti-flicker sync (`version` guard + `isApplyingRemoteRef` loopback prevention), 300ms throttled cursor reporting, remote cursor decorations, BST autocomplete provider, and compiler error markers.
- [ ] **`CompilerConsolePanel.tsx`:** Console (`stdin` + `stdout`/`stderr`), clickable Problems list, Bloom Filter / DFS Cycle alert banner, Call Stack, and Watch Variables table.

### Person B Frontend Components (`auth/`, `proctoring/`, `issues/`, `admin/`)
- [ ] **`AuthContext.tsx`, `LoginPage.tsx` & `WaitingLobby.tsx`:** Tab-isolated `sessionStorage` auth, student login/register, and 1s polling `PENDING_APPROVAL` lobby.
- [ ] **`KioskGuard.tsx` & `LockoutOverlay.tsx`:** Fullscreen entry modal, debounced (`500ms`) `visibilitychange`/`blur`/`fullscreenchange` -> `POST /api/violation`, and unclosable Red-Screen lockout polling `GET /api/auth/me`.
- [ ] **`IssuesSidebar.tsx` & `LeaderboardCard.tsx`:** Max-Heap issues sidebar, `+ Report Issue` modal, and live Scoreboard.
- [ ] **`AdminDashboard.tsx` & Subpanels:** Live 8-setting `config.bin` panel (`LiveConfigPanel`), Merge-Sorted Student Roster with `Approve`/`Lock`/`Unlock` (`RosterTable`), Max-Heap Proctor Alerts (`ProctorAlertsPanel`), Audit Chain + **`Verify Integrity`** button (`AuditChainPanel`), and Blacklist Manager (`BlacklistManager`).

### Phase 5 End-to-End Browser Check
- [ ] Run the full 2-Window walkthrough in [FRONTEND_SPEC.md Section 6](./FRONTEND_SPEC.md#6-frontend-end-to-end-verification-script-2-window-viva-test) (TA Window 1 + Student Window 2: Lobby -> Approve -> Fullscreen -> Collaborative Cursors & Undo -> Bloom Filter Toggle -> `Alt+Tab` Red-Screen Lockout -> TA Unlock -> Resume).

---

## Phase 6: Security Hardening, Azure 2-Tier Deployment & Viva Defense

- [ ] **Security Verification Matrix:** Execute and pass all 8 negative security tests (`SEC-01` through `SEC-08`) in [SECURITY_AND_ACCESS.md Section 9](./SECURITY_AND_ACCESS.md#9-security-verification-test-matrix).
- [ ] **Tier 2 VM (Linux Backend + `g++`):** Clone repo, build `cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j`, run as non-root user inside `systemd` or `tmux`, configure Azure NSG so port `8080` accepts traffic **only** from Tier 1 VM private IP.
- [ ] **Tier 1 VM (Web IDE Frontend):** Configure `VITE_API_BASE_URL`, run `npm run build`, and serve `Frontend/dist/` via `nginx`.
- [ ] **Persistence Reboot Test (Crucial Viva Demo):** Create users, files, issues, audit logs, and config changes -> kill `codeforge_server` with `Ctrl+C` -> restart `codeforge_server` -> refresh browser and prove **100% of state rebuilt from `"CFRG"` `.bin` files with zero JSON/SQL databases on disk**.
- [ ] **Viva Rehearsal (Person A & Person B):** Practice explaining all 12–13 Data Structures, exact Big-O complexities, Single-Worker + `RequestQueue` thread-safety, non-shell `g++` sandboxing, and `12 + n * sizeof(Record)` byte-offset seeks in `users.bin`.

---

## Phase 7: OPTIONAL / LOW PRIORITY Stretch Structures (Skip Unless Early!)

> [!NOTE]
> **Instructor Rule Reminder:** You only need **12–13 Data Structures**. Completing Phases 1–6 already delivers **13 complete Data Structures**. Do **NOT** touch Phase 7 until Phases 1–6 are 100% tested and Viva-ready!

- [ ] **[OPTIONAL — LOW PRIORITY] #14 Skip List (`Time-Travel Debugger & Playback Slider`):**
  - Append edit/trace snapshots to `Backend/data/edits.log` with byte offsets in `Backend/data/edits.idx`.
  - Index timestamps in a multi-level probabilistic `SkipList` supporting $O(\log n)$ floor queries (`latest state <= T`) + optional `gdb -batch` line trace hooks.
- [ ] **[OPTIONAL — LOW PRIORITY] #15 Huffman Coding (`snapshots.huff` Archive & Restore):**
  - Build frequency table + Huffman binary tree (`std::priority_queue`), bit-pack completed lab submissions into `Backend/data/snapshots.huff`, display compression ratio `%` in UI, and decode live on restore.
