# CodeForge — Product Requirements Document (PRD)

## 1. Document Overview & Course Context

| Field | Value |
| :--- | :--- |
| **Product Name** | **CodeForge** — Collaborative & Exam-Proctored Browser C++ IDE |
| **Course** | Data Structures & Algorithms (Option B) — Group #3 Final Project |
| **Version** | `1.0` (Phase 1 Baseline Active) |
| **Target Architecture** | **Tier 1:** Web IDE (`React 18` + `TypeScript` + `Tailwind CSS` + `Monaco Editor`) <br> **Tier 2:** C++17 Single-Worker Backend (`cpp-httplib` + `nlohmann/json` + `g++` Sandbox + `"CFRG"` Raw Binary Storage) |
| **Person A (Core, Editor, Compiler & Student IDE)** | Abdullah Saeed (`BSCS25067`) |
| **Person B (Storage, Proctoring, Issues & TA Dashboard)** | Aashir Khan (`BSCS25079`) |

### Companion Documentation Suite
- [System Architecture & Design Document](./DESIGN_DOC.md)
- [Shared REST API Contract](./API_CONTRACT.md)
- [Security, Proctoring & Access Control Specification](./SECURITY_AND_ACCESS.md)
- [Frontend UI/UX & Engineering Specification](./FRONTEND_SPEC.md)
- [Master Phased Progress Checklist](./checklist.md)
- [Shared Binary Record Definitions](../Backend/include/common/binary_records.hpp)

### Instructor Rule Updates (Binding Project Constraints)
1. **C++17 STL Allowed (`dsa/` Folder Removed):** The backend server uses standard C++17 STL containers (`std::vector`, `std::stack`, `std::queue`, `std::set`, `std::map`, `std::unordered_map`, `std::list`, `std::priority_queue`, `std::bitset`, `std::stable_sort`) directly inside domain subsystems. Meanwhile, CodeForge's **Bloom Filter Linter** inspects *student exam code* submitted inside the browser IDE to block banned STL headers/tokens (such as `std::stack`, `<queue>`, or `<sys/socket.h>`) whenever `strict_dsa_linter_enabled` is enabled.
2. **12–13 Data Structures Required (Out of 15):** Structures **#1–#12** form the mandatory core, **#13 (Ordered Scoreboard via `std::set`)** serves as the recommended safety buffer, and **#14 (Skip List)** and **#15 (Huffman Coding)** are strictly optional Phase 7 stretch goals.
3. **Strict Raw Binary Persistence Rule:** JSON (`nlohmann/json`) is permitted **only for HTTP transport** between React and C++. No `.json`, `.csv`, or `.txt` database files may be persisted on disk (only student `.cpp`/`.h` source files under `Backend/workspace_files/` compiled by `g++`). All persistent metadata and state must be stored in and reconstructed from `"CFRG"` raw binary `.bin` files in `Backend/data/`.

---

## 2. Executive Summary & Problem Statement

### One-Line Pitch
A real-time collaborative and exam-proctored C++ browser IDE featuring TA connection approval, automatic tab-switch and outside-subnet screen lockouts, a sandboxed `g++` compiler wrapper with error highlighting and debugging state, BST prefix IntelliSense, and a live GitHub Issues and TA Alert sidebar.

### Problem Statement
University programming labs and practical exams suffer from four recurring operational failures:
1. **Uncontrolled Exam Environment:** Students using standard local IDEs or unrestricted browser editors can switch tabs, leave the lab network, or copy-paste restricted STL shortcuts (`std::stack`, `std::priority_queue`) during "implement from scratch" DSA exams.
2. **Collaboration Race Conditions:** Lightweight multi-user lab sessions often overwrite teammates' buffers or undo another user's lines when simultaneous edits occur without centralized serialization.
3. **Host Safety & Infinite-Loop Risk:** Compiling and running untrusted student C++ code directly on a shared server without `timeout` limits, cycle checks, or network/system-call bans risks CPU exhaustion, circular `#include` hangs, and host compromise.
4. **Fragmented TA Triage:** Instructors and TAs lack a single pane showing waiting students, live policy toggles, prioritized exam violations, tamper-evident audit logs, and bug reports.

