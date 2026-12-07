# CodeForge — Shared REST API Contract (`API_CONTRACT.md`)

> **Transport Rule:** All HTTP request and response bodies use `application/json` (parsed and serialized via `nlohmann/json` in C++; never persisted to disk as JSON).  
> **Default Base URL:** `http://localhost:8080` (configurable via `VITE_API_BASE_URL` on the Frontend).  
> **Companion Docs:** [PRD](./PRD.md) · [Design Doc](./DESIGN_DOC.md) · [Security & Access](./SECURITY_AND_ACCESS.md) · [Frontend Spec](./FRONTEND_SPEC.md) · [Checklist](./checklist.md)

---

## 1. Global Conventions, CORS, Auth Headers & Error Envelope

### Headers & CORS
- **Authentication Header:** Every protected endpoint requires either:
  - `Authorization: Bearer <token>` *(preferred)*, or
  - `X-Session-Token: <token>`
- **CORS Headers (Set Globally in `Backend/include/core/http_routes.hpp`):**
  - `Access-Control-Allow-Origin: *` *(Development; restrict to Tier 1 origin in Production)*
  - `Access-Control-Allow-Methods: GET, POST, PUT, DELETE, OPTIONS`
  - `Access-Control-Allow-Headers: Content-Type, Authorization, X-Session-Token`
  - Preflight `OPTIONS .*` returns `204 No Content`.

### Standard Error Response Envelope
Every non-2xx JSON response follows a consistent structure (`400` invalid JSON in `http_routes.hpp` may omit `code`, while worker handlers always include `code`):

```json
{
  "ok": false,
  "error": "Human-readable explanation of failure",
  "code": "LOCKED_OUT"
}
```

### Canonical HTTP Status Codes & Machine `code` Values

| HTTP Status | `code` | Meaning & Worker Guard Trigger |
| :---: | :--- | :--- |
| `400` | `INVALID_JSON` / `VALIDATION_ERROR` | Malformed JSON body, missing required fields, or invalid path/query param. |
| `401` | `UNAUTHORIZED` | Missing, expired, or unrecognized session token, or invalid login credentials. |
| `403` | `PENDING_APPROVAL` | Student account is waiting for TA approval (`approval_status == 0`). |
| `403` | `LOCKED_OUT` | Student account is locked (`approval_status == 2` or `is_screen_locked == 1`). |
| `403` | `SUBNET_BLOCKED` | IP falls outside `allowed_subnet_prefix` or changed mid-session while `enforce_subnet_network_lock` is `true`. |
| `403` | `WORKSPACE_READONLY` | Global `workspace_lock_readonly == true` ("pencils-down" freeze active). |
| `403` | `FORBIDDEN_ROLE` | Student attempted a `ROLE_ADMIN` endpoint (`/admin/*` or `/api/issues/:id/resolve`). |
| `404` | `NOT_FOUND` | Unknown action, user, file, issue, or blacklist token ID. |
| `409` | `CONFLICT` / `DELETE_BLOCKED` | Username/file already exists, or DFS safe-delete blocked file removal due to active `#include`. |
| `429` | `RATE_LIMITED` | User exceeded `max_edits_per_window` (`X`) within `rate_limit_window_sec` (`Y`). |
| `500` | `INTERNAL_ERROR` | Unexpected worker exception. |
| `503` | `SERVER_SHUTTING_DOWN` / `SERVER_BUSY` | Request queue stopped or full. |

### Rate-Limiter Scope (`max_edits_per_window` per `rate_limit_window_sec`)
To prevent false-positive `429` errors during normal `1s` collaborative polling:
- **Rate-Limited (Mutating / Compute / Auth):** `POST /api/auth/register`, `POST /api/auth/login`, `POST /api/files/create`, `DELETE /api/files/:id`, `POST /api/edit`, `POST /api/undo`, `POST /api/compile`, `POST /api/issues`.
- **Exempt (Polling & Lightweight Read/Cursor):** `GET /api/ping`, `GET /api/auth/me`, `POST /api/violation`, `GET /api/files/tree`, `GET /api/deps/blast-radius`, `GET /api/editor/state`, `POST /api/cursor`, `GET /api/autocomplete`, `GET /api/issues`, `GET /api/leaderboard`, and all `ROLE_ADMIN` endpoints (`/admin/*`).

