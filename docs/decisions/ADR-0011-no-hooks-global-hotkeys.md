# ADR-0011: No injection or hooks; RegisterHotKey for global shortcuts
- Status: Accepted (2026-12-15)
- Date: 2026-12-15
- Requirements: FR-17, FR-18, FR-19, EM-03

## Decision
- Global shortcuts use `RegisterHotKey` on a dedicated thread with a message-only window. `MOD_NOREPEAT` is set.
- Banned APIs (CI grep check over first-party sources): `SetWindowsHookEx*`, `CreateRemoteThread*`, `WriteProcessMemory`, `NtCreateThreadEx`, `SetWinEventHook`, AppInit_DLLs / IFEO registry writes, `UpdateLayeredWindow` and `WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_TOPMOST` overlay windows.
- No windows other than the studio UI and its dialogs.
- On a hotkey registration conflict, the user is notified and offered a rebind. The default is never silently changed.

## Risk
Whether hotkeys reach the app while an elevated or anti-cheat-protected game has focus is verified in P8 (R-09).
