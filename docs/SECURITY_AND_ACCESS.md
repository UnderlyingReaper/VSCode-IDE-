# CodeForge — Security, Academic Proctoring & Access Control Specification

> **Purpose:** Define authentication, role-based access control (RBAC), academic exam proctoring enforcement, `g++` sandbox isolation, path-traversal protection, tamper-evident auditing, and deployment network security for CodeForge.  
> **Companion Docs:** [PRD](./PRD.md) · [Design Doc](./DESIGN_DOC.md) · [API Contract](./API_CONTRACT.md) · [Frontend Spec](./FRONTEND_SPEC.md) · [Checklist](./checklist.md)

---

## 1. Security Goals, Protected Assets & Threat Model

### Protected Assets
1. **Binary Persistence Store (`Backend/data/*.bin`):** `users.bin` (credentials, roles, lock state), `config.bin` (exam flags & `github_pat`), `audit.bin` (proctor chain), `issues.bin`, `files.bin`, `blacklist.bin`.
2. **Tier 2 Host & `g++` Execution Environment:** Linux VM running `codeforge_server` and executing untrusted student-submitted C++ code.
3. **Exam Integrity & Fairness:** Ensuring students stay on the lab subnet, stay inside fullscreen kiosk mode, do not use banned STL/network headers, and cannot unlock themselves or read TA proctor alerts.

### Trust Boundaries & Honest Capability Statement
CodeForge separates **Server-Enforced Controls** (cannot be bypassed by modifying client JS) from **Browser-Assisted Proctoring Signals**:

| Control Category | Enforcement Boundary | Security Guarantee |
| :--- | :--- | :--- |
| Token auth, RBAC, `PENDING_APPROVAL`, `LOCKED_OUT`, `workspace_lock_readonly`, rate limiting, path sanitization | **Backend (Trusted)** | Enforced on every `RequestJob` inside `WorkerEngine` before state mutation. |
| IP subnet prefix & login-bound IP pinning | **Backend (Trusted)** | Derived from TCP socket (`req.remote_addr`) or trusted Tier 1 proxy IP. |
| `g++` compilation/execution CPU, memory, fork & timeout isolation | **Linux OS / Backend (Trusted)** | Enforced via `fork`/`execvp`, `timeout 2s`, `setrlimit`, and unprivileged service user. |
| `visibilitychange`, `blur`, `fullscreenchange` detection | **Browser (Untrusted Client Signal)** | Reliable in supervised lab/exam browsers; can be observed/triggered cleanly by UX events, while ultimate lock state (`LOCKED_OUT`) is stored and enforced server-side. |
| Bloom Filter static token check (`blacklist.bin`) | **Backend Static Pre-Screen** | Zero false negatives for exact configured tokens; does not replace OS sandboxing against preprocessor/macro obfuscation (see Section 5). |

---

## 2. Authentication, Password Hashing & Session Security

### Salted Password Hashing (`UserRecord::password_hash[65]`)
- **Rule:** Never store plaintext passwords in `users.bin` or return `password_hash` in any HTTP JSON payload.
- **Storage Format:** `UserRecord::password_hash[65]` holds 64 hex characters + `'\0'` (e.g., per-user salted SHA-256 derived using `username + ":" + server_salt + ":" + password`, or `salt_hex:hash_hex` truncated cleanly if using fixed 64 hex). Using a deterministic or per-record derived salt (`user_id` + static installation secret or 16-char salt + 48-char digest totaling 64 bytes) avoids storing raw unsalted digests in `users.bin`.
- **Constant-Time Comparison:** Password digest verification compares all characters without early-exit branching.

### Seeded Admin Account & Privilege Escalation Prevention
- **First-Boot Seed:** When `users.bin` has `record_count == 0`, `SessionManager::init()` seeds the default `ROLE_ADMIN` account (`username = "admin"`, `approval_status = STATUS_APPROVED`).
  - **Deployment Hardening:** Read initial admin password from environment variable `CODEFORGE_ADMIN_PASSWORD` if present, falling back to `"admin123"` only for local dev/Viva setup (with warning logged to stdout).
- **Registration Guard:** `POST /api/auth/register` **MUST unconditionally assign `role = ROLE_STUDENT`**. Any `"role": "admin"` field sent by a client is strictly ignored.