---

## 2. Master Endpoint-to-Worker `RequestJob::action` Registry

Every HTTP route in `http_routes.hpp` dispatches a `RequestJob` with the exact `action` string below to `WorkerEngine`:

| HTTP Method & Path | `RequestJob::action` | Auth & Guard Tier | Owner |
| :--- | :--- | :--- | :---: |
| `GET /api/ping` | `"PING"` | Public (Implemented) | A |
| `POST /api/auth/register` | `"AUTH_REGISTER"` | Public (Rate-limited) | B |
| `POST /api/auth/login` | `"AUTH_LOGIN"` | Public (Rate-limited + Subnet check) | B |
| `POST /api/auth/logout` | `"AUTH_LOGOUT"` | Any Authenticated User | B |
| `GET /api/auth/me` | `"AUTH_ME"` | Any Authenticated User | B |
| `POST /api/violation` | `"PROCTOR_VIOLATION"` | Authenticated Student (even if Pending/Locked) | B |
| `GET /api/files/tree` | `"FILES_TREE"` | Approved Student or Admin | A |
| `POST /api/files/create` | `"FILES_CREATE"` | Approved Student (Not Read-Only) or Admin | A |
| `DELETE /api/files/:id` | `"FILES_DELETE"` | Approved Student (Not Read-Only) or Admin | A |
| `GET /api/deps/blast-radius` | `"DEPS_BLAST_RADIUS"` | Approved Student or Admin | A |
| `GET /api/editor/state` | `"EDITOR_STATE"` | Approved Student or Admin | A |
| `POST /api/edit` | `"EDITOR_EDIT"` | Approved Student (Not Read-Only) or Admin | A |
| `POST /api/cursor` | `"EDITOR_CURSOR"` | Approved Student or Admin | A |
| `POST /api/undo` | `"EDITOR_UNDO"` | Approved Student (Not Read-Only) or Admin | A |
| `GET /api/autocomplete` | `"EDITOR_AUTOCOMPLETE"` | Approved Student or Admin | A |
| `POST /api/compile` | `"COMPILER_RUN"` | Approved Student (Not Read-Only) or Admin | A + B |
| `GET /api/issues` | `"ISSUES_LIST"` | Approved Student or Admin | B |
| `POST /api/issues` | `"ISSUES_CREATE"` | Approved Student or Admin | B |
| `POST /api/issues/:id/resolve` | `"ISSUES_RESOLVE"` | `ROLE_ADMIN` Only | B |
| `GET /api/leaderboard` | `"LEADERBOARD_GET"` | Approved Student or Admin | B |
| `GET /admin/config` | `"ADMIN_CONFIG_GET"` | `ROLE_ADMIN` Only | B |
| `PUT /admin/config` | `"ADMIN_CONFIG_PUT"` | `ROLE_ADMIN` Only | B |
| `GET /admin/roster` | `"ADMIN_ROSTER_GET"` | `ROLE_ADMIN` Only | B |
| `POST /admin/users/action` | `"ADMIN_USER_ACTION"` | `ROLE_ADMIN` Only | B |
| `GET /admin/audit` | `"ADMIN_AUDIT_GET"` | `ROLE_ADMIN` Only | B |
| `GET /admin/audit/verify` | `"ADMIN_AUDIT_VERIFY"` | `ROLE_ADMIN` Only | B |
| `GET /admin/blacklist` | `"ADMIN_BLACKLIST_GET"` | `ROLE_ADMIN` Only | B |
| `POST /admin/blacklist` | `"ADMIN_BLACKLIST_ADD"` | `ROLE_ADMIN` Only | B |
| `DELETE /admin/blacklist/:id` | `"ADMIN_BLACKLIST_DELETE"` | `ROLE_ADMIN` Only | B |

