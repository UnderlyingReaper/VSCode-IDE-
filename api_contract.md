# CodeForge Shared REST API Contract (`api_contract.md`)

> **Rule:** All HTTP request and response bodies use `application/json` (via `nlohmann/json` in C++).  
> **Auth Header:** Every authenticated request sends `Authorization: Bearer <token>` (or `X-Session-Token: <token>`).  
> **CORS:** All backend endpoints return `Access-Control-Allow-Origin: *`, `Access-Control-Allow-Headers: Content-Type, Authorization, X-Session-Token`, and handle `OPTIONS` preflight requests.  
> **Global Guards (Enforced on Worker Before Editor/Compiler Actions):**
> - `401 Unauthorized` — Invalid/missing token.
> - `403 Forbidden` — Account is `PENDING_APPROVAL`, `LOCKED_OUT` (red screen), outside allowed IP subnet, or `workspace_lock_readonly == true`.
> - `429 Too Many Requests` — User exceeded `max_edits_per_window` ($X$) within `rate_limit_window_sec` ($Y$).

---

## 1. Auth, Proctoring & Live Admin Config (Owned by Person B)

### `POST /api/auth/register` & `POST /api/auth/login`
- **Request:**
  ```json
  { "username": "BSCS25067", "password": "secret", "role": "student" }
  ```
- **Response (`200 OK`):**
  ```json
  {
    "ok": true,
    "token": "tok_9f8a7b...",
    "user": {
      "user_id": 0,
      "username": "BSCS25067",
      "role": "student",
      "approval_status": "PENDING_APPROVAL",
      "is_screen_locked": false,
      "violation_count": 0
    }
  }
  ```

### `GET /api/auth/me` *(Polled every 1s in Waiting Lobby & Exam Mode)*
- **Response (`200 OK`):** Returns current `approval_status` (`PENDING_APPROVAL` | `APPROVED` | `LOCKED_OUT`), `is_screen_locked`, `workspace_lock_readonly`, and `strict_screen_lock_mode`.

### `POST /api/violation` *(Fired immediately on `visibilitychange` / `fullscreenchange`)*
- **Request:**
  ```json
  { "reason": "TAB_SWITCH", "file_id": 1 }
  ```
- **Response (`200 OK`):**
  ```json
  {
    "ok": true,
    "approval_status": "LOCKED_OUT",
    "is_screen_locked": true,
    "violation_count": 1
  }
  ```

### `GET /admin/config` & `PUT /admin/config` *(8 Live `config.bin` Settings)*
- **Payload (`GET` response / `PUT` request):**
  ```json
  {
    "require_admin_approval": true,
    "strict_screen_lock_mode": true,
    "enforce_subnet_network_lock": true,
    "workspace_lock_readonly": false,
    "max_edits_per_window": 60,
    "rate_limit_window_sec": 60,
    "strict_dsa_linter_enabled": true,
    "github_sync_and_bots_mode": 1,
    "allowed_subnet_prefix": "127.0.0."
  }
  ```

### `GET /admin/roster?sort_by=violations&order=desc` *(Merge Sort + TA Controls)*
- **`sort_by` options:** `username` | `violations` | `lines_committed` | `passed_tests`
- **Response:** Sorted array of students with status badges (`PENDING_APPROVAL`, `APPROVED`, `LOCKED_OUT`).

### `POST /admin/users/action`
- **Request:**
  ```json
  { "user_id": 2, "action": "APPROVE" }
  ```
  *(Supported `action` values: `"APPROVE"`, `"UNLOCK"`, `"LOCK"`)*

### `GET /admin/audit` & `GET /admin/audit/verify` *(Doubly Linked List Hash Chain)*
- Returns tamper-evident event list (`Approved`, `Tab-Switched`, `Locked`, `Unlocked`, `Commit`) and `{ "integrity_valid": true, "checked_nodes": 42 }`.

---

## 2. Workspace Explorer, Multi-User Editor & IntelliSense (Owned by Person A)

