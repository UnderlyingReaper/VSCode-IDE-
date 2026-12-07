# CodeForge — Frontend UI/UX & Engineering Specification

> **Purpose:** Complete engineering blueprint for building the React + TypeScript + Tailwind CSS + Monaco Editor web application inside `Frontend/`, strictly aligned to [API_CONTRACT.md](./API_CONTRACT.md) and split cleanly between Person A and Person B.  
> **Companion Docs:** [PRD](./PRD.md) · [Design Doc](./DESIGN_DOC.md) · [API Contract](./API_CONTRACT.md) · [Security & Access](./SECURITY_AND_ACCESS.md) · [Checklist](./checklist.md)

---

## 1. Tech Stack, Tooling & Folder Structure

### Core Dependencies
- **Framework:** React 18 + TypeScript + Vite (`Frontend/`)
- **Styling:** Tailwind CSS v3+
- **Code Editor:** `@monaco-editor/react` + `monaco-editor`
- **Icons:** `lucide-react`
- **Environment Variable:** `VITE_API_BASE_URL` (default `http://localhost:8080` in `.env.development`, `/api` or Tier 2 proxy URL in production)
- **Transport:** Native `fetch` wrapped in a typed API client (`src/api/client.ts`) using **1–2s HTTP polling (`setInterval`)** — no WebSockets.

### Scaffolding Commands (`Frontend/`)
```bash
npm create vite@latest . -- --template react-ts
npm install @monaco-editor/react lucide-react
npm install -D tailwindcss postcss autoprefixer
npx tailwindcss init -p
```

### `Frontend/src/` Folder Structure & 2-Person Ownership

Separating components into `ide/` (Person A) vs `auth/`, `proctoring/`, `admin/`, `issues/` (Person B) prevents Git merge conflicts:

```text
Frontend/
├── package.json
├── vite.config.ts
├── tailwind.config.js
├── .env.example                          # VITE_API_BASE_URL=http://localhost:8080
└── src/
    ├── main.tsx
    ├── App.tsx                           # [SHARED] AuthProvider + Role/Status View Router
    ├── index.css                         # Tailwind directives + Monaco remote cursor CSS classes
    ├── api/
    │   ├── types.ts                      # [SHARED] TypeScript interfaces matching API_CONTRACT.md
    │   └── client.ts                     # [SHARED] Typed fetch wrapper, Bearer header & global error trap
    ├── context/
    │   └── AuthContext.tsx               # [PERSON B] Token, User, Policy state + 1s /api/auth/me poll
    ├── components/
    │   ├── auth/                         # [PERSON B]
    │   │   ├── LoginPage.tsx             # Login / Student Register tabs + Subnet error display
    │   │   └── WaitingLobby.tsx          # PENDING_APPROVAL screen + 1s polling status indicator
    │   ├── proctoring/                   # [PERSON B]
    │   │   ├── KioskGuard.tsx            # Fullscreen entry gate + debounced blur/visibility listener
    │   │   └── LockoutOverlay.tsx        # Unclosable Red-Screen LOCKED_OUT overlay + 1s unlock poll
    │   ├── ide/                          # [PERSON A]
    │   │   ├── StudentWorkspace.tsx      # 4-zone IDE workbench shell & Top Command Bar
    │   │   ├── DirectoryExplorer.tsx     # Pre-order tree, Post-order badges, Safe-Delete, BFS Blast Radius
    │   │   ├── CodeEditorPane.tsx        # Monaco editor, 1s anti-flicker sync, BST autocomplete, remote cursors
    │   │   └── CompilerConsolePanel.tsx  # Stdin/Stdout/Stderr, Linter/DFS banner, Call Stack & Watch Table
    │   ├── issues/                       # [PERSON B]
    │   │   ├── IssuesSidebar.tsx         # Max-Heap ranked issues + "+ New Issue" modal
    │   │   └── LeaderboardCard.tsx       # Ordered Scoreboard (#13) table
    │   └── admin/                        # [PERSON B]
    │       ├── AdminDashboard.tsx        # TA Control Center shell & tab navigation
    │       ├── LiveConfigPanel.tsx       # 8 Live config.bin toggles + subnet + GitHub PAT input
    │       ├── RosterTable.tsx           # Merge-Sorted Student Roster + Approve/Lock/Unlock buttons
    │       ├── ProctorAlertsPanel.tsx    # Max-Heap violation alerts (severity 95) + Resolve/Unlock actions
    │       ├── AuditChainPanel.tsx       # Doubly Linked List viewer + "Verify Integrity" button
    │       └── BlacklistManager.tsx      # Banned STL/network token manager (GET/POST/DELETE)
```

