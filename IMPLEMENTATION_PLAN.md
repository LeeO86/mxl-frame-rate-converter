# mxl-frame-rate-converter — Implementation plan

Follows `SPECIFICATION.md`. Each milestone ends with a check that can be run. Deviations from the spec are recorded at the end, numbered.

## M0 — Engine and evaluation tool

Goal: the GPU engine as a library, with a tool that measures it.

- `frc-core`: timing (§2.1, plain C++), the CUDA engine (§4: pyramid, block search, phase correlation, candidate choice, median, interpolation), v210 unpack and pack on the GPU, blend and nearest modes.
- `mxl-frc-eval`: raw 4:2:2 10-bit file in, drop-every-second-picture test, PSNR of motion and blend, ms per picture; optional crop dumps for a visual check.
- Unit tests (doctest): timing, v210 round trip. GPU tests skip with 77 without a GPU.
- CMake, `docker/Dockerfile` (build stage only), CI build without a GPU.

Check: `mxl-frc-eval` gives the prototype's numbers (§4.7) within 0.2 dB on the lab GPU; the unit tests pass in CI.

**Done 2026-11-27.** All 7 clips within 0.1 dB of the prototype, 11.6–15.4 ms per picture on one A16 GPU (SPECIFICATION §4.7). `gpu-tests`: v210 bit-exact through the GPU, α = 0 gives A, equal pictures stay bit-exact, synthetic scene 45.0 dB against 26.5 dB for blend. Not in M0: the CPU blend for the no-GPU fallback (§4.6) comes with M2.

## M1 — Quality

- Picture border: clamp vectors that point outside; check the edge crop.
- Thin lines and repeating structures: smoothness term in the candidate cost, phase-correlation peaks weighted by their height; check the beam crop of the structure clip.
- Occlusion, second try: only at vector edges, soft weights between the one-sided and the two-sided pick.
- Each change is kept only if no clip loses more than 0.1 dB and the crops look better.

Check: table of PSNR before and after, crops reviewed by the maintainer.