### Product Goal
Deliver a zero-setup browser IDE backed by a single-worker C++17 server that enforces academic integrity, demonstrates 13 textbook-justified data structures/algorithms cleanly in production features, and survives process restarts using `"CFRG"` fixed-record binary files.

---

## 3. Target Users, Personas & End-to-End Journeys

### Persona 1: Student (`ROLE_STUDENT`)
- **Profile:** Undergraduate CS student taking a supervised DSA lab or practical coding exam in a university lab or controlled network.
- **Primary Goals:** Log in cleanly, write/edit `.cpp` and `.h` files with teammates, get live C++ autocomplete, undo only their own mistakes, compile/debug with clear error highlights, and file bug reports without accidental lockouts.
- **End-to-End Student Journey:**
  1. Opens CodeForge in the browser (`Frontend/`) and registers or logs in with roll number (e.g., `BSCS25067`) and password.
  2. If `require_admin_approval` is `true`, enters the **`PENDING_APPROVAL` Waiting Lobby**, which polls `GET /api/auth/me` every 1 second.
  3. Once a TA clicks **Approve**, the student is prompted to enter **Fullscreen Exam Kiosk Mode** and enters the **Student IDE Workspace**.
  4. Selects `hello.cpp` (or creates new `.cpp`/`.h` files) from the Pre-order Directory Explorer, edits code in Monaco alongside live collaborator cursors (`1s` sync), uses BST IntelliSense autocomplete (`lower_bound`), and clicks **Server Undo** (`POST /api/undo`) to revert only their own latest edit.
  5. Clicks **Compile & Run** (`POST /api/compile`): code passes DFS circular-include detection, Bloom Filter banned-token linting, and sandboxed `timeout 2s g++` compilation; errors highlight in red inside Monaco and call frames/watch variables populate below.
  6. If the student presses `Alt+Tab`, exits fullscreen, or switches window focus while `strict_screen_lock_mode` is `true`, the client fires `POST /api/violation`. The screen turns bright red (`LOCKED_OUT`), all edit/compile actions return `403`, and the student remains locked until the TA clicks **Unlock**.

### Persona 2: TA / Exam Proctor (`ROLE_ADMIN`)
- **Profile:** Course instructor or Teaching Assistant overseeing 15–30 students (or simulated demo bots) during a lab/exam.
- **Primary Goals:** Control exam policy live without restarting the C++ server, admit verified students from the lobby, catch and triage violations immediately, enforce "pencils-down" freeze at exam end, and verify audit integrity during grading/Viva.
- **End-to-End TA/Admin Journey:**
  1. Logs into the seeded TA account (`admin`) and lands in the **TA / Admin Proctoring Control Center**.
  2. Adjusts the **8 Live `config.bin` Settings** via `PUT /admin/config` (e.g., sets `allowed_subnet_prefix`, enables `strict_dsa_linter_enabled`, sets rate limit `X` actions per `Y` seconds).
  3. Monitors the **Merge-Sorted Student Roster** (`GET /admin/roster`), verifies incoming `PENDING_APPROVAL` students, and clicks **Approve** (`POST /admin/users/action`).
  4. Watches the **Max-Heap TA Proctor Alert & Issue Triage Sidebar**: high-severity (`95`) `LOCKED_OUT` violation alerts bubble immediately to index `0`. Reviews the violation, clicks **Unlock** (or **Lock**), and resolves the alert.
  5. Adds or toggles custom banned exam tokens via the **Blacklist Manager** (`POST /admin/blacklist`).
  6. Toggles `workspace_lock_readonly = true` when exam time expires ("pencils down").
  7. Clicks **Verify Integrity** (`GET /admin/audit/verify`) to prove the Doubly Linked List rolling-hash audit chain has not been tampered with.

---

## 4. Functional Requirements

### Pillar 1: Academic Proctoring, Admin Approval & Screen Lockout

