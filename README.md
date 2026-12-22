# QFG — Frame Generation (0.1.0, early prototype)

External 2X frame generation: Windows Graphics Capture + Direct3D 11 block-matching interpolation.
No game injection, no third-party libraries (Windows SDK only).

## Build
    cmake -B build -A x64
    cmake --build build --config Release
    ctest --test-dir build -C Release --output-on-failure

## Use
Run QFG.exe, focus a windowed/borderless game, press Ctrl+Alt+Q. Ctrl+Alt+F toggles generation.
Put the preview window on a second monitor. Cap the game at half the monitor refresh rate.

## Status
IMPLEMENTED, not yet verified: window capture, 2X interpolation, simple pacing, live measurements, installer.
NOT STARTED: full UI, game library/profiles, benchmarks, upscaling, 3X/4X, vendor backends, logging, docs/.

## Limitations
- Motion search reaches about 46 px per frame; faster motion, occlusions and HUD text will show artifacts.
- Adds latency: the real frame is held back while the generated one is shown.
- Preview window only, not a fullscreen overlay. SDR only. Uses the default GPU. No device-lost recovery.
- "capture age" and "GPU" time are not end-to-end input latency.