### Session Token Lifecycle (`SessionManager` Hash Table)
- **Generation:** On successful login or registration, generate 32 cryptographically random bytes (`/dev/urandom` on Linux or `std::random_device` seeded fallback) formatted as `"tok_" + 64 lowercase hex characters`.
- **Storage:** Held in RAM inside `std::unordered_map<std::string, ActiveSession>` (clearing automatically on server shutdown/logout without storing raw bearer tokens in `.bin` files).
- **Single Active Session Option:** Issuing a new token on login replaces any prior token in `activeTokenByUserId_` so leaked old tokens are immediately invalidated.
- **Logout (`POST /api/auth/logout`):** Deletes the active token from `sessionsByToken_` and logs an audit entry.

---

## 3. RBAC & Student Approval State Machine

### Student Session & Lockout State Machine

```mermaid
stateDiagram-v2
    [*] --> UNAUTHENTICATED
    UNAUTHENTICATED --> PENDING_APPROVAL : "Register/Login (require_admin_approval = true)"
    UNAUTHENTICATED --> APPROVED : "Register/Login (require_admin_approval = false)"
    PENDING_APPROVAL --> APPROVED : "TA POST /admin/users/action {APPROVE}"
    PENDING_APPROVAL --> LOCKED_OUT : "POST /api/violation or TA {LOCK}"
    APPROVED --> LOCKED_OUT : "POST /api/violation (strict_screen_lock_mode)\nOR IP mismatch\nOR TA {LOCK}"
    LOCKED_OUT --> APPROVED : "TA POST /admin/users/action {UNLOCK}"
```

### Complete Endpoint Authorization Matrix

Legend:
- **OK** = Allowed
- **RO-Block** = Allowed unless `workspace_lock_readonly == true` (returns `403 WORKSPACE_READONLY` for students; Admins remain allowed)
- **401** = `401 UNAUTHORIZED`
- **403P** = `403 PENDING_APPROVAL`
- **403L** = `403 LOCKED_OUT`
- **403R** = `403 FORBIDDEN_ROLE`

| Endpoint | Unauthenticated | Student (`PENDING`) | Student (`APPROVED`) | Student (`LOCKED_OUT`) | TA / Admin (`ROLE_ADMIN`) |
| :--- | :---: | :---: | :---: | :---: | :---: |
| `GET /api/ping` | OK | OK | OK | OK | OK |
| `POST /api/auth/register` | OK *(forces Student)* | OK | OK | OK | OK |
| `POST /api/auth/login` | OK | OK | OK | OK | OK |
| `POST /api/auth/logout` | 401 | OK | OK | OK | OK |
| `GET /api/auth/me` | 401 | OK | OK | OK | OK |
| `POST /api/violation` | 401 | OK | OK | OK | OK *(no-op/audit)* |
| `GET /api/files/tree` | 401 | 403P | OK | 403L | OK |
| `POST /api/files/create` | 401 | 403P | RO-Block | 403L | OK |
| `DELETE /api/files/:id` | 401 | 403P | RO-Block | 403L | OK |
| `GET /api/deps/blast-radius` | 401 | 403P | OK | 403L | OK |
| `GET /api/editor/state` | 401 | 403P | OK | 403L | OK |
| `POST /api/edit` | 401 | 403P | RO-Block | 403L | OK |
| `POST /api/cursor` | 401 | 403P | OK | 403L | OK |
| `POST /api/undo` | 401 | 403P | RO-Block | 403L | OK |
| `GET /api/autocomplete` | 401 | 403P | OK | 403L | OK |
| `POST /api/compile` | 401 | 403P | RO-Block | 403L | OK |
| `GET /api/issues` *(student alerts hidden)* | 401 | 403P | OK | 403L | OK |
| `POST /api/issues` | 401 | 403P | RO-Block | 403L | OK |
| `POST /api/issues/:id/resolve` | 401 | 403R | 403R | 403R | OK |
| `GET /api/leaderboard` | 401 | 403P | OK | 403L | OK |
| `GET /admin/config` | 401 | 403R | 403R | 403R | OK |
| `PUT /admin/config` | 401 | 403R | 403R | 403R | OK |
| `GET /admin/roster` | 401 | 403R | 403R | 403R | OK |
| `POST /admin/users/action` | 401 | 403R | 403R | 403R | OK |
| `GET /admin/audit` | 401 | 403R | 403R | 403R | OK |
| `GET /admin/audit/verify` | 401 | 403R | 403R | 403R | OK |
| `GET /admin/blacklist` | 401 | 403R | 403R | 403R | OK |
| `POST /admin/blacklist` | 401 | 403R | 403R | 403R | OK |
| `DELETE /admin/blacklist/:id` | 401 | 403R | 403R | 403R | OK |

