# Virtual camera transport (`danji::vcam`, M4.1)

The frame transport between `danjicam.exe` (producer, the user's session) and the
virtual camera source `danjicam_vcam.dll` (consumer, inside the Frame Server:
LocalService, session 0). ADR-0005; the design was proven in P3 (`docs/prototypes/P3.md`).

## Protocol (`include/danji/vcam/transport_protocol.h`)
- **Section** `Local\DanjiCamTransport.v1` and auto-reset **event** `Local\DanjiCamFrameReady.v1`, created by the app. The source opens them as `Session\<id>\...`; the app passes its session id as a camera attribute.
- **DACL:** SYSTEM, the user who runs the app, and LocalService. P3 used interactive users.
- **Layout:**
  - a 4 KB control block (`Layout`, `ProducerStatus`, `ConsumerStatus`, 3 `SlotHeader`s);
  - 3 frame slots, each big enough for 1920×1080 RGB32;
  - frames are tightly packed NV12 or RGB32, at most 1920×1080.
- **Publishing:** each slot is guarded by a seqlock (odd while written). The producer writes the slot after the latest, then publishes `latestSlot` and `latestSeq`, stamps its heartbeat and signals the event.
- **Consumer side:** the source writes the negotiated format and bumps `requestGeneration`; the app renders that format. The source also keeps delivery counters and its own heartbeat.
- **Liveness:**
  - the source shows its offline frame when the app's heartbeat is older than 500 ms;
  - a frame published more than 500 ms ago is stale;
  - `nowUs()` (steady clock, QPC) is the shared timeline.

## `TransportWriter` (app side, `include/danji/vcam/transport_writer.h`)
- **`create({nameSuffix})`:**
  - creates or reopens the objects;
  - fails with `DeviceBusy` if another live producer owns them;
  - continues the sequence numbers of a previous producer, so a source that kept the section open never sees them go back.
- **`request()`:** the validated consumer request (an invalid one reads as not streaming).
- **`consumerAlive()`, `counters()`:** consumer liveness and the source's delivery counters.
- **`beginFrame(format, w, h)` / `endFrame()`:** write straight into a slot, with no allocation.
- **`heartbeat()`:** call it on ticks without a frame.
- Destroying the writer clears the heartbeat, so the source turns offline at once.

## `TransportReader` (source side, `src/vcam/transport_reader.h`, private)
- **`connect(session, suffix)`:** at most one attempt every 500 ms.
- **`attach(view, bytes)`:** for tests.
- **`readLatest(expected, destination, now, &frame)`:** returns `Ok`, `Mismatch` (the app has not switched format yet) or `Unavailable` (being written, torn, stale, invalid, or the destination is too small).
- **`announce`, `count*`, `waitForFrame`:** the consumer side of the protocol.
- **Threat model:** the section is written by a user process, so the reader trusts nothing in it.
  - The layout is copied once and validated.
  - Slot fields are loaded once into locals and validated before use.
  - Copies are bounded by compile-time constants and by the destination, which may be bottom-up.
- **Tests:** `tests/unit/vcam/transport_test.cpp` runs 200,000 random and adversarial control blocks, plus a thread that rewrites fields during reads. Guard bytes around the destination must survive. With the bounds check removed, the test process crashes, so the test does detect overruns.
