# ADR-0014: Error handling with std::expected at subsystem boundaries
- Status: Accepted (2026-12-15)
- Date: 2026-12-15

## Decision
- Public subsystem functions that can fail return `danji::Result<T>` (`std::expected<T, danji::Error>`).
- Exceptions are not thrown across subsystem boundaries. Qt and STL exceptions are caught at the edges. COM `HRESULT` is converted at the call site with context (`Error::fromHResult`).
- Programmer errors (violated preconditions) assert in debug builds and are logged in release builds.
- Per-frame paths never allocate error strings on success.