---

## 3. System Endpoint

### `GET /api/ping` *(Implemented in `Backend/src/main.cpp`)*
- **Action:** `"PING"` | **Auth:** Public
- **Response (`200 OK`):**
  ```json
  { "status": "alive" }
  ```

---

## 4. Auth, Proctoring & Live Admin Config (Person B)

### `POST /api/auth/register`
- **Action:** `"AUTH_REGISTER"` | **Auth:** Public (Rate-limited)
- **Notes:** Public registration **always** assigns `role = "student"` (`ROLE_STUDENT`) regardless of any `role` field in the request body. When `require_admin_approval == true`, sets `approval_status = "PENDING_APPROVAL"`; otherwise `"APPROVED"`. Enforces `allowed_subnet_prefix` if `enforce_subnet_network_lock == true`.
- **Request:**
  ```json
  { "username": "BSCS25067", "password": "secret" }
  ```
- **Response (`201 Created` or `200 OK`):**
  ```json
  {
    "ok": true,
    "token": "tok_9f8a7b6c5d4e3f2a1b0c9d8e7f6a5b4c...",
    "user": {
      "user_id": 1,
      "username": "BSCS25067",
      "role": "student",
      "approval_status": "PENDING_APPROVAL",
      "is_screen_locked": false,
      "violation_count": 0,
      "passed_tests": 0,
      "lines_committed": 0
    }
  }
  ```
- **Errors:** `400 VALIDATION_ERROR` (empty/invalid username or password), `403 SUBNET_BLOCKED`, `409 CONFLICT` (username already exists), `429 RATE_LIMITED`.

### `POST /api/auth/login`
- **Action:** `"AUTH_LOGIN"` | **Auth:** Public (Rate-limited)
- **Notes:** Verifies salted password hash, checks `allowed_subnet_prefix` for students when `enforce_subnet_network_lock == true`, binds client IP to `bound_ip`, and returns current `approval_status` (`PENDING_APPROVAL` | `APPROVED` | `LOCKED_OUT`).
- **Request:**
  ```json
  { "username": "BSCS25067", "password": "secret" }
  ```
- **Response (`200 OK`):**
  ```json
  {
    "ok": true,
    "token": "tok_9f8a7b6c5d4e3f2a1b0c9d8e7f6a5b4c...",
    "user": {
      "user_id": 1,
      "username": "BSCS25067",
      "role": "student",
      "approval_status": "APPROVED",
      "is_screen_locked": false,
      "violation_count": 0,
      "passed_tests": 2,
      "lines_committed": 48
    }
  }
  ```
- **Errors:** `401 UNAUTHORIZED` (bad credentials), `403 SUBNET_BLOCKED`, `429 RATE_LIMITED`.

### `POST /api/auth/logout`
- **Action:** `"AUTH_LOGOUT"` | **Auth:** Any Authenticated User
- **Request:** `{}`
- **Response (`200 OK`):**
  ```json
  { "ok": true }
  ```

### `GET /api/auth/me` *(Polled every 1s in Waiting Lobby & Exam Mode)*
- **Action:** `"AUTH_ME"` | **Auth:** Any Authenticated User | **Rate Limit:** Exempt
- **Response (`200 OK`):**
  ```json
  {
    "ok": true,
    "user": {
      "user_id": 1,
      "username": "BSCS25067",
      "role": "student",
      "approval_status": "APPROVED",
      "is_screen_locked": false,
      "violation_count": 0,
      "passed_tests": 2,
      "lines_committed": 48
    },
    "policy": {
      "workspace_lock_readonly": false,
      "strict_screen_lock_mode": true,
      "strict_dsa_linter_enabled": true
    }
  }
  ```