---

## 2. Design System & Visual Language

CodeForge adopts a **VS Code Dark+** aesthetic with high-contrast semantic exam status colors so proctoring states are unmistakable.

### Color Tokens
| Token Role | Hex | Tailwind Class | Usage |
| :--- | :--- | :--- | :--- |
| **App Shell / Sidebars** | `#18181B` | `bg-zinc-900` | Explorer, Issues sidebar, TA panels |
| **Editor Surface** | `#1E1E1E` | `bg-[#1E1E1E]` | Monaco editor surface (`vs-dark`) |
| **Elevated Cards / Modals** | `#27272A` | `bg-zinc-800` | Modals, top bar, active tabs |
| **Hairline Borders** | `#3F3F46` | `border-zinc-700` | Panel dividers |
| **Primary Accent** | `#3B82F6` | `bg-blue-600` / `text-blue-400` | Active buttons, Compile & Run, selected files |
| **Status: `APPROVED` / Pass** | `#10B981` | `text-emerald-400` / `bg-emerald-500/15` | Approved badge, Audit integrity valid |
| **Status: `PENDING_APPROVAL`** | `#F59E0B` | `text-amber-400` / `bg-amber-500/15` | Waiting lobby badge, compile warnings |
| **Status: `LOCKED_OUT` / Error** | `#DC2626` | `bg-red-700` / `text-red-400` | Red-screen lockout, compiler errors, linter block |
| **Status: `READ_ONLY` Freeze** | `#8B5CF6` | `text-violet-400` / `bg-violet-500/15` | Global `workspace_lock_readonly` exam freeze banner |

### Typography & Workbench Layout
- **UI Font:** `Inter, system-ui, sans-serif` (13px–14px dense IDE controls).
- **Code & Metrics Font:** `'JetBrains Mono', 'Fira Code', ui-monospace, monospace` (14px in Monaco & Console).
- **Desktop Layout Minimum:** Optimized for `>= 1280px` lab displays; 4-zone Student IDE layout (`Top Bar 48px`, `Left Explorer 260px`, `Center Editor + Bottom Drawer flex-1`, `Right Issues/Leaderboard 300px`, collapsible sidebars for narrower `1024px` windows).

---

## 3. State Architecture & View Routing

`App.tsx` renders purely from `AuthContext` without external router complexity:

```text
AuthContext State
  ├── token == null                        ──▶ <LoginPage />
  ├── user.role === 'admin'                ──▶ <AdminDashboard />
  ├── user.approval_status === 'LOCKED_OUT'──▶ <LockoutOverlay /> (over/instead of IDE)
  ├── user.approval_status === 'PENDING_APPROVAL' ──▶ <WaitingLobby />
  └── user.approval_status === 'APPROVED'  ──▶ <KioskGuard><StudentWorkspace /></KioskGuard>
```

