# compositor — `include/danji/compositor/compositor.h`

- **Threading.** The compositor lives on the compose thread (ARCHITECTURE §5), never the output thread.
  - `compose`, `captureBackgroundPlate` and `clearBackgroundPlate`: compose thread only. Other threads (UI, control) go through `app::EngineController`, which marshals them to the compose thread.
  - `requestDisappear`, `requestReappear` and `presence`: thread-safe. Requests are latched and applied by the next `compose`.
- `compose(input)` runs at most once per output tick and **never while `OutputSource::Clean` is selected** (bypass, EM-02). It records into the compose thread's deferred context. The Pipeline finishes the command list and publishes it, with the returned frame, to the output thread.
- Pipeline: camera → disappearance fill (matte × plate) → layers bottom to top → Processed RGBA16F at output resolution.
- `PresenceState` is owned here. It is **independent of `OutputSource`** (EM-04): toggling the output never changes presence, and changing presence never changes the output.
- `requestDisappear` / `requestReappear` can be called from any thread (the gesture action path runs on the control thread) and take effect on the next compose.
- The background plate is captured on request. Exposure and white balance should be locked first (capture controls).
- Errors return `Error`. The output thread then applies the fault policy (ARCHITECTURE §7.4). A compositor that stalls simply produces no package, and output continues on the same policy.