### Data Visibility & Privacy Boundaries
- **Proctor Alerts Hidden from Students:** `GET /api/issues` strips all `IssueRecord` entries with `is_proctor_alert == 1` when the requester is `ROLE_STUDENT`, preventing students from spying on classmates' violations.
- **No Sensitive Fields in Student Payloads:** `password_hash`, `bound_ip` of other users, and `github_pat` are never included in student responses.

---

## 4. Academic Proctoring Controls

### IP Subnet Lock & Mid-Session IP Pinning (`enforce_subnet_network_lock`)
1. **IP Normalization:** Strip IPv4-mapped IPv6 prefix (`"::ffff:"`, e.g., `"::ffff:127.0.0.1"` -> `"127.0.0.1"`) before checking prefix or storing `bound_ip[46]`.
2. **Proxy Trust Boundary:** Use `req.remote_addr` directly. Only inspect `X-Forwarded-For` if `req.remote_addr` matches an explicitly configured trusted Tier 1 Nginx proxy IP (never blindly trust client-spoofable `X-Forwarded-For` headers!).
3. **Login / Register Enforcement:** When `enforce_subnet_network_lock == true` and requester is `ROLE_STUDENT`, check `normalizedIp.rfind(cfg.allowed_subnet_prefix, 0) == 0`. Reject mismatches with `403 SUBNET_BLOCKED` and append an audit record.
4. **Mid-Session IP Switch Detection:** Every authenticated student request compares normalized client IP to `user.bound_ip`. On mismatch: trigger `STATUS_LOCKED_OUT`, increment `violation_count`, push `severity = 95` alert (`"SUBNET_MISMATCH"`), and return `403 SUBNET_BLOCKED`.

### Fullscreen Kiosk & Violation Lockout (`strict_screen_lock_mode`)
- **Client Detection:** While student is `APPROVED` and `strict_screen_lock_mode == true`, `KioskGuard` monitors `document.visibilityState === 'hidden'`, `window.blur`, and `document.fullscreenElement === null`.
- **Server Enforcement:** `POST /api/violation` flips `users.bin` record at byte `12 + user_id * 162` to `STATUS_LOCKED_OUT`, sets `is_screen_locked = 1`, increments `violation_count`, appends `AuditChain`, and adds a `severity = 95` alert to `IssueTriage` Max-Heap.
- **Zero Self-Unlock:** Only `ROLE_ADMIN` calling `POST /admin/users/action` with `{"action": "UNLOCK"}` can clear `is_screen_locked` and restore `STATUS_APPROVED`.

### Global Read-Only Exam Freeze (`workspace_lock_readonly`)
- Toggled live via `PUT /admin/config`. Immediately causes worker middleware to reject student `POST /api/edit`, `POST /api/undo`, `POST /api/files/create`, `DELETE /api/files/:id`, `POST /api/compile`, and `POST /api/issues` with `403 WORKSPACE_READONLY`.

---

## 5. Code Execution Sandbox, Static Linter & Filesystem Safety

### Bloom Filter Banned-Token Linter (`blacklist.bin`)
- **Default Seeded Tokens:** `std::stack`, `std::priority_queue`, `<stack>`, `<queue>`, `<sys/socket.h>`, `<netinet/in.h>`, `system(`, `popen(`, `fork(`.
- **Two-Stage Check:** Every tokenized identifier/header is checked against `std::bitset<8192>` (3 hash seeds) in $O(1)$ and confirmed against `std::unordered_set<std::string>` to guarantee **0 false positives** and **0 false negatives** for registered tokens.
- **Known Static Limitation (Defense-in-Depth Requirement):** A static token scanner can be bypassed by C++ preprocessor tricks (e.g., `#define S stack`, `#include /*comment*/ <sys/socket.h>`, or inline syscall wrappers). Therefore, **the Bloom Filter is paired with strict OS-level `g++` sandboxing below** so bypassing a token check still cannot compromise the server.

### Sandboxed `g++` Compilation & Execution Rules
Because `g++` compiles and runs untrusted student code on the Tier 2 Linux host, `compiler/gpp_runner.hpp` MUST enforce all 6 controls:

1. **Zero Shell Interpolation (Command Injection Prevention):**
   - **FORBIDDEN:** `std::string cmd = "timeout 2s g++ " + userFilename + ...; popen(cmd.c_str(), "r");`
   - **REQUIRED:** Copy workspace files into an isolated per-run temp directory `/tmp/codeforge_compile_<pid>_<seq>/`, validate safe filenames, and spawn `g++` and `./a.out` using POSIX `fork()` + `execvp()` with an explicit `argv[]` array (no `/bin/sh -c`). Redirect `stdin` from a written temp file and capture `stdout`/`stderr` via OS pipes.