### `GET /api/files/tree` *(N-ary Tree Pre-Order UI + Post-Order Size/Line Rollups)*
- **Response (`200 OK`):**
  ```json
  {
    "root": {
      "file_id": 0,
      "name": "workspace",
      "is_folder": true,
      "total_lines": 124,
      "total_bytes": 3410,
      "children": [
        { "file_id": 1, "name": "hello.cpp", "is_folder": false, "total_lines": 6, "total_bytes": 115 }
      ]
    }
  }
  ```

### `POST /api/files/create` & `DELETE /api/files/:id` *(DFS Safe-Delete Guard)*
- If deleting `helper.h` while `main.cpp` still `#include "helper.h"`, returns `409 Conflict`:
  ```json
  { "ok": false, "error": "Cannot delete helper.h: still included by main.cpp", "blockers": ["main.cpp"] }
  ```

### `GET /api/editor/state?file_id=1` *(Polled every 1s for Multi-User Sync & Cursors)*
- **Response (`200 OK`):**
  ```json
  {
    "file_id": 1,
    "version": 18,
    "lines": ["#include <iostream>", "", "int main() {", "    return 0;", "}"],
    "cursors": [
      { "username": "BSCS25067", "row": 3, "col": 14 },
      { "username": "BSCS25079", "row": 1, "col": 0 }
    ]
  }
  ```

### `POST /api/edit` *(2D Buffer Update + Pushes onto User's Undo Stack)*
- **Request:**
  ```json
  {
    "file_id": 1,
    "op": "REPLACE_FILE_LINES",
    "row": 2,
    "col": 4,
    "lines": ["#include <iostream>", "", "int main() {", "    int x = 10;", "    return 0;", "}"]
  }
  ```
  *(Supports line-level ops `SET_LINE`, `INSERT_LINE`, `DELETE_LINE` or full-buffer diff push onto user's LIFO Undo Stack).*

### `POST /api/cursor` *(Updates User's Live `Line:Col` Cursor in Hash Table)*
- **Request:** `{ "file_id": 1, "row": 3, "col": 12 }`

### `POST /api/undo` *(Per-User LIFO `std::stack` Undo in $O(1)$)*
- **Request:** `{ "file_id": 1 }`
- **Response:** Restores that specific user's most recent edit and returns updated `lines`.

### `GET /api/autocomplete?prefix=std` *(BST Prefix Range Search in $O(\log n + k)$)*
- **Response:**
  ```json
  { "suggestions": ["std::cout", "std::cin", "std::endl", "std::string", "std::vector"] }
  ```

### `GET /api/deps/blast-radius?file_id=2&hops=3` *(BFS Header Dependency Check)*
- **Response:** `{ "affected_files": ["main.cpp", "server.cpp"] }`

---

## 3. Linter, `g++` Compiler Wrapper & Issues Triage (Person A + Person B)

### `POST /api/compile` *(DFS Cycle Check -> Bloom Filter Linter -> `timeout 2s g++`)*
- **Request:** `{ "file_id": 1, "stdin_input": "" }`
- **Response (`200 OK`):**
  ```json
  {
    "ok": true,
    "linter_blocked": false,
    "circular_include": false,
    "compile_success": false,
    "stdout": "",
    "stderr": "hello.cpp:4:5: error: expected ';' before 'return'",
    "errors": [
      { "line": 4, "col": 5, "message": "expected ';' before 'return'" }
    ],
    "call_stack": [],
    "watch_vars": {}
  }
  ```

### `GET /api/issues` & `POST /api/issues` *(Max-Heap Severity 1–100 + GitHub Sync)*
- **`GET /api/issues` Response:** Returns issues ordered highest-severity-first from the Max-Heap.
- **`POST /api/issues` Request:**
  ```json
  { "title": "Compiler segfault on lab2.cpp", "body": "Line 42 crashes", "severity": 85, "sync_github": false }
  ```

### `GET /api/leaderboard` *(Buffer Structure #13 — Ordered Scoreboard)*
- Returns ranked list of students ordered by `passed_tests` and `lines_committed`.
