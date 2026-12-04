# CodeForge Frontend (`frontend/`)

React + Tailwind CSS + Monaco Editor web application.

## Core Design Rules (from Implementation Blueprint)
1. **Strict API Contract**: All backend calls follow `../api_contract.md`.
2. **1-Second HTTP Polling (No WebSockets)**: Uses `setInterval(..., 1000)` to sync multi-user cursors, lock state, TA approval lobby status, and Max-Heap GitHub/Proctor issues.
3. **Exam Fullscreen Kiosk Mode**: Listens to `visibilitychange`, `blur`, and `fullscreenchange` events to immediately send `POST /api/violation` when a student tabs out or exits fullscreen.
