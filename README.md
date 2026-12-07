# CodeForge — Collaborative & Exam-Proctored Browser C++ IDE

> **Course:** Data Structures & Algorithms (Option B) — Group #3 Final Project  
> **Stack:** React 18 + TypeScript + Tailwind CSS + Monaco Editor (`Frontend/`) · C++17 Single-Worker Backend (`Backend/` with `cpp-httplib`, `nlohmann/json`, sandboxed `g++`, and `"CFRG"` raw binary persistence)

A real-time collaborative and exam-proctored C++ browser IDE featuring TA connection approval, automatic tab-switch and outside-subnet screen lockouts, a sandboxed `g++` compiler wrapper with error highlighting and debugging state, BST prefix IntelliSense, and a live GitHub Issues and TA Proctor Alert sidebar.

---

## Team & Subsystem Ownership

| Member | Roll Number | Owned Subsystems |
| :--- | :---: | :--- |
| **Abdullah Saeed (Person A)** | `BSCS25067` | Core HTTP/Worker Engine (`Backend/include/core/`), Editor/Directory Tree/BST/BFS/DFS (`Backend/include/editor/`), Sandboxed `g++` Compiler (`Backend/include/compiler/`), Student IDE Workbench (`Frontend/`) |
| **Aashir Khan (Person B)** | `BSCS25079` | `"CFRG"` Raw Binary Persistence (`Backend/include/storage/`), Auth/Subnet/Config/Audit/Bloom Filter (`Backend/include/proctoring/`), Max-Heap Issues/Merge Sort/GitHub Sync/Scoreboard (`Backend/include/issues/`), Auth/Kiosk Lock/TA Control Center (`Frontend/`) |

---

## Documentation Index (`docs/`)

| Document | Purpose |
| :--- | :--- |
| [Product Requirements Document (`PRD.md`)](./docs/PRD.md) | Product vision, user personas, functional/non-functional requirements, MoSCoW scope, and Viva demo gates. |
| [System Architecture & Design Doc (`DESIGN_DOC.md`)](./docs/DESIGN_DOC.md) | Single-worker concurrency model, 15-DSA priority matrix, C++17 module designs, `"CFRG"` binary schema, and beginner crash course. |
| [REST API Contract (`API_CONTRACT.md`)](./docs/API_CONTRACT.md) | Shared JSON schemas, auth headers, rate-limit scope, error codes, and `RequestJob::action` registry. |
| [Security & Access Control (`SECURITY_AND_ACCESS.md`)](./docs/SECURITY_AND_ACCESS.md) | RBAC matrix, student lockout state machine, `g++` sandbox rules, path traversal guards, audit hash chain, and security tests. |
| [Frontend Spec (`FRONTEND_SPEC.md`)](./docs/FRONTEND_SPEC.md) | React + Tailwind + Monaco architecture, anti-flicker `1s` polling sync, Kiosk guard, and TA dashboard spec. |
| [Master Progress Checklist (`checklist.md`)](./docs/checklist.md) | Phased execution tracker (Phases 0–7) and 12–13 Data Structures completion status. |

---

## Quickstart

### Tier 2 Backend (`Backend/`, Linux / WSL Ubuntu)

```bash
cd Backend
cmake -B build
cmake --build build -j
./build/codeforge_server
```

Verify the baseline server is alive:

```bash
curl -s http://localhost:8080/api/ping
# {"status":"alive"}
```

### Tier 1 Frontend (`Frontend/`, Phase 5+)

```bash
cd Frontend
npm install
npm run dev
```

Configure `VITE_API_BASE_URL=http://localhost:8080` in `Frontend/.env` when connecting to a local or remote Tier 2 backend.

---

## License

Licensed under the terms in [LICENSE](./LICENSE).