### `POST /api/violation` *(Fired immediately on `visibilitychange` / `blur` / `fullscreenchange`)*
- **Action:** `"PROCTOR_VIOLATION"` | **Auth:** Authenticated Student | **Rate Limit:** Exempt
- **Notes:** When `strict_screen_lock_mode == true`, sets `approval_status = STATUS_LOCKED_OUT`, `is_screen_locked = 1`, increments `violation_count`, persists to `users.bin` in $O(1)$, appends `AuditChain`, and pushes a `severity = 95` proctor alert into the Max-Heap (`issues.bin`).
- **Request:**
  ```json
  { "reason": "TAB_SWITCH", "file_id": 1 }
  ```
  *(Supported `reason` values: `"TAB_SWITCH"`, `"WINDOW_BLUR"`, `"FULLSCREEN_EXIT"`, `"SUBNET_MISMATCH"`, `"OTHER"`)*
- **Response (`200 OK`):**
  ```json
  {
    "ok": true,
    "approval_status": "LOCKED_OUT",
    "is_screen_locked": true,
    "violation_count": 1
  }
  ```

---

## 5. Workspace Explorer, Multi-User Editor & IntelliSense (Person A)

### `GET /api/files/tree` *(N-ary Tree Pre-Order UI + Post-Order Rollups)*
- **Action:** `"FILES_TREE"` | **Auth:** Approved Student or Admin | **Rate Limit:** Exempt
- **Query Params:** Optional `sort_by=name|line_count|size_bytes|updated_at` & `order=asc|desc` (via Merge Sort).
- **Response (`200 OK`):**
  ```json
  {
    "ok": true,
    "root": {
      "file_id": 0,
      "parent_id": -1,
      "name": "workspace",
      "is_folder": true,
      "total_lines": 124,
      "total_bytes": 3410,
      "updated_at_epoch": 1796623480,
      "children": [
        {
          "file_id": 1,
          "parent_id": 0,
          "name": "hello.cpp",
          "is_folder": false,
          "total_lines": 6,
          "total_bytes": 115,
          "updated_at_epoch": 1796623480,
          "children": []
        }
      ]
    }
  }
  ```

### `POST /api/files/create`
- **Action:** `"FILES_CREATE"` | **Auth:** Approved Student (not read-only) or Admin | **Rate Limit:** Limited
- **Request:**
  ```json
  {
    "parent_id": 0,
    "name": "helper.h",
    "is_folder": false,
    "initial_content": "#pragma once\nint add(int a, int b);\n"
  }
  ```
- **Response (`201 Created` / `200 OK`):**
  ```json
  {
    "ok": true,
    "file": {
      "file_id": 2,
      "parent_id": 0,
      "name": "helper.h",
      "is_folder": false,
      "disk_rel_path": "helper.h",
      "total_lines": 2,
      "total_bytes": 37
    }
  }
  ```
- **Errors:** `400 VALIDATION_ERROR` (invalid filename, traversal `..`, unsupported extension), `404 NOT_FOUND` (missing `parent_id`), `409 CONFLICT` (sibling with same name exists).

### `DELETE /api/files/:id` *(DFS Safe-Delete Guard)*
- **Action:** `"FILES_DELETE"` | **Auth:** Approved Student (not read-only) or Admin | **Rate Limit:** Limited
- **Notes:** Runs DFS on the `#include` dependency graph before deleting. Cannot delete root (`file_id = 0`).
- **Response (`200 OK`):**
  ```json
  { "ok": true, "deleted_file_id": 2 }
  ```
- **Errors:**
  - `409 DELETE_BLOCKED`:
    ```json
    {
      "ok": false,
      "code": "DELETE_BLOCKED",
      "error": "Cannot delete helper.h: still included by main.cpp",
      "blockers": ["main.cpp"]
    }
    ```
  - `404 NOT_FOUND`, `403 WORKSPACE_READONLY`.

