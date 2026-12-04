# Person B Subsystems (`storage/`, `proctoring/`, `issues/`)

Owned by **Person B (Aashir Khan — BSCS25079)**.
Uses C++17 STL containers directly + `std::fstream` binary byte-offset seeks:

- **`storage/`**:
  - `binary_manager.hpp`: Reads/writes the 12-byte `"CFRG"` header (`CFRGHeader`) and performs $O(1)$ fixed-size byte-offset seeks (`12 + index * sizeof(Record)`) on `config.bin`, `users.bin`, `files.bin`, `issues.bin`, and `blacklist.bin`.
- **`proctoring/`**:
  - `session_manager.hpp`: **Hash Table** (`std::unordered_map`) tracking active sessions (`PENDING_APPROVAL`, `APPROVED`, `LOCKED_OUT`), IP subnet verification, live multi-user cursors (`row`, `col`, `file`), and per-account **X actions per Y seconds** rate limiting.
  - `config_manager.hpp`: Live in-memory + `config.bin` manager for all 8 Admin/Proctor settings (`GET/PUT /admin/config`).
  - `audit_chain.hpp`: **Doubly Linked List** (`std::list<AuditNode>`) storing commits and proctor events (`Approved`, `Tab-Switched`, `Locked`, `Unlocked`) with rolling predecessor hashes and a `verifyIntegrity()` check.
  - `linter_guard.hpp`: **Bloom Filter** (`std::bitset<8192>` + 3 hash seeds) backed by an exact `std::unordered_set<std::string>` loaded from `blacklist.bin` to block banned tokens (`std::stack`, `<sys/socket.h>`, `system()`).
- **`issues/`**:
  - `issue_triage.hpp`: **Max-Heap** (`std::priority_queue<IssueRecord, ...>`) ordering open bugs and TA violation alerts by severity (`1-100`), persisted to `issues.bin`, plus optional GitHub REST API mirroring.
  - `roster_sorter.hpp`: **Merge Sort** (`std::stable_sort` / custom merge helper) sorting TA student rosters and explorer files by line count, passed tests, violation count, or timestamp.
  - *(Optional / Low Priority)*: Leaderboard (`std::set` / AVL), Time-Travel Skip List (`edits.log` + `edits.idx`), Huffman Archive (`snapshots.huff`).