| ID | Requirement | Acceptance Criteria |
| :--- | :--- | :--- |
| **FR-P1-01** | **Account Registration & Login** | Students register (`POST /api/auth/register`) and log in (`POST /api/auth/login`) with `username` and `password`. Public registration always assigns `ROLE_STUDENT` (ignoring any client-supplied admin role). Passwords are stored as salted hashes in `Backend/data/users.bin`. Default TA `admin` account is seeded on first boot. |
| **FR-P1-02** | **Waiting Lobby (`PENDING_APPROVAL`)** | When `require_admin_approval == true`, newly registered/logging-in students receive `approval_status = PENDING_APPROVAL` (`0`). The UI holds them in a Waiting Lobby polling `GET /api/auth/me` every `1s`, and the backend rejects `/api/edit`, `/api/compile`, `/api/files/*`, `/api/undo`, and `/api/issues` (`POST`) with `403`. |
| **FR-P1-03** | **IP Subnet Binding & Lock** | When `enforce_subnet_network_lock == true`, logins from outside `allowed_subnet_prefix` are rejected (`403 SUBNET_BLOCKED`). On approved login, `bound_ip` is recorded in `users.bin`; if a subsequent authenticated student request arrives from a different IP, the backend rejects it and triggers/records a subnet violation. |
| **FR-P1-04** | **Fullscreen Kiosk & Instant Red-Screen Lockout** | When `strict_screen_lock_mode == true`, the student UI enters fullscreen and listens to `visibilitychange`, `blur`, and `fullscreenchange`. Any focus loss or fullscreen exit triggers `POST /api/violation` (debounced client-side to prevent duplicate triggers from one `Alt+Tab`). Backend sets `approval_status = STATUS_LOCKED_OUT` (`2`), `is_screen_locked = 1`, increments `violation_count`, persists to `users.bin` in $O(1)$, appends an audit node, pushes a `severity = 95` alert into the Max-Heap, and blocks all further coding requests with `403 LOCKED_OUT`. |
| **FR-P1-05** | **TA User Actions (`APPROVE`, `LOCK`, `UNLOCK`)** | TAs (`ROLE_ADMIN`) can call `POST /admin/users/action` to approve pending students, manually lock a student, or unlock a `LOCKED_OUT` student (clearing `is_screen_locked` and resetting status to `APPROVED`) in $O(1)$ disk seek time. |
| **FR-P1-06** | **Global Read-Only Exam Freeze** | When `workspace_lock_readonly == true`, all student edit, undo, file create/delete, and compile requests are rejected with `403 WORKSPACE_READONLY`, and the student UI displays a read-only banner while preserving read visibility. |

### Pillar 2: Simultaneous Multi-User Coding & Live BST IntelliSense

| ID | Requirement | Acceptance Criteria |
| :--- | :--- | :--- |
| **FR-P2-01** | **N-ary Workspace Directory Explorer** | Workspace folders and `.cpp`/`.h` files persist in `Backend/data/files.bin` and rebuild into an N-ary `FolderNode` tree on startup (seeding default `Backend/workspace_files/hello.cpp` if empty). `GET /api/files/tree` returns Pre-order nested JSON with Post-order rolled-up `total_lines` and `total_bytes` on every folder. |
| **FR-P2-02** | **File Creation & Safe-Delete Guard** | `POST /api/files/create` creates a new folder or `.cpp`/`.h` file inside `Backend/workspace_files/` and appends a `FileRecord` to `files.bin`. `DELETE /api/files/:id` runs **DFS** on the `#include` dependency graph; if any active file includes the target header, deletion is blocked with `409 Conflict` listing exact `blockers`. |
| **FR-P2-03** | **2D Line/Column Buffer & Live Sync** | `GET /api/editor/state?file_id=N` returns monotonic `version`, `lines[]` from the 2D buffer (`std::vector<std::string>`), and active collaborator `cursors[]` (`username`, `row`, `col`). `POST /api/edit` updates the 2D buffer sequentially in the single worker thread, increments `version`, flushes to disk, and updates `size_bytes`/`line_count` in `files.bin` ($O(1)$ seek). |
| **FR-P2-04** | **Live Multi-User Cursors** | `POST /api/cursor` updates `{file_id, row, col, updated_at}` in the Session Hash Table. Teammates viewing the same file see updated remote cursor badges within `1–2 seconds`. |
| **FR-P2-05** | **Per-User LIFO Undo (`POST /api/undo`)** | Each user maintains an isolated `std::stack` of uncommitted edit snapshots. `POST /api/undo` pops only the requesting user's top edit in $O(1)$ without reverting teammates' subsequent work on unrelated lines, returning the updated buffer and incrementing `version`. |
| **FR-P2-06** | **Live BST Prefix IntelliSense** | `GET /api/autocomplete?prefix=<str>` queries an ordered BST (`std::set<std::string>` / `std::map`) populated with C++17 keywords/STL identifiers and parsed workspace symbols using `lower_bound(prefix)` in $O(\log n + k)$. |

