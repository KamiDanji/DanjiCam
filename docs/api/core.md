# core — `include/danji/core/types.h`

- `Clock`/`Timestamp`/`Duration`: `std::chrono::steady_clock`. QPC-backed on MSVC. The only time domain in the engine.
- `FrameId`: strongly-typed `uint64_t`. Strictly increasing per camera session, never reused in a process.
- `FrameRate`: rational. Use `fps()` only for display and governor math.
- `Error` / `Result<T>` / `makeError`: see ADR-0014. `platformCode` carries an `HRESULT` or Win32 error.

Planned for M0 (not yet declared): `BoundedQueue<T>` (capacity N, drop-oldest, returns the dropped item for pool recycling) and `LatestValue<T>` (single-slot, latest-wins).

`LatestValue<T>` progress guarantee: readers and the writer **never wait on producer work** (inference, composition, I/O). An internal lock (`std::mutex`, SRWLOCK-based on MSVC) guards only an O(1) `shared_ptr` copy or swap. No allocation or user code runs under it, and the replaced value is destroyed outside it. This is **not** wait-free. Neither is `std::atomic<std::shared_ptr<T>>` on MSVC, which uses an internal spinlock. The worst-case wait is a few pointer operations, which is acceptable on the output and compose paths.
