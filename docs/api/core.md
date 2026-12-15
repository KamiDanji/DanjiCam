# core — `include/danji/core/{types,bounded_queue,latest_value,log,subscription}.h`

- `Clock`/`Timestamp`/`Duration`: `std::chrono::steady_clock`. QPC-backed on MSVC. The only time domain in the engine.
- `FrameId`: strongly-typed `uint64_t`. Strictly increasing per camera session, never reused in a process.
- `FrameRate`: rational. Use `fps()` only for display and governor math.
- `Error` / `Result<T>` / `makeError`: see ADR-0014. `platformCode` carries an `HRESULT` or Win32 error.
- `Error::fromHResult(hr, context)` / `makeHResultError`: build an `Error` from a failed `HRESULT` with the system message appended. Device-removed codes map to `DeviceLost`. The header takes `int32_t`, so `types.h` stays free of Windows headers.
- `BoundedQueue<T>` (`bounded_queue.h`): fixed capacity, FIFO, multi-producer/multi-consumer. `push` evicts and **returns** the oldest item when full, so pooled frames can be recycled and back-pressure never reaches the camera. Storage is allocated once, so push and pop never allocate.
- `LatestValue<T>` (`latest_value.h`): single-slot, latest-wins mailbox of `shared_ptr<const T>`. `snapshot()` returns the value and a version that increases with every `store`. Consumers compare versions to detect fresh data, for example the output thread detecting a new Processed package (ARCHITECTURE §7.4).
- `Subscription` (`subscription.h`): move-only RAII handle for a callback registration. Destruction or `reset()` cancels it. **Every publisher that hands one out must guarantee** that when cancellation returns, the callback is not running and will not run again. The exception is cancelling from inside the callback itself, which must not wait (no self-deadlock).
- Logging (`log.h`): `log::init(Options)` once at startup, then `log::info(...)` and the other levels from any thread. The facade sits over spdlog. Sinks: debugger output, optional console, and an optional rotating file. Call `log::shutdown()` after worker threads have joined.

`LatestValue<T>` progress guarantee: readers and the writer **never wait on producer work** (inference, composition, I/O). An internal lock (`std::mutex`, SRWLOCK-based on MSVC) guards only an O(1) `shared_ptr` copy or swap. No allocation or user code runs under it, and the replaced value is destroyed outside it. This is **not** wait-free. Neither is `std::atomic<std::shared_ptr<T>>` on MSVC, which uses an internal spinlock. The worst-case wait is a few pointer operations, which is acceptable on the output and compose paths.
