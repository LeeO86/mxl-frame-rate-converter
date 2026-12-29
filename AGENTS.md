# Agent notes

- Read `SPECIFICATION.md` and `IMPLEMENTATION_PLAN.md` before changing behaviour. Record every deviation in the plan, numbered.
- C++20 and CUDA, CMake. One process, one video input, one video output.
- Own code only: nothing is copied from other frame-rate converters, so the MIT licence stays clean.
- `frc-core` (timing, v210) needs neither CUDA nor libmxl; `unit-tests` run anywhere. `frc-engine` and `gpu-tests` need CUDA; `gpu-tests` exits 77 without a GPU. `mxl-tests` and `tests/integration/sender_enable.py` need libmxl, no GPU.
- Every engine change: run `mxl-frc-eval` on the test clips and put the numbers in the PR. Keep a change only if no clip loses more than 0.1 dB, and look at crops (thin lines, picture border, crossing objects). The test clips are not in the repository and must never be added (their licence forbids it).
- Config precedence: environment > `FRC_CONFIG_FILE` (else `<FRC_STATE_DIR>/config.json`) > defaults. Invalid config exits 78; a port or another startup failure 75; SIGTERM 143.
- Lab: `mxl-frc-labtool feed` gives a 1080p flow (59.94, or `--rate R`) from a raw clip or a synthetic scene, `grab` saves output grains (`ffmpeg -f v210 -video_size 1920x1080 -i file`).
- NMOS: `src/nmos/node.cpp` (nmos-cpp, only with `FRC_WITH_NMOS`). AMWA tests run in CI with `tests/nmos/amwa.sh`; every non-Pass result must be listed with its reason in `tests/nmos/amwa-expected-off.json`.
- Web UI: `web/` (Vue 3 + Vite, one HTML file), embedded at build time by `cmake/EmbedFile.cmake`; shared look and helpers come from mxl-talktome-bridge. It only uses the REST API and the WebSocket `/api/v1/events`.
- Metrics prefix `mxl_frc_`. Ports 8200 (web) and 3352 (+1) NMOS.
- Public repository later: no internal host names, addresses or organisation references.
- Do not run an nmos-cpp registry on a shared lab network: its mDNS responder announces it and other nodes register to it.
