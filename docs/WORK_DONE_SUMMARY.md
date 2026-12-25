# CodeForge — Summary of Work Completed Through Phase 2

> **Project:** CodeForge (Collaborative & Exam-Proctored C++17 Browser IDE)  
> **Team:** Person A — Abdullah Saeed (`BSCS25067`) · Person B — Aashir Khan (`BSCS25079`)  
> **Branch:** `phase2-person-b` (branched from `main` at `596f987`)  
> **Status:** **Phases 0, 1, and 2 Complete** (Backend C++17 server + automated Phase 1 & Phase 2 tests passing)

---

## 1. Executive Summary & Architecture

CodeForge is built around a **Single-Worker Serialized C++17 Backend** (`Backend/`) using `cpp-httplib` for HTTP ingress, `nlohmann/json` for HTTP/JSON payloads, CMake for builds, and a custom `"CFRG"` fixed-size binary record storage format on disk (`Backend/data/*.bin`) with zero JSON/SQL database files.

```text
HTTP Client (Browser / Test Client)
   │  JSON + Bearer / X-Session-Token
   ▼
cpp-httplib Server (http_routes.hpp)
   │  Validates JSON, extracts IP & auth token, enforces 1 MB payload cap & 512-job queue cap
   ▼
Thread-Safe RequestQueue (std::queue + std::mutex + std::condition_variable)
   │  Blocking pop() on 1 dedicated WorkerEngine thread
   ▼
Single WorkerEngine Thread (worker_engine.hpp + worker_handlers.hpp)
   ├── Person B: SessionManager, ConfigManager, AuditChain, BinaryManager ("CFRG")
   └── Person A: DirectoryTree, EditorBufferManager
```

Because **only `RequestQueue` is multi-threaded** and all handlers execute sequentially on the single `WorkerEngine` thread, every domain data structure (`std::unordered_map`, `std::list`, `std::vector`, `std::stack`, N-ary tree) and all binary disk seeks execute without locks or data races.

---

## 2. Phase-by-Phase Work Completed

### Phase 0: Environment, Build System & Specifications
- **CMake + C++17 Toolchain (`Backend/CMakeLists.txt`):** Configured C++17 (`Threads::Threads`, `httplib.h`, `json.hpp`) building `codeforge_server`, `test_phase1_storage_auth`, and `test_phase2_proctoring_audit`.
- **Full Documentation Suite (`docs/`):** Authored [PRD.md](./PRD.md), [DESIGN_DOC.md](./DESIGN_DOC.md), [API_CONTRACT.md](./API_CONTRACT.md), [SECURITY_AND_ACCESS.md](./SECURITY_AND_ACCESS.md), [FRONTEND_SPEC.md](./FRONTEND_SPEC.md), and [checklist.md](./checklist.md).
- **Shared Packed Binary Schema (`Backend/include/common/binary_records.hpp`):** Defined `#pragma pack(push, 1)` records with compile-time `static_assert` size checks (`CFRGHeader` = 12 B, `ConfigRecord` = 241 B, `UserRecord` = 162 B, `FileRecord` = 282 B, `IssueRecord` = 435 B, `BlacklistRecord` = 197 B, `AuditRecord` = 390 B).