### `GET /api/deps/blast-radius?file_id=2&hops=3` *(BFS Header Dependency Check)*
- **Action:** `"DEPS_BLAST_RADIUS"` | **Auth:** Approved Student or Admin | **Rate Limit:** Exempt
- **Query Params:** `file_id` (required uint32), `hops` (optional int, default `3`, max `10`).
- **Response (`200 OK`):**
  ```json
  {
    "ok": true,
    "source_file": "helper.h",
    "hops": 3,
    "affected_files": ["main.cpp", "server.cpp"]
  }
  ```

### `GET /api/editor/state?file_id=1` *(Polled every 1s for Multi-User Sync & Cursors)*
- **Action:** `"EDITOR_STATE"` | **Auth:** Approved Student or Admin | **Rate Limit:** Exempt
- **Query Params:** `file_id` (required uint32).
- **Response (`200 OK`):**
  ```json
  {
    "ok": true,
    "file_id": 1,
    "name": "hello.cpp",
    "version": 18,
    "lines": ["#include <iostream>", "", "int main() {", "    return 0;", "}"],
    "cursors": [
      { "username": "BSCS25067", "row": 3, "col": 14, "updated_at_epoch": 1796623501 },
      { "username": "BSCS25079", "row": 1, "col": 0, "updated_at_epoch": 1796623500 }
    ]
  }
  ```
- **Errors:** `404 NOT_FOUND` (file does not exist or is a folder).

### `POST /api/edit` *(2D Buffer Update + Pushes onto User's Undo Stack)*
- **Action:** `"EDITOR_EDIT"` | **Auth:** Approved Student (not read-only) or Admin | **Rate Limit:** Limited
- **Supported `op` modes:**
  - `REPLACE_FILE_LINES` — replaces entire `lines` array of `file_id`.
  - `SET_LINE` — updates single line at `row` using `text` (or `lines[0]`).
  - `INSERT_LINE` — inserts line at `row`.
  - `DELETE_LINE` — deletes line at `row`.
- **Request:**
  ```json
  {
    "file_id": 1,
    "op": "REPLACE_FILE_LINES",
    "row": 3,
    "col": 4,
    "lines": ["#include <iostream>", "", "int main() {", "    int x = 10;", "    return 0;", "}"]
  }
  ```
- **Response (`200 OK`):**
  ```json
  {
    "ok": true,
    "file_id": 1,
    "version": 19,
    "line_count": 6,
    "size_bytes": 71
  }
  ```

### `POST /api/cursor` *(Updates User's Live `Line:Col` Cursor in Hash Table)*
- **Action:** `"EDITOR_CURSOR"` | **Auth:** Approved Student or Admin | **Rate Limit:** Exempt
- **Request:**
  ```json
  { "file_id": 1, "row": 3, "col": 12 }
  ```
- **Response (`200 OK`):**
  ```json
  { "ok": true }
  ```

### `POST /api/undo` *(Per-User LIFO `std::stack` Undo in $O(1)$)*
- **Action:** `"EDITOR_UNDO"` | **Auth:** Approved Student (not read-only) or Admin | **Rate Limit:** Limited
- **Request:**
  ```json
  { "file_id": 1 }
  ```
- **Response (`200 OK`):**
  ```json
  {
    "ok": true,
    "file_id": 1,
    "version": 20,
    "lines": ["#include <iostream>", "", "int main() {", "    return 0;", "}"]
  }
  ```
- **Errors:** `400 VALIDATION_ERROR` (nothing to undo for this user on `file_id`).

### `GET /api/autocomplete?prefix=std&limit=15` *(BST Prefix Range Search in $O(\log n + k)$)*
- **Action:** `"EDITOR_AUTOCOMPLETE"` | **Auth:** Approved Student or Admin | **Rate Limit:** Exempt
- **Query Params:** `prefix` (string), `limit` (optional int, default `15`, max `50`).
- **Response (`200 OK`):**
  ```json
  {
    "ok": true,
    "prefix": "std",
    "suggestions": ["std::cin", "std::cout", "std::endl", "std::string", "std::vector"]
  }
  ```

