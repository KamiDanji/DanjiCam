# core — `include/danji/core/types.h`

- `Clock`/`Timestamp`/`Duration`: `std::chrono::steady_clock`. QPC-backed on MSVC. The only time domain in the engine.
- `FrameId`: strongly-typed `uint64_t`. Strictly increasing per camera session, never reused in a process.
- `FrameRate`: rational. Use `fps()` only for display and governor math.
- `Error` / `Result<T>` / `makeError`: see ADR-0014. `platformCode` carries an `HRESULT` or Win32 error.

Planned for M0 (not yet declared): `BoundedQueue<T>` (capacity N, drop-oldest, returns the dropped item for pool recycling) and `LatestValue<T>` (single-slot, wait-free reader using `std::atomic<std::shared_ptr<const T>>`).
