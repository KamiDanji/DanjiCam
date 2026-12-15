\# Danji Cam — Master Project Instructions



You are the lead engineer and software architect for Danji Cam.



Read the complete product specification in `docs/PRD.md` and the technical architecture in `docs/ARCHITECTURE.md` before implementing anything.



\## Product



Danji Cam is a native Windows virtual camera studio using a Logitech Brio 4K camera.



It processes camera footage locally, performs face/body/hand tracking, recognizes gestures and applies real-time cinematic anime-inspired visual effects.



The processed feed is delivered through a virtual camera to Discord.



\## Non-negotiable requirements



1\. Native Windows application.

2\. C++23.

3\. Qt 6 desktop UI.

4\. CMake + Ninja.

5\. GPU-accelerated rendering.

6\. Logitech Brio support.

7\. 4K capture with adaptive camera modes.

8\. 1080p60 virtual camera output target.

9\. Full body, face, hand and expression tracking.

10\. Gesture recognition and configurable mappings.

11\. Multiple simultaneous VFX layers.

12\. Persistent disappearance and gesture-controlled reappearance.

13\. Visual effect editor and custom asset importing.

14\. Native virtual camera output.

15\. Discord compatibility.

16\. Local processing without cloud dependencies.

17\. Gaming support including exclusive fullscreen and borderless fullscreen.

18\. No game injection, hooks or mandatory overlays.

19\. No effects rendered onto the desktop or game.

20\. Emergency clean-camera output toggle.



\## Emergency camera behavior



The output pipeline must support two independently selectable sources:



\- Processed: complete VFX-composited camera.

\- Clean: original camera feed without VFX.



The emergency toggle must bypass the compositor without stopping camera capture.



Default shortcut: Ctrl+Alt+0.



It must not be confused with the disappearance state.



\## Architecture principles



\- Independent subsystems.

\- Explicit ownership and lifetimes.

\- RAII.

\- GPU resource reuse.

\- Bounded frame queues.

\- Monotonic timestamps.

\- No unnecessary CPU/GPU readbacks.

\- Testable components.

\- Clear error handling.

\- No unnecessary abstractions.



\## Development process



1\. Inspect the repository.

2\. Establish the architecture.

3\. Create and validate shared interfaces.

4\. Build the project foundation.

5\. Implement camera capture and preview.

6\. Integrate tracking.

7\. Integrate VFX.

8\. Integrate virtual camera output.

9\. Complete studio UI.

10\. Optimize and release.



Do not attempt to implement the entire application in one pass.



Maintain:

\- `docs/ARCHITECTURE.md`

\- `docs/PRD.md`

\- `docs/decisions/`

\- `docs/api/`

\- `docs/DEVELOPMENT\_STATUS.md`



Every milestone must compile, have appropriate tests and include documentation.



Antigravity owns UI and VFX specialist implementation. Coordinate through documented interfaces, isolated branches and reviewed pull requests.



Your immediate responsibility is M0: architecture, project bootstrap, dependency configuration, CI and a working Windows build.

