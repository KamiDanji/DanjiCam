# src/vcam

Virtual camera (M4, ADR-0005). Owner: Claude.

- `danji_vcam` (static): the frame transport. `transport_writer.cpp` (app side, public header
  `include/danji/vcam/transport_writer.h`) and `transport_reader.cpp` (source side, private).
- `danjicam_vcam.dll` (M4.2, `source/`): the Media Foundation media source, loaded by the Frame Server. Static CRT, no `danji_core`.

API: `docs/api/vcam.md`.

See docs/ARCHITECTURE.md §4.