---

## 6. Linter, Sandboxed `g++` Compiler & Issues Triage (Person A + Person B)

### `POST /api/compile` *(DFS Cycle Check -> Bloom Filter Linter -> Sandboxed `timeout 2s g++`)*
- **Action:** `"COMPILER_RUN"` | **Auth:** Approved Student (not read-only) or Admin | **Rate Limit:** Limited
- **Request:**
  ```json
  { "file_id": 1, "stdin_input": "5\n10\n" }
  ```
- **Response (`200 OK` — includes structured compiler/linter/debugger state):**
  ```json
  {
    "ok": true,
    "linter_blocked": false,
    "linter_violations": [],
    "circular_include": false,
    "cycle_path": [],
    "compile_success": false,
    "run_success": false,
    "timed_out": false,
    "stdout": "",
    "stderr": "hello.cpp:4:5: error: expected ';' before 'return'",
    "errors": [
      { "file": "hello.cpp", "line": 4, "col": 5, "severity": "error", "message": "expected ';' before 'return'" }
    ],
    "call_stack": [
      { "function": "main", "file": "hello.cpp", "line": 3 }
    ],
    "watch_vars": {
      "x": "10"
    }
  }
  ```
- **Example Blocked by Bloom Filter (`200 OK` with `linter_blocked: true`):**
  ```json
  {
    "ok": true,
    "linter_blocked": true,
    "linter_violations": [
      { "file": "hello.cpp", "line": 2, "token": "<stack>", "reason": "STL <stack> banned during DSA exam" }
    ],
    "circular_include": false,
    "cycle_path": [],
    "compile_success": false,
    "run_success": false,
    "timed_out": false,
    "stdout": "",
    "stderr": "",
    "errors": [],
    "call_stack": [],
    "watch_vars": {}
  }
  ```

### `GET /api/issues` *(Max-Heap Severity `100 -> 1`)*
- **Action:** `"ISSUES_LIST"` | **Auth:** Approved Student or Admin | **Rate Limit:** Exempt
- **Query Params:** Optional `include_closed=false` (default `false`).
- **Visibility Rule:** For `ROLE_STUDENT`, items with `is_proctor_alert == 1` are **filtered out**. `ROLE_ADMIN` receives both bug tickets and proctor alerts.
- **Response (`200 OK`):**
  ```json
  {
    "ok": true,
    "issues": [
      {
        "issue_id": 4,
        "github_issue_number": -1,
        "severity": 95,
        "is_open": true,
        "is_proctor_alert": true,
        "author": "SYSTEM",
        "title": "Violation: BSCS25067 TAB_SWITCH",
        "body": "Student switched away from exam tab on file_id 1",
        "created_at_epoch": 1796623550
      }
    ]
  }
  ```

### `POST /api/issues` *(Create Issue + Optional GitHub Sync)*
- **Action:** `"ISSUES_CREATE"` | **Auth:** Approved Student (not read-only) or Admin | **Rate Limit:** Limited
- **Request:**
  ```json
  {
    "title": "Compiler segfault on lab2.cpp",
    "body": "Line 42 crashes when array empty",
    "severity": 85,
    "sync_github": false
  }
  ```
  *(Note: `severity` clamped to `1..100`; `is_proctor_alert` is always `0` for user-created issues).*
- **Response (`201 Created` / `200 OK`):**
  ```json
  {
    "ok": true,
    "issue": {
      "issue_id": 5,
      "github_issue_number": -1,
      "severity": 85,
      "is_open": true,
      "is_proctor_alert": false,
      "author": "BSCS25067",
      "title": "Compiler segfault on lab2.cpp",
      "body": "Line 42 crashes when array empty",
      "created_at_epoch": 1796623600
    }
  }
  ```

### `POST /api/issues/:id/resolve`
- **Action:** `"ISSUES_RESOLVE"` | **Auth:** `ROLE_ADMIN` Only | **Rate Limit:** Exempt
- **Request:** `{}`
- **Response (`200 OK`):**
  ```json
  { "ok": true, "issue_id": 4, "is_open": false }
  ```