2. **Hard Timeouts (Anti-Infinite-Loop):**
   - Compilation wrapped with `2s` deadline (`timeout 2s` / `alarm` + `SIGKILL`).
   - Compiled binary execution wrapped with hard `2s` wall-clock timeout and `RLIMIT_CPU = 2` seconds.
3. **POSIX Resource Limits (`setrlimit` in Child Process Before `execvp`):**
   - `RLIMIT_AS` = `256 MB` (`268435456` bytes) — blocks memory-bomb `malloc`/`vector` allocations.
   - `RLIMIT_FSIZE` = `1 MB` (`1048576` bytes) — blocks disk-fill loops.
   - `RLIMIT_NPROC` = `32` — blocks `fork()` bombs even if a student obscures `fork`.
   - `RLIMIT_CORE` = `0` — prevents core-dump disk exhaustion.
4. **Output Size Cap:** Cap captured `stdout` and `stderr` at **64 KB** per run (truncate cleanly with notice) so `while (true) std::cout << "A";` cannot OOM `codeforge_server`.
5. **Unprivileged Service User:** Run `codeforge_server` as a dedicated non-root Linux user (e.g., `codeforge`) with write access restricted strictly to `Backend/data/`, `Backend/workspace_files/`, and `/tmp/codeforge_*`.
6. **Clean Teardown:** Delete `/tmp/codeforge_compile_*` immediately after capturing output.