**Part 1 done 2026-11-27** (SPECIFICATION §4.4, §4.7):
- Root cause of the loop shapes on thin beams, measured block by block: some blocks on a thin beam matched the next beam (an alias 38 px off), and the per-component median then built vectors no block had chosen. Fix: 2 propagation passes with a capped smoothness term, and a true vector median. The loops and the face-outline glitch are gone in the crops; every clip within 0.03 dB of M0 or better (TunnelFlag +0.6, worst Crosswalk picture +1.9). Cost +1.4 to +4.3 ms per picture on one A16 GPU.
- Tried and dropped (numbers in PR #2): per-pixel mix of the 4 block vectors by local error (+0.1–0.3 dB, +10 ms, hides errors as gaps); wider block search on the middle levels (no gain); a cost for distance from the coarse field (+1.6 dB on the beams, −0.3 dB on people and flags); an outer check against P and N (−2 dB: motion is not straight over 6 frames in this test).

**Part 2 done 2026-11-27** (SPECIFICATION §4.3, §4.5, §4.7):
- The last loop: a group of blocks took flat sky from above the beam in A and from below it in B (cost 6 against 10–15 for the true motion, which bends a little), so the beam vanished. Their neighbours agreed with them, so propagation could not help. Fix: a consistency term against the block-search field at the source positions (weight 0.15, cap 64 px). TunnelFlag +1.2 dB, RollerCoaster −0.07 dB, others ±0.03; the loop is gone, other crops unchanged; +0.1–0.4 ms.
- Occlusion: not done, see deviation 3.

M1 done.

## M2 — MXL function

- Reader (every grain, upload to the device ring), converter thread, TAI-paced writer (§2).
- Config, REST, status page, metrics, probes, exit codes.
- Docker image (CUDA runtime base, uid 1000), `publish` workflow to the private GHCR package.
- Lab: a 1080p59.94 source → converter → a look at the output; 1 h, 0 late grains.

Check: the lab run, `/metrics` numbers, a look at the output.

**Done 2026-11-27** (lab host, one A16 GPU, `FRC_DELAY_MS=80`, the Boat test clip looped by `mxl-frc-labtool feed`):
- 1 h run: 180,004 output pictures (50.00 Hz), 0 late, 0 repeated, 0 late fallbacks, 0 missing pairs, 0 input resyncs; 172,631 interpolated, 7,373 copied (α close to 0 or 1); convert 18.0 ms average, 24.9 ms max; no warnings or errors in the log.
- A look at grabbed output pictures: sharp, no double images.
- Without a GPU: blend on the CPU, 3.3 ms per picture, 0 late. Bad config exits 78, SIGTERM exits 143 in 0.9 s; a mode change over REST applies at once.
- The A16 needs `FRC_DELAY_MS=80`: it is about 4× slower than an A4000, and 50 ms leaves too little room for 18–25 ms per picture.

## M3 — NMOS and deployment

- nmos-cpp node, IS-05 receiver, sender, route persistence, BCP-007-03.
- AMWA tests (IS-04-01, IS-05-01, IS-05-02, BCP-007-03-01) in CI.
- `docker/docker-compose.demo.yaml`, `deploy/k8s/deployment.yaml`, `deploy/grafana/`.

Check: AMWA results; routing from a controller in the lab.

**Done 2026-11-28** (lab host, one A16, no registry: the lab network must not get one):
- The node: receiver `FRC In Video` (caps: v210, 1920×1080, 60000/1001, progressive), source, flow and sender `FRC Out Video` (50/1), group hints as §6.1, no custom tags.
- IS-05 by hand on the Connection API v1.2: activate → `running` at 18.1 ms per picture and `routes.json` saved; `master_enable: false` → `not_routed`; enable again → `running`; a flow id that is not a UUID → 400, route unchanged; SIGTERM → 143; after the restart the route is back in the converter and in the receiver's `active` document.
- NMOS port taken → exit 75. Unit tests 15 of 15.
- Full chain (closes deviation 5): mxl-test-player 1.3.1 (a test clip converted to ProRes 1080p59.94, looped) → converter → mxl-webrtc-monitor 1.4.2, all routed with IS-05, no registry. The monitor shows the 1080p50 output with the player's burn-ins, sharp, no double images. 10 min: 30,002 output pictures, 0 late, 0 repeated, 0 late fallbacks, 0 missing pairs, 0 input resyncs; 17.9 ms average, 23.9 ms max; no errors in the log.
- Found and fixed: the status page's mode menu was white with light text in WebKit (`color-scheme: dark` was missing).
- AMWA in CI (`tests/nmos/amwa.sh`, nmos-testing 9001851, nmos-cpp registry, DNS-SD off), all results Pass or listed with a reason in `tests/nmos/amwa-expected-off.json`:

  | Suite | Pass | Other (listed) |
  | --- | --- | --- |
  | IS-04-01 | 39 | 35: DNS-SD and IS-10 tests disabled, RTP-only tests, optional BCP-004-01 and BCP-002-02 items, 1 manual |
  | IS-05-01 | 53 | 28: RTP-only tests, tests replaced by auto tests, IS-10 |
  | IS-05-02 | 55 | 18: RTP receiver test, IS-10, set-up steps |
  | BCP-007-03-01 | 55 | 18: IS-10, set-up steps, 1 manual (MXL reading starts and stops on activation: checked in the lab above) |

  After SIGTERM the node and its device are gone from the registry.
- Found and fixed on the way: `NMOS_QUERY_PORT` had a fixed default of 3211, so with any other registry port the node looked for its registration on the wrong port and `/readyz` never turned ready. The default is now the registration port + 1, as in the sibling functions. The CI runner also needed disk space freed for the CUDA build image plus nmos-cpp.

M3 done.

## M4 — First test release

- Performance on an A4000-class GPU and on the lab GPU (`docs/performance.md`). Done.
- Smaller image: CUDA `base` plus cuFFT (2.43 → 0.84 GB). Done.
- Patent check of the method (maintainer): later; 0.1.0 is released without it while the repository is private.
- Release 0.1.0 (test) to the private package; platform test with the maintainer's OK.
- Live visual check (motion, double images): with the first deployment on the platform.
- Repository and package public after the maintainer's OK (after the patent check).

Platform functional test, 2026-11-29 (image git-94910d3, before 0.1.0): A4000 shared by time-slicing with two other real-time functions, synthetic 1080p59.94 feed from `mxl-frc-labtool`, NMOS registered, route set over IS-05.

| Run | Delay | Length | Average / max per picture | Late, repeated, fallback, missing, resyncs | Copied |
| --- | --- | --- | --- | --- | --- |
| 1 | 80 ms | 2.5 min | 12.2 / 20.6 ms | 0 | 4.0 % |
| 2 + 3 | 50 ms | 70 min (212,567 pictures) | 11.2 / 22.7 ms | 0 | 4.1 % |

- 0.38 % of the conversions took 20–30 ms, none more than 30 ms; the 50 ms delay covers them. The other functions on the GPU got no new late or missed frames.
- GPU memory did not grow over the hour. Logs: no warnings. After SIGTERM the node, sender and receiver were gone from the registry and the output flow was removed.
- Open: the visual check was a still picture only.
- CPU (0.71 core, above the 0.5-core target of §12): the converter thread spun a CPU core while it waited for the GPU (CUDA's default). It now sleeps while waiting (`cudaDeviceScheduleBlockingSync`). Lab, A16: 1.01 → 0.20 core; waking up costs about 0.5–1 ms per picture (max +2–3 ms), well inside the delay.

## 0.2 — Any rate pair, deinterlacing

Step 1, any progressive rate pair (SPECIFICATION §1, §2.1, §12):
- Input rate from the flow, output rate `FRC_OUTPUT_RATE` (23.98 … 60), delay rounded up to whole output pictures so coinciding pictures are exact copies.
- Unit tests: every pair of the 8 rates at TAI-sized indexes (α in [0, 1), A never steps back, α exact), copies for 25 → 50, drops only for 50 → 25, pass-through for equal rates.
- `mxl-frc-eval` 59.94p clips, 41 pictures: identical to M1 (no change to the engine path). Step 2 (30 → 60 kind), 81 pictures: Aerial 48.41, Boat 42.86, Crosswalk 39.80, DrivingPOV 39.77, FoodMarket 37.43, RollerCoaster 37.43, TunnelFlag 23.66 dB (blend 47.75, 26.83, 29.87, 34.29, 27.57, 32.88, 15.38). Step 3 (two of three rebuilt, the frame steps of 20p): 47.70, 40.30, 36.37, 36.74, 33.14, 35.35, 20.37 dB (blend 46.78, 24.49, 27.96, 32.13, 26.42, 31.43, 15.01).
- Lab: the rate-pair table in SPECIFICATION §12.

Step 2, deinterlacing 1080i50 / 1080i59.94 (SPECIFICATION §4.8):
- Own CUDA kernels: field cache of 8, motion from field differences, mix of the other fields' line (still) and an edge-directed spatial line (moving).
- First version lost to the plain line average on every clip (edge path −3.5 to −4.6 dB): wrong slants on the soft, finely textured clips. Fixed by clamping the slant result between the pixels above and below, and by taking a slant only on a real edge that it clearly matches better (ratio 0.2, vertical cost ≥ 40). Motion thresholds 8/32 codes (6/24 lost on Aerial and Boat; 10/40 lost on Crosswalk). Numbers in SPECIFICATION §4.8.
- GPU tests: a still picture split into fields comes back bit-exact; one field alone 50.6 dB. 1.2 ms per field on the A16.
- Lab (A16, delay 80 ms, Boat clip as fields from `mxl-frc-labtool feed --interlaced`): 1080i50 tff → 1080p50 and bff → 1080p50, 1080i59.94 → 1080p59.94: every output picture is a deinterlaced field, delay 120 / 117 ms, 4.1–4.3 ms average and 8.4 ms max per picture, 0 late, 0 repeated, 0 missing. Crops: no combing on the moving boat, smooth slanted edges.
- Open: no real interlaced camera material in the lab; the test fields come from progressive clips.

Step 3, interlaced input with rate conversion (SPECIFICATION §2.1, §4.8, §8, §9):
- Nothing new in the media path (the fields become pictures at the field rate, then step 1 runs); new: `conversion` in the status and as a metric, a `conversion` log line, and the fields are fetched and uploaded before the time per picture is taken (it counted the wait for the later fields: 40 ms for 1080i50 → 1080p25, which only copies; now 3.7 ms).
- Lab (A16, `FRC_DELAY_MS=80`, Boat clip as fields, 45 s each; the delay includes the two fields):

  | Run | Delay | Interpolated / copied | ms avg / max | Late → blend | Late, repeated output |
  | --- | --- | --- | --- | --- | --- |
  | 1080i59.94 → 1080p50 | 120 ms | 96 % / 4 % | 18.2 / 24.5 | 0 | 0, 0 |
  | 1080i50 → 1080p59.94 | 133 ms | 96 % / 4 % | 16.1 / 25.5 | 244 of 2,683 (9 %) | 0, 5 |
  | 1080i50 → 1080p25 | 120 ms | 0 % / 100 % | 3.7 / 7.0 | 0 | 0, 1 (start) |
  | 1080i59.94 → 1080p23.98 | 125 ms | 50 % / 50 % | 11.5 / 24.9 | 0 | 0, 1 (start) |
  | 1080i50 → 1080p50 | 120 ms | 0 % / 100 % | 3.5 / 7.1 | 0 | 0, 1 (start) |
  | 1080i50 → 1080p50, no GPU | 120 ms | line average + copy | 14.8 / 27.4 | 0 | 0, 0 |

- 59.94p output with interpolation is too much for the A16, as for progressive input (step 1). Crop of 1080i59.94 → 1080p50 (Crosswalk): no combing, no double images. `mxl_frc_conversion{input="1080i59.94",output="1080p23.98",deinterlace="motion_adaptive"} 1` as expected.

Parity with the sibling functions before 1.0.0:
- Web UI: Vue 3 single-file page (tabs Status, Settings, NMOS) instead of the hand-written page, embedded at build time, live status over the WebSocket `/api/v1/events`. Screenshots checked in the lab (dark, light, 420 px wide); fixed on the way: a lone panel in the status grid (now 2 × 2), stretched settings panels, uneven table rows, the default NMOS seed shown as empty.
- `deploy/monitoring/servicemonitor.yaml`; the release workflow creates the GitHub release on a `vX.Y.Z` tag (CHANGELOG section, image digest, deploy manifests).
- History scan before going public: no internal host names, addresses, ticket ids or organisation names; the names of the public test clips appear in tables and commit messages (no clips or frames).

## Deviations

1. 1.0 uses only the pictures A and B (§2.1, §4). The prototype's one-sided occlusion errors needed P and N but made the result worse, so they are off; P and N return with the occlusion work of M1. Minimum delay drops to one input frame plus processing; default 50 ms.
2. M1 "picture border" item dropped: the glitch seen in the prototype crops was at a face outline, not at the picture border; propagation fixed it.
3. M1 occlusion item dropped. The error maps of the worst test pictures show thin lines along all edges (zoom while driving, bending cloth), not bands at object edges. With only A and B there is no signal for which side is hidden; P and N need straight motion over 4 frames in the test (twice the real gap), which made them fail before. Revisit only if lab pictures show halos at object edges.
4. No separate input reader thread (§2): the converter thread reads A and B by index straight from the input flow's ring, which holds far more than the delay. This saves a host copy of every input picture and a thread; the GPU keeps a cache of 3 pictures (6 until the M2 simplifications).
5. M2 lab check with `mxl-frc-labtool` (a raw clip as a looped 1080p59.94 feed, and a grabber for the output) instead of mxl-test-player and mxl-webrtc-monitor: deterministic, no NMOS needed before M3. The full chain with the player and the monitor followed in M3 part 1.
6. Until M3 (now ended), NMOS was not built: `NMOS_ENABLE` was read and checked but ignored (a warning at start), and the route came from `routes.json` (or `POST /api/v1/config/import`).
7. 0.2: the coarse search range is not scaled for slower input (planned: up to ±16 at 1/16 scale for 25p). Measured with `--coarse-range 16`: no clip gained, in the step-2 and the step-3 test; Crosswalk −0.2/−0.3 dB and TunnelFlag −0.4 dB. The ±128 px at full size plus the phase correlation already cover 25p motion.
8. 0.2: `FRC_OUTPUT_RATE` applies after a restart, not "flow" as first written: a new rate is a new output flow and a new NMOS flow and source rate; a restart keeps that simple.
9. 0.2: the deinterlacer is motion adaptive, not motion compensated (the motion engine of §4 is not used for it). Motion compensation would need the field pairs' vectors and a second search per field; the adaptive path is 1.2 ms per field and wins where it matters (still detail). Revisit if pans on real interlaced material look soft.