### `GET /api/leaderboard` *(Buffer Structure #13 — Ordered `std::set` Scoreboard)*
- **Action:** `"LEADERBOARD_GET"` | **Auth:** Approved Student or Admin | **Rate Limit:** Exempt
- **Response (`200 OK`):**
  ```json
  {
    "ok": true,
    "entries": [
      { "rank": 1, "username": "BSCS25067", "passed_tests": 5, "lines_committed": 142, "violation_count": 0 },
      { "rank": 2, "username": "BSCS25079", "passed_tests": 4, "lines_committed": 110, "violation_count": 1 }
    ]
  }
  ```

---

## 7. TA / Admin Control Center (`ROLE_ADMIN` Only — Person B)

All `/admin/*` endpoints require a valid session belonging to `ROLE_ADMIN`; otherwise return `403 FORBIDDEN_ROLE`.

### `GET /admin/config` *(Read 8 Live `config.bin` Settings)*
- **Action:** `"ADMIN_CONFIG_GET"` | **Auth:** `ROLE_ADMIN` Only
- **Security Note:** Never returns raw `github_pat`; exposes `"has_github_pat": true|false` instead.
- **Response (`200 OK`):**
  ```json
  {
    "ok": true,
    "config": {
      "require_admin_approval": true,
      "strict_screen_lock_mode": true,
      "enforce_subnet_network_lock": true,
      "workspace_lock_readonly": false,
      "max_edits_per_window": 60,
      "rate_limit_window_sec": 60,
      "strict_dsa_linter_enabled": true,
      "github_sync_and_bots_mode": 1,
      "allowed_subnet_prefix": "127.0.0.",
      "github_repo_slug": "",
      "has_github_pat": false
    }
  }
  ```

### `PUT /admin/config` *(Live Update `config.bin`)*
- **Action:** `"ADMIN_CONFIG_PUT"` | **Auth:** `ROLE_ADMIN` Only
- **Request:** Partial or full JSON object containing any config keys above. Sending `"github_pat": "<new_pat>"` updates the PAT; omitting `"github_pat"` preserves the existing stored PAT.
- **Response (`200 OK`):** Returns the same `{ "ok": true, "config": { ... } }` masked payload as `GET /admin/config`.

### `GET /admin/roster?sort_by=violations&order=desc` *(Merge Sort TA Roster)*
- **Action:** `"ADMIN_ROSTER_GET"` | **Auth:** `ROLE_ADMIN` Only
- **Query Params:**
  - `sort_by`: `username` | `violations` | `lines_committed` | `passed_tests` (default `username`)
  - `order`: `asc` | `desc` (default `desc` for numeric metrics, `asc` for `username`)
- **Response (`200 OK`):**
  ```json
  {
    "ok": true,
    "sort_by": "violations",
    "order": "desc",
    "students": [
      {
        "user_id": 1,
        "username": "BSCS25067",
        "approval_status": "LOCKED_OUT",
        "is_screen_locked": true,
        "violation_count": 2,
        "bound_ip": "127.0.0.1",
        "passed_tests": 3,
        "lines_committed": 64
      }
    ]
  }
  ```

### `POST /admin/users/action` *($O(1)$ `users.bin` Seek Update)*
- **Action:** `"ADMIN_USER_ACTION"` | **Auth:** `ROLE_ADMIN` Only
- **Request:**
  ```json
  { "user_id": 1, "action": "UNLOCK" }
  ```
  *(Supported `action` values: `"APPROVE"`, `"LOCK"`, `"UNLOCK"`)*
- **Response (`200 OK`):**
  ```json
  {
    "ok": true,
    "user": {
      "user_id": 1,
      "username": "BSCS25067",
      "approval_status": "APPROVED",
      "is_screen_locked": false,
      "violation_count": 2
    }
  }
  ```