### Workspace Path Traversal & File Upload Safety
When handling `POST /api/files/create` or loading files:
1. **Strict Name Allowlist:** Accept only `^[A-Za-z0-9_.-]{1,60}$` per single path segment; explicitly reject `".."`, `"."`, leading/trailing slashes, backslashes (`\`), and embedded null bytes.
2. **Extension Allowlist (for Non-Folder Files):** Restrict student workspace files to `.cpp`, `.cc`, `.cxx`, `.h`, `.hpp` (blocking `.sh`, `.py`, `.bin`, `.so`, etc.).
3. **Canonical Containment Check:** Resolve target path with `std::filesystem::weakly_canonical(targetPath)` and verify its string starts with `std::filesystem::weakly_canonical("Backend/workspace_files/")`. Reject any escape attempt with `400 VALIDATION_ERROR`.

---

## 6. Rate Limiting & Anti-DoS Controls

1. **Per-Account Window Rate Limiter (`SessionManager`):**
   - Applies to mutating/compute actions (`POST /api/edit`, `POST /api/undo`, `POST /api/compile`, `POST /api/files/create`, `DELETE /api/files/:id`, `POST /api/issues`, plus IP/account throttling on `login`/`register`).
   - **Exempt:** `1s` polling reads (`GET /api/auth/me`, `GET /api/editor/state`, `POST /api/cursor`, `GET /api/files/tree`, `GET /api/autocomplete`, `GET /api/issues`, `GET /api/leaderboard`) and `/admin/*`.
   - Uses `cfg.max_edits_per_window` (default `60`) and `cfg.rate_limit_window_sec` (default `60`). Exceeding limit returns `429 RATE_LIMITED`.
2. **HTTP Payload Limit:** Configure `server.set_payload_max_length(1024 * 1024)` (`1 MB`) in `http_routes.hpp` so oversized JSON uploads fail fast before entering `RequestQueue`.
3. **Bounded `RequestQueue` Capacity:** Cap queue length (recommended `512` pending jobs). When full, `push()` returns `false` and HTTP routes reply `503 SERVER_BUSY` instead of exhausting RAM.

---

## 7. Tamper-Evident Audit Chain (`audit.bin` + `std::list`)

### Hash-Chaining Specification
Every `AuditRecord` (390 bytes packed) stores:
```text
prev_hash (64 hex chars, genesis = 64 x '0')
curr_hash = SHA256_HEX(prev_hash + "|" + event_id + "|" + timestamp_epoch + "|" + actor + "|" + event_type + "|" + details)
```

### Mandatory Audited Events
- `AUTH_REGISTER`, `AUTH_LOGIN`, `AUTH_LOGOUT`
- `USER_APPROVED`, `USER_LOCKED`, `USER_UNLOCKED`
- `VIOLATION_TAB`, `VIOLATION_FULLSCREEN`, `VIOLATION_SUBNET`
- `CONFIG_UPDATED`, `BLACKLIST_ADDED`, `BLACKLIST_DISABLED`
- `FILE_CREATED`, `FILE_DELETED`
- `ISSUE_CREATED`, `ISSUE_RESOLVED`

### Integrity Verification (`GET /admin/audit/verify`)
Walking `std::list<AuditRecord>` head-to-tail checks:
1. Node `0` `prev_hash` equals genesis hash (`"000...000"`).
2. Every node `i > 0` has `node[i].prev_hash == node[i-1].curr_hash`.
3. Every node `i` satisfies `recomputeHash(node[i]) == node[i].curr_hash`.
If any single byte of `Backend/data/audit.bin` is edited externally, `verifyIntegrity()` immediately flags `integrity_valid: false` and identifies the exact corrupted `tampered_event_id`.

---

## 8. Secrets Handling, CORS & 2-Tier Azure Network Isolation

### Secrets Handling (`config.bin` & `github_pat`)
- Set OS file permissions on `Backend/data/*.bin` (`chmod 600 Backend/data/config.bin Backend/data/users.bin`) so unprivileged local accounts cannot read hashes or GitHub PATs.
- **Masking:** `GET /admin/config` NEVER echoes `github_pat`; it returns `"has_github_pat": true|false`.
- **GitHub Sync Safety:** Transmit `github_pat` only over HTTPS (`https://api.github.com`) via `Authorization: Bearer <pat>` in an HTTP client (`httplib::SSLClient`) or safe `curl` config passed via pipe/temp `0600` file (never in CLI argv where `ps aux` would expose the token!).

### CORS Policy
- **Local Development:** `Access-Control-Allow-Origin: *` (implemented in `http_routes.hpp`) simplifies Vite dev server (`localhost:5173`) <-> C++ backend (`localhost:8080`).
- **Production Deployment:** Replace `*` (or configure via `CODEFORGE_CORS_ORIGIN` env var) with the exact Tier 1 origin (e.g., `https://codeforge.yourdomain.edu`).

### Azure 2-Tier NSG Firewall Rules
| Tier | Public Ports | Private VNet Ports | Security Rule |
| :--- | :---: | :---: | :--- |
| **Tier 1 (Web IDE Nginx)** | `80`, `443` (Students & TAs) | Outbound to Tier 2 `8080` | SSH (`22`) restricted to Admin IP only. |
| **Tier 2 (C++ Backend + `g++`)** | **None (`8080` closed publicly)** | Inbound `8080` from **Tier 1 Private IP Only** | Outbound internet denied except optional `443` to `api.github.com`; SSH (`22`) restricted to Admin IP only. |

---

## 9. Security Verification Test Matrix

Run these negative tests before Phase 6 sign-off:

| Test ID | Attack / Failure Scenario | Expected Result |
| :--- | :--- | :--- |
| **SEC-01** | Register payload includes `{"username":"hacker","password":"123","role":"admin"}` | Account created as `ROLE_STUDENT`; calling `GET /admin/config` returns `403 FORBIDDEN_ROLE`. |
| **SEC-02** | Locked-out student sends `POST /api/edit` or `POST /api/compile` directly via `curl` | Worker rejects with `403 LOCKED_OUT`; `hello.cpp` unmodified. |
| **SEC-03** | Student sends `POST /api/files/create` with `"name": "../../data/users.bin"` | Rejected with `400 VALIDATION_ERROR`; `users.bin` untouched. |
| **SEC-04** | Student puts `#include <sys/socket.h>` or `system("cat ../data/users.bin")` in code and compiles | Blocked by Bloom Filter (`linter_blocked: true`) before `g++` executes. |
| **SEC-05** | Student compiles `int main(){ while(true){} }` (with linter enabled/disabled) | Killed after `2s` (`timed_out: true`); server stays responsive. |
| **SEC-06** | Student fires rapid mutating requests beyond `max_edits_per_window` | `(X+1)`th request returns `429 RATE_LIMITED`; `1s` `GET /api/editor/state` polls still succeed. |
| **SEC-07** | Student calls `GET /api/issues` while a `LOCKED_OUT` proctor alert exists | Proctor alert (`is_proctor_alert: 1`) is stripped from student response; visible to TA only. |
| **SEC-08** | Modify 1 byte inside `Backend/data/audit.bin` using hex editor, restart server, call `GET /admin/audit/verify` | Returns `{"integrity_valid": false, "tampered_event_id": ...}`. |