### Pillar 3: Bloom Filter Linter, `#include` Graphs & Sandboxed `g++` Compiler

| ID | Requirement | Acceptance Criteria |
| :--- | :--- | :--- |
| **FR-P3-01** | **DFS Circular `#include` Detection** | Before invoking `g++`, `POST /api/compile` runs 3-color **DFS** across workspace `#include "..."` edges. If a cycle exists (e.g., `a.h -> b.h -> a.h`), compilation aborts cleanly with `circular_include: true` and returns the cycle path without spawning `g++`. |
| **FR-P3-02** | **BFS `#include` Blast Radius** | `GET /api/deps/blast-radius?file_id=<id>&hops=<n>` runs level-order **BFS** (`std::queue`) up to `N` hops over reverse `#include` edges to list all `.cpp`/`.h` files impacted by modifying a header. |
| **FR-P3-03** | **Bloom Filter Banned-Token Guard** | `Backend/data/blacklist.bin` stores banned tokens (seeded with `std::stack`, `std::priority_queue`, `<stack>`, `<queue>`, `<sys/socket.h>`, `<netinet/in.h>`, `system(`, `popen(`, `fork(`). When `strict_dsa_linter_enabled == true` (or `enforce_subnet_network_lock == true` for network/process headers), `POST /api/compile` scans code via a `std::bitset<8192>` Bloom Filter (3 hashes) + exact `std::unordered_set` confirmation in $O(1)$ per token, blocking compilation with `linter_blocked: true` and offending line/reason. TAs can view/add/deactivate rules via `/admin/blacklist`. |
| **FR-P3-04** | **Sandboxed `g++` Compiler & Runner** | Copies active workspace files to an isolated temporary compile folder, invokes `g++ -std=c++17` with hard `2s` timeout (and `2s` runtime timeout for the compiled binary with optional `stdin_input`), parses `stderr` (`file:line:col: error: ...`) into structured `{line, col, message}` objects for Monaco markers, and cleans up temp artifacts. |
| **FR-P3-05** | **Call Stack & Variable Watch State** | Execution trace/output populates active debug `call_stack` frames (`std::stack`) and `watch_vars` (`std::unordered_map`) returned in the `POST /api/compile` JSON payload. Successful runs update the user's `passed_tests` / `lines_committed` in `users.bin` and the ordered Scoreboard (`std::set`). |

### Pillar 4: Issues Triage, GitHub Mirroring, Roster Sorting & Audit Chain

