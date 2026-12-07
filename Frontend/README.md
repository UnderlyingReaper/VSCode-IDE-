# CodeForge Frontend (`Frontend/`)

React + TypeScript + Tailwind CSS + Monaco Editor web application.

## Core Design Rules
1. **Strict API Contract & UI Spec**: All backend calls follow [`docs/API_CONTRACT.md`](../docs/API_CONTRACT.md) and component behaviors follow [`docs/FRONTEND_SPEC.md`](../docs/FRONTEND_SPEC.md).
2. **1-Second HTTP Polling (No WebSockets)**: Uses `setInterval(..., 1000)` to sync multi-user cursors, lock state, TA approval lobby status, and `2000ms` polling for Max-Heap GitHub/Proctor issues.
3. **Exam Fullscreen Kiosk Mode**: Listens to `visibilitychange`, `blur`, and `fullscreenchange` events (debounced at `500ms`) to immediately send `POST /api/violation` when a student tabs out or exits fullscreen.