### `GET /admin/audit` *(Doubly Linked List Event Chain)*
- **Action:** `"ADMIN_AUDIT_GET"` | **Auth:** `ROLE_ADMIN` Only
- **Response (`200 OK`):**
  ```json
  {
    "ok": true,
    "events": [
      {
        "event_id": 0,
        "timestamp_epoch": 1796623500,
        "actor": "admin",
        "event_type": "APPROVED",
        "details": "Approved student BSCS25067",
        "prev_hash": "0000000000000000000000000000000000000000000000000000000000000000",
        "curr_hash": "a8c2..."
      }
    ]
  }
  ```

### `GET /admin/audit/verify` *(Integrity Walk Over `std::list`)*
- **Action:** `"ADMIN_AUDIT_VERIFY"` | **Auth:** `ROLE_ADMIN` Only
- **Response (`200 OK`):**
  ```json
  {
    "ok": true,
    "integrity_valid": true,
    "checked_nodes": 42,
    "tampered_event_id": -1
  }
  ```
  *(If tampered on disk, returns `"integrity_valid": false` and the first mismatching `tampered_event_id`).*

### `GET /admin/blacklist`
- **Action:** `"ADMIN_BLACKLIST_GET"` | **Auth:** `ROLE_ADMIN` Only
- **Response (`200 OK`):**
  ```json
  {
    "ok": true,
    "rules": [
      { "token_id": 0, "is_active": true, "token": "std::stack", "reason": "STL stack banned in exam" }
    ]
  }
  ```

### `POST /admin/blacklist`
- **Action:** `"ADMIN_BLACKLIST_ADD"` | **Auth:** `ROLE_ADMIN` Only
- **Request:**
  ```json
  { "token": "<algorithm>", "reason": "STL <algorithm> restricted for sorting lab" }
  ```
- **Response (`201 Created` / `200 OK`):**
  ```json
  {
    "ok": true,
    "rule": { "token_id": 9, "is_active": true, "token": "<algorithm>", "reason": "STL <algorithm> restricted for sorting lab" }
  }
  ```

### `DELETE /admin/blacklist/:id`
- **Action:** `"ADMIN_BLACKLIST_DELETE"` | **Auth:** `ROLE_ADMIN` Only
- **Notes:** Sets `is_active = 0` in `blacklist.bin` via $O(1)$ seek and rebuilds the Bloom Filter `std::bitset<8192>` from remaining active tokens.
- **Response (`200 OK`):**
  ```json
  { "ok": true, "token_id": 9, "is_active": false }
  ```

---

## 8. Polling Cadence & Client Synchronization Rules

1. **Polling Intervals (No WebSockets):**
   - **Waiting Lobby & Active Exam Session:** `GET /api/auth/me` every **1000 ms**.
   - **Active File Buffer & Collaborator Cursors:** `GET /api/editor/state?file_id=<id>` every **1000 ms**.
   - **Issues, Proctor Alerts, Roster & Directory Tree:** `2000 ms` (or immediately after mutating actions).
2. **Version-Sync Anti-Flicker Rule:**
   - The frontend tracks `lastServerVersion` per open file. When `GET /api/editor/state` responds, it **only replaces Monaco editor content if `response.version > lastServerVersion` AND the user does not have newer un-flushed local edits pending**. Cursor overlays update on every poll independently of text replacement.
3. **Global Error Reactions:**
   - `401 UNAUTHORIZED` -> Clear token and route to Login screen.
   - `403 LOCKED_OUT` -> Immediately display Red-Screen `LockoutOverlay` and poll `GET /api/auth/me` every `1s`.
   - `403 PENDING_APPROVAL` -> Route to `WaitingLobby` and poll `GET /api/auth/me` every `1s`.
   - `403 WORKSPACE_READONLY` -> Toggle read-only Monaco mode & display freeze banner.
   - `429 RATE_LIMITED` -> Show non-blocking cooldown toast; never trigger logout or violation.