| ID | Requirement | Acceptance Criteria |
| :--- | :--- | :--- |
| **FR-P4-01** | **Max-Heap Issues & Proctor Alert Triage** | Open code bugs and automatic violation alerts (`is_proctor_alert = 1`, `severity = 95`) are stored in `Backend/data/issues.bin` and ranked in memory using a Max-Heap (`std::priority_queue`) by `severity` (`1–100`). `GET /api/issues` returns open issues sorted highest-severity-first (filtering out `is_proctor_alert == 1` for students). `POST /api/issues` creates an issue; `POST /api/issues/:id/resolve` closes it in $O(1)$ disk seek time and rebuilds/updates the heap. |
| **FR-P4-02** | **Optional GitHub Issues REST Mirroring** | When `github_sync_and_bots_mode > 0` and both `github_repo_slug` and `github_pat` are set in `config.bin`, creating an issue with `sync_github: true` mirrors the ticket to `https://api.github.com/repos/<owner>/<repo>/issues` and stores the returned `github_issue_number` in `issues.bin`. |
| **FR-P4-03** | **Merge-Sorted TA Roster & File Sort** | `GET /admin/roster?sort_by=<field>&order=<asc|desc>` sorts student records using Merge Sort (`std::stable_sort` / template `mergeSort`) by `username`, `violations`, `lines_committed`, or `passed_tests` in $O(n \log n)$ worst-case time. |
| **FR-P4-04** | **Tamper-Evident Audit Chain** | Every security/proctor lifecycle event (`Registered`, `Login`, `Approved`, `Tab-Switched`, `Locked`, `Unlocked`, `Config-Updated`, `File-Deleted`, `Commit/Compile`) appends a node to `std::list<AuditNode>` with rolling hash `hash(prev_hash + event)` and writes a fixed `AuditRecord` to `Backend/data/audit.bin`. `GET /admin/audit/verify` walks the chain and reports `{ "integrity_valid": true|false, "checked_nodes": N }`. |
| **FR-P4-05** | **Ordered Scoreboard (DSA #13 Buffer)** | Maintains an ordered `std::set<ScoreEntry>` ranking students by `passed_tests DESC`, `lines_committed DESC`, `username ASC`, exposed at `GET /api/leaderboard`. |

### Live Admin Control Panel (`FR-CFG-01`)

All 8 operational controls + network/GitHub settings persist in `Backend/data/config.bin` (`ConfigRecord`) and apply immediately via `GET /admin/config` and `PUT /admin/config` without restarting `codeforge_server`:

| # | Setting Key | Type & Default | Live Runtime Behavior |
| :-: | :--- | :--- | :--- |
| **1** | `require_admin_approval` | `bool` (`true`) | New student logins/registrations start in `PENDING_APPROVAL` lobby until TA clicks Approve. |
| **2** | `strict_screen_lock_mode` | `bool` (`true`) | Enables frontend kiosk fullscreen/blur listeners and backend automatic `LOCKED_OUT` enforcement on `POST /api/violation`. |
| **3** | `enforce_subnet_network_lock` | `bool` (`true`) | Blocks logins outside `allowed_subnet_prefix`, enforces login-bound IP matching, and blocks network headers even if `strict_dsa_linter_enabled` is off. |
| **4** | `workspace_lock_readonly` | `bool` (`false`) | Global "pencils-down" switch rejecting all student edits, undo, file mutations, and compiles (`403 WORKSPACE_READONLY`). |
| **5** | `max_edits_per_window` | `uint32` (`60`) | Maximum mutating/compute actions (`X`) allowed per student inside the rate-limit window before returning `429 Too Many Requests`. |
| **6** | `rate_limit_window_sec` | `uint32` (`60`) | Fixed/sliding window duration (`Y` seconds) for the per-account rate limiter. |
| **7** | `strict_dsa_linter_enabled` | `bool` (`true`) | Enables Bloom Filter blocking of banned STL headers/tokens (`std::stack`, `<queue>`, `system(`, etc.) before `g++` runs. |
| **8** | `github_sync_and_bots_mode` | `uint32` (`1`) | Controls GitHub Issues REST mirroring (`> 0` enabled when PAT/slug configured) and optional Viva demo bot simulation mode. |
| *+* | `allowed_subnet_prefix` | `char[32]` (`"127.0.0."`) | Prefix checked against normalized client IPv4 address when `enforce_subnet_network_lock` is `true`. |
| *+* | `github_repo_slug` | `char[64]` (`""`) | Target `owner/repo` slug for optional GitHub Issues mirroring. |
| *+* | `github_pat` | `char[128]` (`""`) | Write-only Personal Access Token for GitHub API calls (masked in `GET /admin/config` via `has_github_pat: bool`). |

---

## 5. Non-Functional Requirements

| Category | ID | Target / Constraint |
| :--- | :--- | :--- |
| **Latency & Sync** | **NFR-PERF-01** | Collaborative edits and remote cursor updates propagate to connected browsers within **1–2 seconds** via `1s` HTTP polling (`GET /api/editor/state`, `GET /api/auth/me`) without Monaco cursor flicker. |
| **Algorithmic Complexity** | **NFR-PERF-02** | Fixed-size binary record reads/updates execute in **$O(1)$** disk seek (`12 + index * sizeof(Record)`). Hash table lookups & Bloom Filter bit checks run in **$O(1)$** average time; BST prefix autocomplete runs in **$O(\log n + k)$**; Merge Sort runs in **$O(n \log n)$** worst-case; BFS/DFS dependency checks run in **$O(V + E)$**. |
| **Concurrency Safety** | **NFR-CONC-01** | All HTTP requests from `cpp-httplib` threads are serialized through the thread-safe `RequestQueue` (`std::mutex` + `std::condition_variable`) into **one `WorkerEngine` thread**, guaranteeing zero data races and zero deadlocks across all in-memory data structures and `.bin` file I/O. |
| **Compile & Run Safety** | **NFR-SEC-01** | Student compile and execution steps must never exceed **2 seconds** (`timeout 2s`), must run in isolated temporary directories without shell interpolation of user input, and must cap captured `stdout`/`stderr` output (64 KB max) so infinite loops cannot hang the backend. |
| **Persistence & Durability** | **NFR-PERSIST-01** | **0 JSON/CSV/SQL database files on disk.** Killing `codeforge_server` with `Ctrl+C` and restarting must reconstruct 100% of config, users, lock states, directory tree metadata, issues, blacklist rules, audit hash chain, and scoreboard from `Backend/data/*.bin` (`"CFRG"` header validated). |
| **Scale & Demo Capacity** | **NFR-SCALE-01** | Must comfortably handle **30+ concurrent students / simulated lab bots** submitting `1s` polls and edits without queue starvation or rate-limiter false positives on read polls. |
| **Deployment** | **NFR-DEPLOY-01** | Clean 2-Tier Linux compatibility (Tier 1 Nginx/Vite static frontend; Tier 2 CMake C++17 Release binary + `g++` on Ubuntu/WSL/Azure VM). |

---

## 6. Data Structure Curriculum Traceability

| # | Data Structure / Algorithm | Tier | Owner | Product Feature Powered |
| :-: | :--- | :--- | :-: | :--- |
| **1** | **2D Dynamic Array** (`std::vector<std::string>`) | Core | A | Line/column editor buffer (`lines[row][col]`) & `g++` error line indexing |
| **2** | **Stack** (`std::stack`) | Core | A | Per-user LIFO undo history + debugger active Call Stack frames |
| **3** | **Circular / Thread-Safe Request Queue** (`std::queue` + ring/mutex) | Core | A | Serializing multi-threaded `cpp-httplib` HTTP jobs into Single Worker |
| **4** | **N-ary Tree Traversal (Pre & Post-order)** | Core | A | Workspace Explorer hierarchy (Pre-order) + folder byte/line rollups (Post-order) |
| **5** | **Binary Search Tree (BST)** (`std::set` / `std::map`) | Core | A | Live C++ prefix IntelliSense via `lower_bound(prefix)` |
| **6** | **Breadth-First Search (BFS)** (`std::queue`) | Core | A | Header `#include` N-hop recompilation blast-radius analysis |
| **7** | **Depth-First Search (DFS)** (`std::stack` / 3-color) | Core | A | Circular `#include` detection before `g++` & Safe-Delete header blocker check |
| **8** | **Hash Table** (`std::unordered_map`) | Core | B | Session tokens, approval/lock states, live cursors, rate limits & watch variables |
| **9** | **Doubly Linked List** (`std::list`) | Core | B | Tamper-evident rolling-hash proctor & commit audit chain (`audit.bin`) |
| **10** | **Max-Heap** (`std::priority_queue`) | Core | B | Severity-ranked (`1–100`) bug issues & TA violation alert triage (`issues.bin`) |
| **11** | **Merge Sort** (`std::stable_sort` / template `mergeSort`) | Core | B | Deterministic $O(n \log n)$ TA roster & workspace explorer sorting |
| **12** | **Bloom Filter** (`std::bitset<8192>` + 3 hashes + `unordered_set`) | Core | B | $O(1)$ pre-screen of banned STL/network/process tokens (`blacklist.bin`) |
| **13** | **Ordered Tree (`std::set`) Leaderboard** | Buffer | B | Live student ranking by `passed_tests` and `lines_committed` |
| **14** | **Skip List** (`edits.log` + `edits.idx`) | Optional | Stretch | Time-travel debugger playback slider & optional `gdb -batch` line trace |
| **15** | **Huffman Coding** (`snapshots.huff`) | Optional | Stretch | Bit-packed submission archive compression & live restore |

---

## 7. Scope Boundaries & MoSCoW Prioritization

### Must Have (MVP — Phases 0–6)
- Single-worker `RequestQueue` + `WorkerEngine` + `cpp-httplib` CORS JSON API.
- Full `"CFRG"` binary persistence engine (`config.bin`, `users.bin`, `files.bin`, `issues.bin`, `blacklist.bin`, `audit.bin`) with $O(1)$ fixed-record seeks.
- Auth (`register`, `login`, `logout`, `me`), salted password hashing, `PENDING_APPROVAL` lobby, `LOCKED_OUT` red-screen enforcement, subnet check, and per-account rate limiter.
- Multi-user 2D buffer, live cursors (`1s` poll), per-user Undo stack, N-ary directory tree, BST IntelliSense, BFS blast-radius, DFS circular-include & safe-delete guard.
- Bloom Filter linter + sandboxed `timeout 2s g++` wrapper with error parsing and call-stack/watch extraction.
- Max-Heap issues/alerts, Merge-sorted TA roster, tamper-evident audit chain verification, live 8-setting Admin Config panel, and Scoreboard (#13).
- React + Tailwind + Monaco frontend implementing Student IDE Workbench, Fullscreen Kiosk Lockout, and TA Control Center.

### Should Have (High Value within Phases 4–6)
- Optional GitHub Issues REST API mirroring when `github_pat` and `github_repo_slug` are configured.
- Simulated bot load script / mode (`github_sync_and_bots_mode`) demonstrating 15–30 active cursors & edits during Viva demo.
- Two-Tier Azure VM deployment scripts/systemd service instructions.

### Could Have (Phase 7 Stretch — Only After Phases 1–6 Pass 100%)
- **#14 Skip List** time-travel playback slider (`edits.log` + `edits.idx`) with `gdb -batch` trace injection.
- **#15 Huffman Coding** submission compression (`snapshots.huff`) with live compression ratio UI badge.

### Won't Have (Explicitly Out of Scope)
- WebSockets or Socket.IO (explicitly replaced by lightweight `1s` HTTP polling over `cpp-httplib`).
- SQL databases (`SQLite`, `PostgreSQL`) or JSON/CSV database files on disk.
- Non-C++ compilers (Python, Java, JS execution) or multi-container Kubernetes orchestration.
- Real OS-level kernel hypervisor virtualization beyond Linux `timeout` / `ulimit` / non-privileged execution isolation.

---

## 8. Release Milestones & Viva Demo Acceptance Scenarios

| Milestone | Scope | Exit Gate |
| :--- | :--- | :--- |
| **M1 (Phases 0–1)** | Repo, CMake build, Single-Worker pipeline, `"CFRG"` Binary Manager, Config, Auth & Rate Limiter | `GET /api/ping` live; student saved in `users.bin` survives server restart; 4th rapid mutating call returns `429` when limit is `3`. |
| **M2 (Phase 2)** | 2D Editor Buffer, Per-User Undo, N-ary Directory Tree, Cursors, Lockout & Audit Chain | Two students edit `hello.cpp`; Student A undoes only their edit; `POST /api/violation` locks Student A (`403`) until TA unlocks; `GET /admin/audit/verify` returns `integrity_valid: true`. |
| **M3 (Phase 3)** | Bloom Filter Linter, Sandboxed `g++`, BST Autocomplete, BFS/DFS `#include` Graphs | `#include <stack>` blocked when linter ON and allowed when OFF; `a.h <-> b.h` caught by DFS; `vec` autocomplete returns `std::vector`; `while(1){}` times out at 2s. |
| **M4 (Phase 4)** | Max-Heap Issues, GitHub Sync, Merge Sort Roster, Ordered Leaderboard & Bot Mode | Violation (`severity: 95`) ranks above bug (`30`) at index `0`; Merge Sort orders roster accurately; bot load simulates 15–30 users. |
| **M5 (Phases 5–6)** | React + Monaco Web IDE, Security Audit & 2-Tier Azure Deployment | End-to-end 2-browser-window Viva rehearsal passes + `Ctrl+C` reboot persistence check recovers 100% state with zero JSON/SQL files on disk. |