### Phase 1: HTTP Pipeline, `"CFRG"` Binary Storage, Config & Core Auth
- **Person A (`Backend/include/core/`):**
  - `request_queue.hpp`: Thread-safe `RequestQueue` (DSA #3) with bounded capacity (`512` jobs -> `503 SERVER_BUSY`), `RequestJob` metadata (`httpMethod`, `clientIp`, `authToken`, `pathParams`, `responded` guard), and `replyJson` / `replyError` helpers.
  - `worker_engine.hpp`: Single background worker thread dispatching `job->action` to registered handlers with `404`/`500` JSON safety nets and `responded` exception guards.
  - `http_routes.hpp` & `src/main.cpp`: CORS middleware, `OPTIONS .*` (`204`), `1 MB` max payload, trusted proxy IP extraction (`CODEFORGE_TRUSTED_PROXY_IP`), and `GET /api/ping`.
- **Person B (`Backend/include/storage/` & `Backend/include/proctoring/`):**
  - `storage/binary_manager.hpp`: Generic `"CFRG"` binary I/O engine (`initOrLoadHeader`, `appendRecord<T>`, `readRecordAt<T>`, `updateRecordAt<T>` seeking directly to `12 + index * sizeof(T)` in $O(1)$, `readAllRecords<T>`, safe fixed-string helpers, and `chmod 600` private permissions).
  - `proctoring/config_manager.hpp`: Persists all 8 live control-panel settings + `allowed_subnet_prefix`, `github_repo_slug`, and `github_pat` in `config.bin`, exposing `GET /admin/config` (masking PAT via `has_github_pat`) and `PUT /admin/config`.
  - `proctoring/crypto_utils.hpp`: Salted SHA-256 password hashing, constant-time digest verification, and CSPRNG bearer token generation (`tok_<64 hex>`).
  - `proctoring/session_manager.hpp`: Seeds `admin` (`ROLE_ADMIN`) on first boot, forces `ROLE_STUDENT` on public registration, normalizes `::ffff:`/`::1` IPs, enforces `allowed_subnet_prefix` and `bound_ip`, implements `POST /api/auth/register`, `POST /api/auth/login`, `POST /api/auth/logout`, `GET /api/auth/me`, and mutating-only per-user / per-IP rate limiting (`429 RATE_LIMITED`).

### Phase 2: Collaborative Editor, Directory Tree, Proctoring Lockout, Cursors & Audit Chain
- **Person A (`Backend/include/editor/`):**
  - `editor/directory_tree.hpp`: Reconstructs N-ary folder/file tree from `files.bin` (seeding `workspace/` and `hello.cpp`), implements **Post-order** (`postOrderComputeTotals`) byte/line rollups and **Pre-order** (`preOrderToJson`) JSON tree serialization (DSA #4), plus filename/extension allowlists and `weakly_canonical` path-traversal protection in `POST /api/files/create`.
  - `editor/editor_buffer.hpp`: 2D line buffer (`std::vector<std::string>`, DSA #1) and per-user/per-file undo stack (`std::stack<EditDelta>`, DSA #2 partial), wiring `GET /api/editor/state`, `POST /api/edit` (`REPLACE_FILE_LINES`, `SET_LINE`, `INSERT_LINE`, `DELETE_LINE`), and `POST /api/undo`.
- **Person B (`Backend/include/editor/directory_tree.hpp`, `proctoring/`, `core/worker_handlers.hpp`):**
  - **`files.bin` O(1) Soft-Delete & Write-First Helpers (`directory_tree.hpp`):** Added `softDeleteEntry(fileId, errorMessage)` rejecting root (`0`), missing IDs, already-deleted entries, and non-empty folders before setting `is_deleted = 1` at `12 + file_id * 282` via `updateRecordAt<FileRecord>` and rebuilding the tree only after disk write succeeds. Updated `updateFileStats` to use the same write-first order.
  - **Live Proctoring Lockout & Admin User Actions (`session_manager.hpp`):**
    - `POST /api/violation` (`PROCTOR_VIOLATION`): Accepts `TAB_SWITCH`, `WINDOW_BLUR`, `FULLSCREEN_EXIT`, `SUBNET_MISMATCH`, `OTHER` (with optional `file_id`); increments `violation_count`, locks student (`STATUS_LOCKED_OUT`, `is_screen_locked = 1`) when `strict_screen_lock_mode` is enabled, clears active cursor, and persists to `users.bin` in $O(1)$.
    - `POST /admin/users/action` (`ADMIN_USER_ACTION`): Admin-only `APPROVE`, `LOCK`, and `UNLOCK` in $O(1)$, enforcing state-machine rules (`APPROVE` rejects locked students with `400 VALIDATION_ERROR`; only `UNLOCK` clears a lockout; admin accounts cannot be modified) and preserving `violation_count`.
  - **Live Multi-User Cursors (`session_manager.hpp`, `worker_handlers.hpp`):**
    - `POST /api/cursor` (`EDITOR_CURSOR`): Rate-limit-exempt cursor upsert (`file_id`, `row`, `col`) validated against active non-folder files.
    - `getActiveCursorsForFile(fileId, staleAfterSec = 30)`: Injected into `GET /api/editor/state`, sorted by `username`, automatically filtering out expired (`> 30s`), logged-out, or locked-out users.
  - **Worker Policy Middleware Hardening (`session_manager.hpp`):**
    - Extracted `enforceStudentSubnetPolicy` and applied it consistently across `authorize()` (including `ANY_AUTHENTICATED`) and `GET /api/auth/me` (`handleMe`).
    - Fail-closed IP mismatch handling: updates in-memory lock state even if disk write fails, logs `VIOLATION_SUBNET` once per lockout transition (avoiding poll spam), and returns `403 SUBNET_BLOCKED`.
    - Enforces `401 UNAUTHORIZED`, `403 FORBIDDEN_ROLE`, `403 PENDING_APPROVAL`, `403 LOCKED_OUT`, `403 WORKSPACE_READONLY`, and `429 RATE_LIMITED` (`ADMIN_ONLY` bypasses read-only freeze and rate limits).
  - **DSA #9 Tamper-Evident Audit Chain (`proctoring/audit_chain.hpp`):**
    - Backed by `std::list<AuditRecord>` and `Backend/data/audit.bin` (390-byte packed nodes).
    - Computes `curr_hash = SHA256_HEX(prev_hash|event_id|timestamp_epoch|actor|event_type|details)` over canonical zero-padded fixed strings starting from a 64-`'0'` genesis hash.
    - `verifyIntegrity()` validates the on-disk CFRG header, exact file size (`12 + N * 390`), sequential `event_id`, canonical null-padding bytes, hash links, recomputed digests, and consistency with the live in-memory `std::list` (catching single-byte tampering as well as live file truncation/rollback to an earlier valid prefix).
    - Wired `GET /admin/audit` (`ADMIN_AUDIT_GET`) and `GET /admin/audit/verify` (`ADMIN_AUDIT_VERIFY`) and hooked lifecycle logging (`AUTH_REGISTER`, `AUTH_LOGIN`, `AUTH_LOGOUT`, `USER_APPROVED`, `USER_LOCKED`, `USER_UNLOCKED`, `VIOLATION_TAB`, `VIOLATION_FULLSCREEN`, `VIOLATION_SUBNET`, `VIOLATION_OTHER`, `CONFIG_UPDATED`, `FILE_CREATED`) while excluding passwords, password hashes, tokens, and `github_pat` values.
  - **Shared Worker Registration (`core/worker_handlers.hpp`):** Extracted `registerWorkerHandlers(...)` from `Backend/src/main.cpp` so the production server and integration test suite execute identical handler wiring.

---

## 3. Data Structures & Binary Files Delivered So Far

| DSA # | Structure / Algorithm | Location | Complexity | Purpose |
| :---: | :--- | :--- | :--- | :--- |
| **1** | **2D Dynamic Array** (`std::vector<std::string>`) | `editor_buffer.hpp` | $O(1)$ line/col lookup | In-memory file line buffers |
| **2** | **Stack** (`std::stack<EditDelta>`) | `editor_buffer.hpp` | $O(1)$ push/pop | Per-user/per-file undo *(Debugger Call Stack in Phase 3)* |
| **3** | **Thread-Safe Queue** (`std::queue` + `mutex` + `cv`) | `request_queue.hpp` | $O(1)$ enqueue/dequeue | Serializes concurrent HTTP requests to 1 worker |
| **4** | **N-ary Tree (Pre/Post-order)** | `directory_tree.hpp` | $O(N)$ traversal / $O(1)$ record lookup | Explorer tree JSON + byte/line folder rollups |
| **8** | **Hash Table** (`std::unordered_map`) | `session_manager.hpp` | $O(1)$ avg | Bearer sessions, username index, cursors, rate windows *(Watch map in Phase 3)* |
| **9** | **Doubly Linked List** (`std::list<AuditRecord>`) | `audit_chain.hpp` | $O(1)$ tail append / $O(N)$ verify | Tamper-evident SHA-256 proctoring & lifecycle log |

**Active `"CFRG"` Binary Files (`Backend/data/`):**
- `config.bin` (`ConfigRecord`, 241 bytes) — 8 live exam settings + subnet prefix + GitHub fields
- `users.bin` (`UserRecord`, 162 bytes) — Accounts, salted SHA-256 hashes, approval/lock flags, `bound_ip`, `violation_count`, scores
- `files.bin` (`FileRecord`, 282 bytes) — Workspace folder/file hierarchy, stats, and soft-delete tombstones
- `audit.bin` (`AuditRecord`, 390 bytes) — SHA-256 hash-chained audit trail

---

## 4. Active HTTP API Endpoints (17 Routes)

| Method & Path | Worker Action | Auth / Policy | Rate Limited |
| :--- | :--- | :--- | :---: |
| `GET /api/ping` | `PING` | Public | No |
| `POST /api/auth/register` | `AUTH_REGISTER` | Public (subnet + auth throttle; forces `ROLE_STUDENT`) | Auth IP |
| `POST /api/auth/login` | `AUTH_LOGIN` | Public (subnet + student auth throttle; binds `bound_ip`) | Auth IP (student) |
| `POST /api/auth/logout` | `AUTH_LOGOUT` | `ANY_AUTHENTICATED` | No |
| `GET /api/auth/me` | `AUTH_ME` | `ANY_AUTHENTICATED` + student subnet pinning | No |
| `POST /api/violation` | `PROCTOR_VIOLATION` | `ANY_AUTHENTICATED` + student subnet pinning | No |
| `GET /api/files/tree` | `FILES_TREE` | `APPROVED_READ` | No |
| `POST /api/files/create` | `FILES_CREATE` | `APPROVED_MUTATE` (blocks `WORKSPACE_READONLY`) | Yes (student) |
| `GET /api/editor/state` | `EDITOR_STATE` | `APPROVED_READ` (injects active cursors) | No |
| `POST /api/edit` | `EDITOR_EDIT` | `APPROVED_MUTATE` (blocks `WORKSPACE_READONLY`) | Yes (student) |
| `POST /api/cursor` | `EDITOR_CURSOR` | `APPROVED_READ` | No |
| `POST /api/undo` | `EDITOR_UNDO` | `APPROVED_MUTATE` (blocks `WORKSPACE_READONLY`) | Yes (student) |
| `GET /admin/config` | `ADMIN_CONFIG_GET` | `ADMIN_ONLY` | No |
| `PUT /admin/config` | `ADMIN_CONFIG_PUT` | `ADMIN_ONLY` | No |
| `POST /admin/users/action` | `ADMIN_USER_ACTION` | `ADMIN_ONLY` | No |
| `GET /admin/audit` | `ADMIN_AUDIT_GET` | `ADMIN_ONLY` | No |
| `GET /admin/audit/verify` | `ADMIN_AUDIT_VERIFY` | `ADMIN_ONLY` | No |

*(Plus `OPTIONS .*` returning `204 No Content` for CORS preflight.)*

---

## 5. Verification & Test Results

Both C++ test targets were configured, compiled cleanly with CMake (`cmake -S Backend -B Backend/build && cmake --build Backend/build -j`), and executed with exit code `0`:

1. **`./Backend/build/test_phase1_storage_auth`** — **PASSED** (`All Phase 1 storage, crypto, config, auth, and worker tests PASSED.`):
   - Verifies `"CFRG"` header validation, $O(1)$ record read/update/append, `ConfigManager` PAT masking and persistence, `SessionManager` forced-student registration, IPv4-mapped IPv6 normalization, subnet locks, `PENDING_APPROVAL` gating, mutating-only rate limiting, and `RequestQueue` + `WorkerEngine` concurrency.
2. **`./Backend/build/test_phase2_proctoring_audit`** — **PASSED** (`Phase 2 persistence, editor, cursor, lockout, policy, and audit tests PASSED.` and `Phase 2 live HTTP round-trip test PASSED.`):
   - **`files.bin` persistence:** Folder/file creation, stats updates on edit/undo, root/non-empty-folder delete rejection, $O(1)$ `softDeleteEntry`, `404` on deleted file access, and reload persistence.
   - **Multi-user editor & undo:** Student B + Student A edits on `hello.cpp` with `EDITOR_UNDO` reverting only Student A's edit.
   - **Live cursors:** `EDITOR_CURSOR` upsert, file switching, `EDITOR_STATE` sorted cursor array, cursor removal on logout and lockout.
   - **Lockout & admin actions:** `PROCTOR_VIOLATION` (`403 LOCKED_OUT` on subsequent edits with unchanged file content — `SEC-02`), lock/count persistence across `SessionManager` reload, `APPROVE` rejected on locked accounts (`400 VALIDATION_ERROR`), `UNLOCK` restoring access while preserving `violation_count`.
   - **Policy middleware:** `PENDING_APPROVAL`, `SUBNET_BLOCKED` on changed IP (including `GET /api/auth/me`), `WORKSPACE_READONLY` with admin bypass, `429 RATE_LIMITED` (`SEC-06`), and `403 FORBIDDEN_ROLE`.
   - **Audit chain (`std::list` + SHA-256):** Lifecycle event logging, secret exclusion (no passwords, hashes, tokens, or PATs), `GET /admin/audit/verify` across reload, single-byte disk tamper detection (`SEC-08`) returning exact `tampered_event_id`, and live disk truncation/rollback detection.
   - **Live HTTP round-trip:** Full `httplib::Server` + `setupRoutes` + `RequestQueue` + `WorkerEngine` + `httplib::Client` over loopback TCP exercising all Phase 2 flows end-to-end.

---

## 6. Teammate Integration Notes (Person A `editor_buffer.hpp`) — Resolved

Both Phase 2 code-review findings in Person A's [`Backend/include/editor/editor_buffer.hpp`](../Backend/include/editor/editor_buffer.hpp) have been resolved and verified by automated regression tests in [`Backend/tests/test_phase2_proctoring_audit.cpp`](../Backend/tests/test_phase2_proctoring_audit.cpp):
1. **Out-of-order concurrent undo (`testOutOfOrderConcurrentUndo`):** `EditDelta` now stores line-range diffs (`{fileId, startRow, removedLines, insertedCount}`) computed explicitly for `SET_LINE`/`INSERT_LINE`/`DELETE_LINE` and via common-prefix/suffix diff (`computeLineDelta`) for `REPLACE_FILE_LINES`. When one collaborator edits or undoes lines (`lineDelta != 0`), `adjustOtherUsersStacks` shifts other users' pending `startRow` offsets, and stacks are bounded to `MAX_UNDO_DEPTH = 50` entries (`pushBounded`). Undoing Student A's edit no longer overwrites Student B's subsequent edits on other lines.
2. **Write-first persistence & rollback (`testEditorWriteFirstAtomicity`):** `EditorBufferManager::applyEdit` and `undoLastEdit` now execute `flushLinesToDisk(...)` (which writes the workspace file and calls `DirectoryTree::updateFileStats(...)` — rolling back the file contents if `files.bin` fails) **before** mutating `_buffers`, incrementing `version`, or pushing/popping `_undoStacks`. On any I/O failure (`500 INTERNAL_ERROR`), RAM, `version`, and undo stacks remain completely consistent with disk.

---

## 7. Branch Commit History (`phase2-person-b`) & Next Steps

Per-task commits on `phase2-person-b`:
- `e00b722` — `feat(storage): add O(1) files.bin soft-delete and write-first persistence helpers`
- `aca4aea` — `feat(proctoring): add lockout violations, admin user actions, and live cursors`
- `7d48b48` — `feat(audit): implement tamper-evident std::list SHA-256 audit chain`
- `56f4055` — `test(phase2): add proctoring/audit suite, review fixes, and checklist sign-off`

**Upcoming Milestones:**
- **Phase 3:** Bloom Filter Banned-Token Guard (`linter_guard.hpp` + `blacklist.bin`, Person B), Sandboxed `g++` Runner (`gpp_runner.hpp`), BST Live IntelliSense (`intellisense_bst.hpp`), and `#include` BFS/DFS Graphs + `DELETE /api/files/:id` (`dependency_graph.hpp`, Person A).
- **Phase 4:** Max-Heap Issue & Proctor Alert Triage (`issue_triage.hpp` + `issues.bin` + GitHub Sync), Merge Sort TA Roster (`roster_sorter.hpp`), Ordered Tree Scoreboard (`leaderboard.hpp`), and Bot Load mode.
- **Phase 5 & 6:** React + TypeScript + Tailwind + Monaco Web IDE (`Frontend/`), Security Verification Matrix (`SEC-01..08`), and Azure 2-Tier Deployment.