- **Token Persistence:** Store bearer token in `sessionStorage` (tab-isolated so opening Window 1 as TA and Window 2 as Student in the same browser during Viva demo does **not** overwrite each other's tokens!).

---

## 4. Screen-by-Screen & Component Specifications

### 4.1 Auth Screen (`LoginPage.tsx` — Person B)
- Toggle tabs: **Student Login** | **Student Register** *(Admin uses Login tab with seeded `admin` credentials)*.
- Inputs: `username` (roll number e.g. `BSCS25067`), `password`.
- **No role selector in Register UI:** Matches backend security rule forcing `ROLE_STUDENT`.
- Displays clear alert banners for `401 UNAUTHORIZED` and `403 SUBNET_BLOCKED` ("Your IP is outside the authorized exam lab subnet").

### 4.2 Waiting Lobby (`WaitingLobby.tsx` — Person B)
- Displays logged-in username, `PENDING_APPROVAL` amber pulse badge, and explanation ("Waiting for TA approval to enter the exam workspace...").
- Polls `GET /api/auth/me` every **1000 ms**.
- Automatically transitions into `KioskGuard` -> `StudentWorkspace` the moment `approval_status` flips to `"APPROVED"`, or `LockoutOverlay` if locked.

### 4.3 Fullscreen Entry Gate & Kiosk Lock (`KioskGuard.tsx` — Person B)
Because browsers forbid `document.documentElement.requestFullscreen()` without a direct user click, `KioskGuard` works in two stages when `policy.strict_screen_lock_mode === true`:
1. **Fullscreen Entry Gate Modal:** If `!document.fullscreenElement`, renders a crisp dark modal blocking editor interaction with one primary CTA button: **"Enter Fullscreen Exam Mode"** (which calls `requestFullscreen()` on click).
2. **Active Kiosk Listeners & 500ms Debounce:**
   - Attaches listeners to `document.visibilitychange`, `window.blur`, and `document.fullscreenchange` only after entering fullscreen (and while `strict_screen_lock_mode` is `true` and status is `APPROVED`).
   - **Critical Debounce Rule:** Pressing `Alt+Tab` or `Esc` often fires `blur`, `visibilitychange`, and `fullscreenchange` within milliseconds. Maintain a `violationInFlightRef` / `500ms` cooldown guard so only **one** `POST /api/violation` call fires per incident (avoiding artificial double-incrementing `violation_count`).
   - Immediately transitions local state to `LOCKED_OUT` on response.

### 4.4 Red-Screen Lockout Overlay (`LockoutOverlay.tsx` — Person B)
- Full-viewport fixed crimson overlay (`fixed inset-0 z-50 bg-red-950/95`), unclosable via keyboard/mouse.
- Displays: **"EXAM SESSION LOCKED"**, violation counter (`Violation #N`), last reason (e.g. `TAB_SWITCH` / `FULLSCREEN_EXIT`), and instruction to contact the Lab TA.
- Polls `GET /api/auth/me` every **1000 ms**. When the TA clicks **Unlock**, overlay disappears automatically and returns student to `KioskGuard`.

### 4.5 Student IDE Workbench (`StudentWorkspace.tsx` — Person A)

#### Top Command Bar
- **Left:** CodeForge logo + active file breadcrumb (`workspace / hello.cpp`) + `READ-ONLY` violet badge when `policy.workspace_lock_readonly === true`.
- **Center:** Live collaborator presence avatars/pills (`BSCS25067`, `BSCS25079`) derived from active cursors on the open file + Fullscreen status pill.
- **Right:** **Undo (`POST /api/undo`)**, **Compile & Run (`POST /api/compile`)** button (disabled with spinner while compiling or when read-only), **Logout** button.

#### Left Sidebar: Directory Explorer (`DirectoryExplorer.tsx` — Person A)
- Fetches `GET /api/files/tree?sort_by=...&order=...` on mount, file mutations, and every `2s`.
- **Pre-order Recursive Tree:** Indents nested folders/files with collapse chevrons.
- **Post-order Badges:** Displays rolled-up `total_lines L · total_bytes B` subtly right-aligned on every folder and file.
- **Sort Dropdown:** `Name`, `Lines`, `Bytes`, `Modified` (powered by backend Merge Sort).
- **Create File / Folder Modal:** Calls `POST /api/files/create` (`.cpp`, `.h`, or folder).
- **Safe-Delete Button:** Calls `DELETE /api/files/:id`. If `409 DELETE_BLOCKED` returns, displays an error toast listing `blockers` (e.g., `"Blocked: helper.h is still included by main.cpp"`).
- **BFS Blast-Radius Inspector:** Context button ("Check `#include` Blast Radius") calling `GET /api/deps/blast-radius?file_id=<id>&hops=3` and highlighting impacted `.cpp` files in amber badges inside the tree.

#### Center Pane: Monaco Editor (`CodeEditorPane.tsx` — Person A)
- Language: `cpp`, Theme: `vs-dark`, automatic layout resize.
- Read-only automatically whenever `policy.workspace_lock_readonly === true` or compilation/sync lock requires.
- **Anti-Flicker 1-Second Multi-User Sync Algorithm (Critical!):**
  1. Maintain `lastServerVersionRef`, `isDirtyRef`, `isApplyingRemoteRef`, and `debounceTimerRef`.
  2. When the user types in Monaco (`onChange`):
     - If `isApplyingRemoteRef.current` is `true`, ignore (prevents echo loop).
     - Otherwise mark `isDirtyRef.current = true` and schedule a **350 ms debounced** `POST /api/edit` (`REPLACE_FILE_LINES`), clearing `isDirtyRef` and setting `lastServerVersionRef = res.version` on success.
  3. On `1000 ms` `GET /api/editor/state?file_id=<id>` poll:
     - Always update remote cursor decorations (`editor.deltaDecorations`).
     - Update Monaco model text **ONLY IF** `res.version > lastServerVersionRef.current && !isDirtyRef.current`.
     - When applying remote text: save current `editor.getPosition()` / selection, set `isApplyingRemoteRef.current = true`, apply via `model.pushEditOperations` or `setValue` (restoring cursor safely clamped to line bounds), then set `isApplyingRemoteRef.current = false`.
- **Live Collaborator Cursors:** Throttle `onDidChangeCursorPosition` at **300 ms** -> `POST /api/cursor`. Render remote users' `cursors[]` (excluding self) using Monaco `deltaDecorations` with CSS `::after` colored pill labels (e.g., `BSCS25079`).
- **BST Autocomplete Provider:** Register `monaco.languages.registerCompletionItemProvider('cpp', ...)` once on mount. Extracts current word prefix at cursor, queries `GET /api/autocomplete?prefix=<word>`, and maps returned `suggestions[]` into Monaco `CompletionItem` list.
- **Error Decorations:** Convert `compileResult.errors[]` (`line`, `col`, `message`) into Monaco red squiggly markers via `monaco.editor.setModelMarkers(model, 'codeforge-gpp', markers)`.

#### Bottom Drawer: Compiler, Linter & Debugger Panel (`CompilerConsolePanel.tsx` — Person A)
Four compact tabs:
1. **Console:** `stdin` textarea (sent in `POST /api/compile`) + terminal output displaying `stdout`, `stderr`, exit status, and `2s Timeout` warning badge if `timed_out === true`.
2. **Problems (`N`):** Structured list from `errors[]`; clicking any row calls `editor.revealLineInCenter(line)` and focuses `line:col`. Also displays a prominent red guard banner if `linter_blocked` (showing offending Bloom Filter token & reason) or `circular_include` (showing `cycle_path` e.g. `a.h -> b.h -> a.h`).
3. **Call Stack (`std::stack`):** Table/stack view rendering `call_stack[]` (`function`, `file`, `line`).
4. **Watch Variables (`std::unordered_map`):** Key-value inspector rendering `watch_vars`.

#### Right Sidebar: Issues & Leaderboard (`IssuesSidebar.tsx` & `LeaderboardCard.tsx` — Person B)
- **Max-Heap Bug Issues:** Polls `GET /api/issues` every `2s`. Displays severity badge (`1–100`), GitHub badge `#N` (when `github_issue_number > 0`), title, author, and `+ Report Issue` modal (`POST /api/issues`). *(Students never see proctor violation alerts here).*
- **Live Scoreboard:** Collapsible/tabbed Leaderboard displaying rank, `username`, `passed_tests`, and `lines_committed` from `GET /api/leaderboard`.

---

### 4.6 TA / Admin Proctoring Control Center (`AdminDashboard.tsx` — Person B)

Accessible exclusively when `user.role === 'admin'`. Organized into clean top-tabbed / multi-column dashboard panels:

1. **Live 8-Setting `config.bin` Control Panel (`LiveConfigPanel.tsx`):**
   - Immediate toggle switches for Settings #1–#4 & #7:
     - Require Admin Approval (`require_admin_approval`)
     - Strict Screen Lock Mode (`strict_screen_lock_mode`)
     - Enforce Subnet Network Lock (`enforce_subnet_network_lock`)
     - Global Read-Only Exam Freeze (`workspace_lock_readonly`) — styled prominently in violet/red warning style
     - Strict DSA Bloom Linter (`strict_dsa_linter_enabled`)
   - Numeric inputs for Settings #5–#6 & #8:
     - Max Actions (`max_edits_per_window`) & Window Seconds (`rate_limit_window_sec`)
     - GitHub Sync / Demo Bots Mode (`github_sync_and_bots_mode`)
   - Text inputs for `allowed_subnet_prefix`, `github_repo_slug`, and masked password field for `github_pat` (shows `"PAT Configured"` green pill if `has_github_pat === true`).
   - Clicking **Save Policy** calls `PUT /admin/config` and shows instant confirmation toast.

2. **Merge-Sorted Student Roster (`RosterTable.tsx`):**
   - Polls `GET /admin/roster?sort_by=...&order=...` every `2s`.
   - Clickable column headers (`Username`, `Violations`, `Tests Passed`, `Lines Committed`) toggling `asc`/`desc` backed by server Merge Sort.
   - Displays status pill (`PENDING_APPROVAL` amber, `APPROVED` emerald, `LOCKED_OUT` crimson), `bound_ip`, and row action buttons:
     - `Approve` (for Pending)
     - `Lock` (for Approved)
     - `Unlock` (for Locked Out — bright emerald quick button)
     Calling `POST /admin/users/action`.

3. **Max-Heap Proctor Alerts & Issues Triage (`ProctorAlertsPanel.tsx`):**
   - Polls `GET /api/issues` every `2s`.
   - Highlights `is_proctor_alert === true` rows (`severity: 95`) with crimson alert icon at the top of the list (via Max-Heap ordering).
   - Provides quick **Unlock Student** (if linked) and **Resolve (`POST /api/issues/:id/resolve`)** buttons.

4. **Tamper-Evident Audit Chain (`AuditChainPanel.tsx`):**
   - Displays `GET /admin/audit` chronological log (`event_id`, timestamp, actor, `event_type`, `details`, truncated `curr_hash`).
   - Features prominent **"Verify Integrity"** button calling `GET /admin/audit/verify`:
     - Green Banner: `"Integrity Verified — 42/42 Audit Chain Nodes Intact"`
     - Red Tamper Alert: `"TAMPER DETECTED at Event #N!"`

5. **Banned Token Blacklist Manager (`BlacklistManager.tsx`):**
   - Lists `GET /admin/blacklist` rules (`std::stack`, `<sys/socket.h>`, `system(`, etc.).
   - Add form (`POST /admin/blacklist`) with `token` and `reason` + Deactivate button (`DELETE /admin/blacklist/:id`).

---

## 5. Typed API Client (`src/api/client.ts`) & Global Error Handling

- **Automatic Auth Header:** Reads token from `sessionStorage` and attaches `Authorization: Bearer <token>` on every call except `login`/`register`/`ping`.
- **Centralized Status Handling:**
  - `401 UNAUTHORIZED` -> Invokes global `onUnauthorized()` callback (clears token, returns to `LoginPage`).
  - `403 LOCKED_OUT` -> Forces `AuthContext` user state to `LOCKED_OUT` immediately without waiting for the next `1s` poll.
  - `403 PENDING_APPROVAL` -> Forces `WaitingLobby`.
  - `403 WORKSPACE_READONLY` -> Updates `policy.workspace_lock_readonly = true` and shows toast `"Exam is currently in Read-Only mode"`.
  - `409 DELETE_BLOCKED` -> Returns structured `blockers[]` to `DirectoryExplorer` toast.
  - `429 RATE_LIMITED` -> Displays amber toast `"Slow down — action rate limit reached"` without dropping edits silently.
  - Network failure (`fetch` rejects) -> Shows non-destructive `"Reconnecting to CodeForge backend..."` banner until `1s` poll succeeds again.

---

## 6. Frontend End-to-End Verification Script (2-Window Viva Test)

Run this live walkthrough once `Frontend/` and `Backend/` are both running:
1. Open **Browser Window 1** (`http://localhost:5173`, normal tab) -> Log in as `admin` (`ROLE_ADMIN`). Verify **TA Control Center** renders 8 settings, empty/default roster, and `Verify Integrity` passes.
2. Open **Browser Window 2** (`http://localhost:5173`, separate tab or incognito window) -> Register student `BSCS25067`. Verify student lands in **`WaitingLobby`** (`PENDING_APPROVAL`).
3. In Window 1 (TA) -> Refresh/wait `2s` for roster -> Click **Approve** for `BSCS25067`.
4. In Window 2 (Student) -> Within `1s`, `WaitingLobby` advances to Fullscreen Entry Modal -> Click **"Enter Fullscreen Exam Mode"** -> `StudentWorkspace` loads `hello.cpp`.
5. Verify **Editor & IntelliSense**: Type `std::vec` -> verify BST autocomplete suggests `std::vector`. Edit code and click **Undo** -> verify `POST /api/undo` reverts only that user's edit.
6. Verify **Bloom Filter Toggle**: Write `#include <stack>` and click **Compile & Run** -> verify Linter Alert banner blocks compilation; in Window 1 toggle `strict_dsa_linter_enabled` OFF and save -> in Window 2 click **Compile & Run** again -> compiles cleanly!
7. Verify **Red-Screen Lockout**: In Window 1 toggle `strict_screen_lock_mode` ON -> in Window 2 press `Alt+Tab` or `Esc` -> screen turns bright **RED (`LOCKED_OUT`)** and Window 1 Max-Heap sidebar immediately surfaces the `severity: 95` alert at index `0`.
8. In Window 1 -> Click **Unlock** on `BSCS25067` -> Window 2 automatically clears the red screen within `1s` and resumes coding.
