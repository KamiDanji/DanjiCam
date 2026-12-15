# compositor — `include/danji/compositor/compositor.h`

- `compose(input)` is called on the render thread, at most once per output tick, and **never while `OutputSource::Clean` is selected** (bypass, EM-02).
- Pipeline: camera → disappearance fill (matte × plate) → layers bottom to top → Processed RGBA16F at output resolution.
- `PresenceState` is owned here. It is **independent of `OutputSource`** (EM-04): toggling the output never changes presence, and changing presence never changes the output.
- `requestDisappear` / `requestReappear` are callable from the control thread and take effect on the next compose.
- The background plate is captured on request. Exposure and white balance should be locked first (capture controls).
- Errors return `Error`. The router then applies the fault policy (ARCHITECTURE §7.4).
