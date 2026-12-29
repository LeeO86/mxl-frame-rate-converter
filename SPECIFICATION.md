# mxl-frame-rate-converter — Specification

Status: 1.1.0 (since 1.0.0: any progressive rate pair, 1080i input; the 0.1.0 test release had 59.94 → 50)
Repository: `LeeO86/mxl-frame-rate-converter`
Aligns with: the media function guideline G1–G14 and the platform conventions as written out in `LeeO86/mxl-audio-mixer` SPECIFICATION Appendices A and B, and the siblings `LeeO86/mxl-scopes` (spec structure, CUDA notes), `mxl-color-corrector` (one input, one output, same raster), `mxl-multiviewer` (TAI-paced writer, flow re-open).

The key words MUST, MUST NOT, SHOULD, SHOULD NOT and MAY are used as in RFC 2119. Names that need a check before implementation are marked `TODO_`.

---

## 1. Purpose and scope

`mxl-frame-rate-converter` reads one MXL video flow at one frame rate and writes one MXL video flow at another frame rate. It builds the missing in-between pictures with motion compensation on an NVIDIA GPU, so moving pictures do not show the double images of a plain blend.

Formats: 1080p `video/v210`, any pair of the progressive rates 23.98, 24, 25, 29.97, 30, 50, 59.94 and 60, and 1080i50 or 1080i59.94 input, deinterlaced to full pictures at the field rate first (§4.8). The input rate comes from the input flow, the output rate from `FRC_OUTPUT_RATE`. The first target, and the most measured case, is **1080p59.94 in, 1080p50 out**.

Design principles:

1. **One input, one output per instance.** Same rule as the siblings.
2. **Time comes from TAI.** Input and output flows both carry TAI grain times. The output picture for time `t` is built from the input pictures around `t`. There is no clock recovery and no drift.
3. **No audio handling.** MXL audio has no frame rate. Audio flows stay as they are; the converter touches only video.
4. **GPU for the motion path.** Motion estimation and interpolation run in CUDA. Without a GPU the function still runs, with a blend fallback (§4.6), and says so.
5. **Own code.** Everything in this repository is written here and is MIT. No code from other frame-rate converters is copied.
6. **Platform conventions.** NMOS IS-04/IS-05 with BCP-007-03, env > file > defaults, REST on `WEB_PORT`, `/livez`, `/readyz`, `/metrics`, exit codes 0/75/78/143, GHCR image with the MXL revision label.

### 1.1 Stages

| Stage | Release | Content |
| --- | --- | --- |
| 1 | 1.0 (normative) | 1080p59.94 → 1080p50, v210, progressive. Motion path on CUDA, blend fallback. NMOS, REST, metrics, status page |
| 2 | 1.0.0 | Any pair of the progressive rates 23.98 … 60 with the same raster (§2.1) |
| 2b | later (informative) | `video/v210a` (key converted with the same vectors) |
| 3 | 1.0.0 | Interlaced input (1080i50, 1080i59.94): motion-adaptive deinterlacing, then any output rate (§4.8) |
| 4 | later (informative) | Interlaced output; UHD; quality modes (more candidates, larger search) |

Out of scope: audio, scaling, colour conversion, compressed flows, ST 2110 I/O.

---

## 2. Architecture

```
 NMOS controller
        │ IS-05 PATCH (mxl_domain_id, mxl_flow_id) on the one receiver
┌───────▼────────────────────────────────────────────────────────────┐
│ mxl-frame-rate-converter (C++20 + CUDA), one process, one node     │
│                                                                    │
│  converter thread (one CUDA stream)                                │
│    for each output time t: pick A, B around t − delay, read them   │
│    from the input flow's ring (mxlFlowReader), upload to a GPU     │
│    cache of 6 pictures, estimate motion A↔B, interpolate at α,     │
│    pack v210, download for the writer                              │
│        │                                                           │
│  output writer (TAI paced, at the output rate)                     │
│    mxlFlowWriter: commits grain N at its time                      │
│                                                                    │
│  nmos-cpp node · REST and web UI · /metrics                        │
└────────────────────────────────────────────────────────────────────┘
        │ one video/v210 flow at the output rate
        ▼
 any MXL reader
```

### 2.1 Timing

- Input picture `k` has the time `tin(k) = k × Tin` (TAI, MXL grain index; `Tin` = 1 / input rate, e.g. 1001 / 60000 s). Output picture `n` has `tout(n) = n × Tout` (e.g. 1 / 50 s). All arithmetic is on exact fractions, so there is no drift.
- The fixed conversion delay `D` (`FRC_DELAY_MS`, §7) is rounded up to whole output pictures, `D = m × Tout`. The output picture `n` shows the scene at the time `s = tout(n − m)`. The converter takes the input pictures `A = floor(s / Tin)` and `B = A + 1`, and the phase `α = (s − tin(A)) / Tin`, 0 ≤ α < 1.
- Why rounded: output pictures that fall exactly on an input picture then get `α = 0` and are exact copies. 25 → 50 copies every second picture and builds the others at `α = 0.5`; 50 → 25 only drops pictures; equal rates pass the pictures through, `D` later. With 50 ms at 50p the delay is 60 ms.
- `B` must be in the ring, so `D` MUST be at least one input frame plus the processing time. Default 50 ms. For interlaced input the input pictures are the fields, and the deinterlacer also needs the two fields after `B` (§4.8): `D` grows by two fields (40 ms at 50i) before the rounding. Only `A` and `B` are used; the neighbours `P = A − 1` and `N = B + 1` stay in the ring in case a later version handles occlusion (§4.5).
- 59.94 → 50 gives five output pictures for every six input pictures (exactly: 50 × 1001 / 60000). So each input pair is used at most once, and about one pair in six is not used. The motion search runs only for the pairs that are used. Upconversion (e.g. 25 → 50, 50 → 59.94) uses a pair once or more; downconversion with a whole ratio (50 → 25) never interpolates.
- When `α` is within `FRC_SNAP` (default 0.02) of 0 or 1, the output is a copy of the nearest input picture (no interpolation).
- Grain time of the output (open question 1): the output grain `n` is committed at `tout(n)` and carries the index `n`, its content shows the scene at `tout(n) − D`. Video is then `D` late against audio of the same time. The delay is reported in `/api/v1/status` and as a metric, so the platform can delay audio by the same amount.

### 2.2 Input

- The converter thread follows the routed flow like mxl-multiviewer §5.3: `not_routed`, `waiting`, `running`, `holding`, `no_signal`, `format_mismatch`, resync, flow re-creation. A flow that was removed or replaced under the same id is found by reading past the head while no new grain comes (MXL then compares the open flow with the file on disk); domain and flow are then opened again, and it counts as a resync. When several directories have the routed domain id and the flow (origin and mirror), the one where the flow is written now is used, then the origin; after 1 s without a new grain this is checked once a second, because a killed writer leaves its files. "Written now": the newest grain is younger than 500 ms, so two dead copies never swap. The age of the newest grain decides between `running`, `holding` (older than 3 input frames + `D`) and `no_signal` (older than `FRC_HOLD_MS` + `D`).
- It reads only the pictures it needs, `A` and `B`, by grain index straight from the input flow's ring; the ring holds `MXL_HISTORY_DURATION_NS` of pictures, far more than `D`. A picture is uploaded once into a GPU cache of 3 pictures (B of one pair is often A of the next, so it holds A, B and the next picture). After the upload the converter checks that the writer did not reuse the grain's slot meanwhile.
- A missing input picture (a gap, or one that arrives too late) means the pair cannot be built; the output takes the picture of the pair that is there and counts `pairs_missing_total`. With neither, the writer repeats.

### 2.3 Converter

- One CUDA stream, one thread. Per output picture: wait for the inputs (at most until the picture must start), motion search, interpolation, v210 pack, download into one of 4 output buffers.
- Budget: one output frame (20 ms at 50p, 16.7 ms at 59.94p) on average for each interpolated picture. The delay `D` gives slack for single slow frames. When the converter falls behind the writer, it drops to blend for that picture (§4.6) and counts `frames_fallback_total{reason="late"}`.

### 2.4 Output writer

- TAI paced like the multiviewer composer: for each output index `n`, wait until `tout(n)`, write the newest converted picture for `n` into the grain, commit with `validSlices = totalSlices`.
- If the picture for `n` is not ready, the writer repeats the last picture and counts `output_frames_repeated_total`. After `FRC_HOLD_MS` without a converted picture (at least `D`), and at once after a change of the route or with a wrong format, it writes black.
- IS-05 `master_enable: false` on the sender: the writer releases the flow, so MXL removes it from the disk (§6). The converter goes on. This is one thread and one flow: nothing else waits while a large flow is opened or removed.

---

## 3. Technology and build

- C++20 and CUDA 12, CMake ≥ 3.24. The CUDA code is built for sm_75 to sm_89 (Turing to Ada) plus PTX.
- MXL: the platform pin (`dmf-mxl/mxl` `release/v1.1` at `218ddaa0a08c12ffe75fc475ae65aa3d9eef16d7`), `-DMXL_ENABLE_FABRICS_OFI=OFF`.
- nmos-cpp: the siblings' commit (`fe303849527394b03bdedc8f161f377fe458bb62`).
- cuFFT (phase correlation). No other GPU library.
- Base image `nvidia/cuda:12.6.3-base-ubuntu24.04` plus cuFFT from the build stage (0.84 GB instead of 2.43 GB with the `runtime` image). Runs as uid/gid 1000.
- `frc-core`: the engine (CUDA) and the timing logic (plain C++). It links neither libmxl nor nmos-cpp, so the tests and `mxl-frc-eval` build without them.

---

## 4. The algorithm

All steps work on the luma of the two pictures `A` and `B`. Vectors are per 8×8 block, in pixels, as half-way vectors: a point `x` in the output picture at phase `α` comes from `x − α·v` in `A` and `x + (1 − α)·v` in `B`.

### 4.1 Pyramid and block search

- Luma pyramid of 5 levels (2× box down-scaling).
- Coarse level: full search ±8 px for each 8×8 block (sum of absolute differences). Each finer level: the vector of the coarser level ×2, then ±1 px.
- Result: one search vector per block.
- The range stays ±8 (±128 px at full size) for every input rate: with ±16 the drop-two-of-three test (§4.7, frame steps of 20p) gained nothing and two clips lost 0.2–0.4 dB.

### 4.2 Phase correlation

- Tiles of 64×64 px, stride 32, Hann window, cuFFT R2C / C2R.
- Normalised cross-power spectrum, inverse transform, the 3 highest peaks per tile (3×3 suppression), sub-pixel position by a parabola fit.
- Phase correlation finds the main motions of a region even when they are large or the texture repeats.

### 4.3 Candidate choice per block

- Candidates per block: the search vector, the vectors of the 8 neighbours, the phase-correlation peaks of the tiles that cover the block, the zero vector, and *projected* vectors (the forward vector at `block centre − α·v`, from the previous pair).
- Candidates closer than 0.3 px to one already in the list are dropped (on average about 8 are left).
- Cost of a candidate: the two-sided error `|A(x − α·v) − B(x + (1 − α)·v)|` over a 12×12 window around the block, bilinear sampling, plus a small penalty for long vectors (0.02 per pixel of length), plus a *consistency* term: `cons` (0.15) × the distance of `v` to the block-search vector (§4.1) at the place the block takes its pixels from in A, or in B (the smaller one, so an area seen on one side only pays once), capped at 64 px. Why: on a thin line over flat sky, a vector can take sky from above the line in A and sky from below it in B; sky matches sky, and the line vanishes. The block search there knows the real motion. Smoothness against the neighbours follows in §4.4. The zero vector gets a bonus (`FRC_ZERO_BONUS`), so still areas stay still.
- The best candidate is refined at ½ and ¼ px.
- One CUDA warp (32 lanes) per block; a warp shuffle sums the window.

### 4.4 Vector clean-up

- **Propagation with smoothness**, 2 passes: each block also tries the vectors of its 8 neighbours. The cost is the full cost of §4.3 plus `smooth` (5) × the mean distance to the neighbours' vectors, each distance capped at 8 px, so a real object edge pays a bounded amount. Vectors within 1 px count as the same; a block whose neighbours all agree is skipped.
  Why: on thin, repeating structures (a thin beam over flat sky, parallel beams) a block can match the *next* line better than its own. Its neighbours know the right motion; the smoothness term lets them win. Without it, the mix of right and wrong vectors draws the thin line twice (loop shapes).
- **3×3 vector median**: the one of the 9 vectors with the smallest summed distance to the others. A median per x and y component would build vectors that no block chose where two motions meet.

### 4.5 Interpolation

- Each pixel gets a vector by bilinear blend of the four nearest block vectors.
- The pixel is the mean of `A(x − α·v)` and `B(x + (1 − α)·v)`, weighted `(1 − α)` and `α`, sampled with a Keys cubic (A = −0.75) on Y, Cb and Cr (chroma at half the horizontal resolution, vector halved).
- Occlusion (areas seen in only one picture) is not handled in 1.0: one-sided picks hurt more than they helped in the prototype, and in the worst test pictures the errors are thin lines along edges (zoom, bending cloth), not bands at object edges (IMPLEMENTATION_PLAN.md, deviation 3).

### 4.6 Modes and fallback

`FRC_MODE`:
- `motion` (default): §4.1–4.5 on the GPU.
- `blend`: `(1 − α)·A + α·B`, on the GPU or the CPU.
- `nearest`: the input picture nearest to `s`, no new pictures (drops one in six).

Without a usable GPU, `motion` falls back to `blend` on the CPU, logs it once, sets `/api/v1/status` `mode_effective` and the metric `mode{mode="blend",reason="no_gpu"}`.

### 4.7 Quality measurement

The repository carries `mxl-frc-eval`: it reads a raw 4:2:2 10-bit file, drops every second picture, rebuilds it at α = 0.5 from its neighbours, and prints PSNR (luma) against the real picture, for `motion` and `blend`. This doubles the motion of the real case, so it is a hard test. Numbers on public 60p test clips (18 tests each, one A16 GPU; M0 = before §4.4's propagation, the vector median and the consistency term of §4.3):

| Clip | Blend dB | M0 dB | M1 dB | M1 worst picture dB | M1 ms per picture |
| --- | --- | --- | --- | --- | --- |
| Clip A | 49.7 | 49.7 | 49.7 | 47.1 | 13.1 |
| Clip B | 27.1 | 43.1 | 43.0 | 42.1 | 15.2 |
| Clip C | 29.0 | 39.7 | 39.7 | 37.1 (M0 35.2) | 19.1 |
| Clip D | 36.2 | 42.5 | 42.5 | 33.9 | 15.7 |
| Clip E | 27.7 | 37.5 | 37.7 | 32.4 | 18.0 |
| Clip F | 34.1 | 41.1 | 41.0 | 32.5 | 15.9 |
| Clip G | 15.5 | 22.5 | 24.2 | 21.7 | 20.2 |

PSNR changes little; the gain is visible: the loop shapes on thin beams (the last one removed by the consistency term) and the glitch at a face outline are gone (crops reviewed 2026-11-27).

The test clips are not in this repository (their licence does not allow it). The CI uses synthetic moving pictures (§13).

### 4.8 Deinterlacing (interlaced input)

MXL stores an interlaced flow as fields: one grain is one field (540 lines), at twice the frame rate of the flow definition; grain `2k` is the first field of frame `k` (the top field for `interlaced_tff`, the bottom field for `interlaced_bff`). The converter makes every field a full 1080-line picture at the time of that field, and then works on these pictures as on progressive input at the field rate (§2.1). 1080i50 to 1080p50 is then a deinterlacer alone; 1080i59.94 to 1080p50 adds the rate conversion.

For field `k`, with the fields `k−2 … k+2` on the GPU (a cache of 8 fields, each uploaded once):
- The lines of field `k` are copied.
- Each missing line gets two estimates:
  - **T (from time):** the mean of the same line in fields `k−1` and `k+1` (they have the other parity). Right where the picture is still, with the full vertical detail.
  - **S (from space):** the mean of the lines above and below in field `k`, along the edge direction that matches best (slants up to ±2 px per line, cost over 3 pixels). A slant is taken only on a real edge (the vertical costs at least 40 codes) and only when it costs less than 0.2 × the vertical. The result is clamped between the pixels just above and below, so a wrong slant on fine texture cannot invent a value.
- **Motion:** the largest of `|k−1 − k+1|` at the line and the differences of fields `k−2` and `k+2` against field `k` at the lines above and below, then the largest value in a window of 3 lines × 3 pixels. The mix weight goes from 0 (motion ≤ 8 codes: T) to 1 (motion ≥ 32 codes: S). Chroma uses the luma motion; its slants are ±1 px.
- A missing neighbour field (a gap, or not there in time) leaves the missing lines to S.
- Without a GPU, the CPU builds the missing lines as the average of the lines above and below (line average), then blends as in §4.6.

Quality: `mxl-frc-eval --deinterlace` splits each picture of a progressive clip into the field of its parity (picture `k` keeps its even lines when `k` is even), rebuilds the full pictures and compares them with the real ones. Public 60p test clips, 37 tests each, one A16 GPU, PSNR (luma) in dB:

| Clip | Line average | Edge (S only) | Adaptive |
| --- | --- | --- | --- |
| Clip A | 33.24 | 33.17 | 36.60 |
| Clip B | 35.91 | 35.77 | 36.55 |
| Clip C | 54.08 | 54.11 | 53.57 |
| Clip D | 38.70 | 38.61 | 38.64 |
| Clip E | 44.44 | 44.40 | 44.28 |
| Clip F | 50.49 | 50.71 | 50.73 |
| Clip G | 38.10 | 38.50 | 38.49 |

The clips are scaled down from 4K and therefore soft in the vertical: the line average alone reaches 33–54 dB. The adaptive path wins where the picture is still (clip A +3.4 dB) and stays within 0.5 dB of the line average where everything moves. Diagonal edges look smooth and moving objects show no combing (lab crops, 2026-12-06). GPU time: 1.1–1.2 ms per field.

---

## 5. Inputs

- One video receiver (BCP-004-01 caps, two constraint sets): `video/v210`, 1920×1080, progressive at any of 24000/1001, 24, 25, 30000/1001, 30, 50, 60000/1001, 60; or `interlaced_tff`/`interlaced_bff` at 25 or 30000/1001 (NMOS gives the frame rate; MXL's grains are the fields, §4.8).
- IS-05 as mxl-multiviewer §4.2: an activation with UUIDs is accepted even if the flow is not there yet (`waiting`, backoff 250 ms → 2 s); `master_enable: false` stops the reader (`not_routed`); the route is saved in `<FRC_STATE_DIR>/routes.json` and restored at start.
- A domain id can exist twice below the MXL root (origin and mirror): the directory that has the flow is used, then the one that is not a mirror.
- Another format or rate → `format_mismatch`, the output shows black and counts it.

## 6. Output

- One `video/v210` flow, 1920×1080, rate `FRC_OUTPUT_RATE` (default 50), in this process's own output domain.
- History: `MXL_HISTORY_DURATION_NS` (default 200 ms) for a new domain only.
- Domain id: with `MXL_OUTPUT_DOMAIN_ID` set, a directory whose `domain_def.json` has another id ends the start with 78 and nothing is written there. Without it, the id of the file is used and logged (`domain_id_mismatch`). Ids are compared as UUIDs.
- The sender follows IS-05 `master_enable` (BCP-007-03): `false` stops the writing and removes the flow, `true` writes the same flow id again, the first grain within 1 s. IS-05 `/active` and `/staged`, IS-04 `subscription.active`, the status, the metric and the disk agree; the sender, flow and source stay in NMOS. Only an activation changes it, never the signal. It is saved in `<FRC_STATE_DIR>/senders.json` (`{"senders":[{"output":1,"video":true,"enable":false}]}`) and restored at start; without the file, with a damaged one or with `NMOS_ENABLE=false` the sender is on. A flow left by a killed process is removed at the start, also when the sender is off (own domain id only). Every change is logged with the address of the client (`sender_enabled`, `sender_disabled`).
- `/constraints` lists the one domain and flow id. `auto` and `null` mean them, any other value is refused with 400 (staged, scheduled, at once, single and bulk).

### 6.1 NMOS resources and labels

| Resource | Label | Group hint |
| --- | --- | --- |
| Node | `NMOS_LABEL`, else `HOST_ID` | — |
| Device | `NMOS_LABEL` + ` frame rate converter`, else `MXL Frame Rate Converter` | — |
| Video receiver | `FRC In Video` | `FRC In:Video` |
| Video source, flow, sender | `FRC Out Video` | `FRC Out:Video` |

- UUIDv5 ids from `NMOS_SEED` with the names `mxl-frc/<seed>/node`, `/device`, `/domain`, `/in/video`, `/out/video/source`, `/out/video/sender`, `/out/video/flow/<w>x<h>p<rate>` (`1920x1080p50`, `1920x1080p59.94`: a new output rate gives a new flow id).
- No custom tags in 1.0 (a delay tag would need the maintainer's OK first).

---

## 7. Configuration

Precedence: environment > `FRC_CONFIG_FILE` (flat JSON) > defaults. An empty value means not set. Yes/no settings: `true`/`false`, `1`/`0`, `yes`/`no`, `on`/`off`, any case. Invalid configuration exits 78.

### 7.1 Function settings

| Key | Default | Apply | Meaning |
| --- | --- | --- | --- |
| `FRC_MODE` | `motion` | live | `motion`, `blend`, `nearest` (§4.6) |
| `FRC_OUTPUT_RATE` | `50` | restart | `23.98`, `24`, `25`, `29.97`, `30`, `50`, `59.94`, `60` (or a fraction such as `60000/1001`); a new output flow |
| `FRC_DELAY_MS` | 50 | restart | conversion delay `D` (§2.1), 40–200, rounded up to whole output pictures |
| `FRC_SNAP` | 0.02 | live | copy instead of interpolate near α = 0 or 1 |
| `FRC_ZERO_BONUS` | 1.5 | live | cost bonus of the zero vector |
| `FRC_GPU` | 0 | restart | CUDA device index |
| `FRC_HOLD_MS` | 1000 | live | `no_signal` after this long without a new grain |
| `FRC_STATE_DIR` | `/config` | restart | `config.json`, `routes.json`, `senders.json`; second name `STATE_DIR` (environment only, different values: 78) |
| `FRC_CONFIG_FILE` | empty | restart | flat JSON; empty uses `<FRC_STATE_DIR>/config.json` |

### 7.2 Platform settings

The sibling set, with these defaults: `MXL_DOMAIN_SCAN_PATH` `/Volumes/mxl`, `MXL_OUTPUT_DOMAIN_DIR` `/Volumes/mxl/frc-<seed-short>`, `MXL_OUTPUT_DOMAIN_ID`, `MXL_HISTORY_DURATION_NS`, `MXL_CLEANUP_ON_EXIT`, `NMOS_ENABLE`, `NMOS_REGISTRY_ADDRESS`/`_PORT`, `NMOS_QUERY_ADDRESS`/`_PORT` (default: the registry address and the registration port + 1), `NMOS_DNS_SD`, `NMOS_PORT` 3352, `NMOS_SEED` `<HOST_ID>-frc`, `NMOS_LABEL`, `NMOS_HOST_ADDRESS`, `NMOS_TAGS`, `WEB_ENABLE`, `WEB_PORT` 8200, `LOG_LEVEL`, `LOG_FORMAT`, `SHUTDOWN_TIMEOUT_S`. Same meaning as in mxl-scopes §8.2.

---

## 8. REST and web UI

| Method | Path | Purpose |
| --- | --- | --- |
| GET | `/api/v1/info` | version, MXL revision, GPU name and driver, CUDA version, NMOS node, device, receiver and sender ids |
| GET | `/api/v1/status` (also `/statusz`) | input (state, format such as `1080i50`), output (format), converter (`conversion` such as `1080i59.94 → 1080p50`, mode, effective mode, delay, `deinterlace`: `motion_adaptive`, `line_average` or empty, fields deinterlaced, ms per picture), NMOS |
| GET/PUT | `/api/v1/config` | flat key update; `restart_required` |
| GET | `/api/v1/config/export`, POST `/api/v1/config/import`, GET `/api/v1/config/env` | as the siblings |

The web UI on `/` is a Vue 3 single-file page built into the binary (as mxl-talktome-bridge; `web/`, embedded by `cmake/EmbedFile.cmake`), with the tabs Status, Settings and NMOS. It reads the REST API above and gets the status from the WebSocket `/api/v1/events` (the `/api/v1/status` document, about 3 times a second; it polls every 2 s while the socket is down). No preview and no widgets: the output is an ordinary flow for mxl-webrtc-monitor or the multiviewer.

Probes: `/livez` 200 while the converter and writer heartbeats are younger than 10 s (the first one may take 60 s, for the GPU set-up) and during the shutdown; else 503 with the `thread`, also logged (`media_thread_stalled`). `/readyz` 200 when the writer runs, the output flow exists (or the sender is off by IS-05) and (with a registry) the node was registered at least once since the start; else 503 with a `reason`. A registry lost later and the input do not change it. Its body also has `nmos_registered` (now) and `timing_trusted` (CLOCK_TAI − UTC is 37 s).

## 9. Metrics

Prefix `mxl_frc_`: `info{version,mxl_revision,gpu}`, `conversion{input,output,deinterlace}` (1 for what runs, set when an input opens), `mode{mode,reason}`, `input_state{state}`, `input_grains_total`, `input_resyncs_total`, `pairs_estimated_total`, `pairs_missing_total`, `frames_interpolated_total`, `frames_copied_total`, `fields_deinterlaced_total`, `frames_fallback_total{reason}`, `convert_seconds` (histogram; buckets 2, 4, 8, 12, 16, 20, 30, 50 ms), `delay_seconds` (gauge), `output_frames_total`, `output_frames_late_total`, `output_frames_repeated_total`, `nmos_registry_up`, `nmos_activations_total`, `sender_enabled{sender}`, `timing_trusted`.

## 10. Process lifecycle

As mxl-scopes §11: validate config (78) → state dir → CUDA device (fallback logged) → output domain → bind ports (75) → restore route → threads → register. SIGTERM: stop media and release MXL, deregister, remove the own output domain (`MXL_CLEANUP_ON_EXIT`, only when its `domain_def.json` has this instance's id and no other process writes a flow there; own flows go first, and the directory stays when anything else is inside or when it is `MXL_DOMAIN_SCAN_PATH` itself), exit 143. Own flows left by a kill, or without their `data` file, are removed at the start, also only in a directory with the own domain id.

## 11. Deployment

- Image `ghcr.io/leeo86/mxl-frame-rate-converter`. Tag on `vX.Y.Z`: `X.Y.Z`; `main`: `nightly-dev`, `git-<sha7>`. Labels as the siblings, plus `io.dmf.mxl.revision`.
- Release: a `vX.Y.Z` tag must match the CMake version and have a `## [X.Y.Z]` section in the CHANGELOG; the `Container` workflow then runs all tests of `ci.yaml`, builds the image and creates the GitHub release with that section, `image-digest.txt` and the deploy manifests. A release tag is never moved: the job goes on only when the registry says "not found". `THIRD_PARTY_LICENSES.md` is made by `docker/third-party.sh` in the image build; the texts are in `/usr/share/doc/mxl-frame-rate-converter/`.
- `NVIDIA_DRIVER_CAPABILITIES=compute,utility`.
- `deploy/k8s/deployment.yaml`: one GPU (`nvidia.com/gpu: 1`), pod network, uid 1000, MXL `hostPath`, `/config`, probes, and the Service. `deploy/monitoring/servicemonitor.yaml`: Prometheus Operator scrape of that Service.
- `docker/docker-compose.demo.yaml`: one machine with a GPU (registry, synthetic 1080p59.94 feed, converter, IS-05 route, Prometheus, Grafana with `deploy/grafana/mxl-frame-rate-converter.json`).
- GPU sharing: the platform's GPU slots are time-sliced. A real-time converter at 13–21 ms per picture on an A16 GPU needs most of a 20 ms frame, so it SHOULD get a GPU of its own or an MPS share with a guaranteed part (open question 3). On an A4000 shared by time-slicing with two other functions it measured 11 ms average and 23 ms max, real time with the default delay (`docs/performance.md`).

## 12. Performance targets

| Case | Target |
| --- | --- |
| 1080p59.94 → 50, motion, A4000-class GPU | 0 late output grains in 1 h at `FRC_DELAY_MS=50` (measured: 0 in 70 min, shared GPU; p99 16–20 ms, not the 8 ms first estimated) |
| Same, one A16 GPU (lab) | informative only: 13–21 ms per picture (M1); in the MXL function 18 ms average, 25 ms max, real time with `FRC_DELAY_MS=80` (1 h, 0 late, M2) |
| Other rate pairs, one A16 GPU (lab, `FRC_DELAY_MS=80`, 45 s each, clip B looped) | informative: see the table below |
| CPU of the process | < 0.5 core (upload, download, writer); measured 1.0.0 on the platform: 0.36–0.51 core, 0.6 core for 59.94 output |
| Memory | < 1 GB host RSS, < 512 MB GPU memory (measured 1.0.0: 562 MiB in `nvidia-smi` including the CUDA context, see `docs/performance.md`) |

Rate pairs on one A16 GPU (1.0.0, `mxl-frc-labtool feed --rate`, delay 80 ms; "ms" is per output picture, copies included):

| Pair | Interpolated / copied | ms avg / max | Late → blend | Late, repeated output |
| --- | --- | --- | --- | --- |
| 59.94 → 50 | 96 % / 4 % | 18.6 / 25.4 | 0 | 0, 0 |
| 25 → 50 | 50 % / 50 % | 10.9 / 24.1 | 1 (start) | 0, 0 |
| 29.97 → 59.94 | 50 % / 50 % | 10.1 / 24.6 | 1 (start) | 0, 0 |
| 24 → 50 | 96 % / 4 % | 16.9 / 23.6 | 1 (start) | 0, 0 |
| 23.98 → 25 | 96 % / 4 % | 17.5 / 23.8 | 0 | 0, 0 |
| 59.94 → 23.98 | 50 % / 50 % | 12.3 / 25.9 | 0 | 0, 0 |
| 50 → 25, 50 → 50 | 0 % / 100 % | 4.0 / 15 | 0 | 0, 1 (start) |
| 50 → 59.94 | 96 % / 4 % | 16.3 / 28.9 | 215 of 2,683 (8 %) | 0, 23 |

Output at 59.94 or 60 with interpolation in most pictures needs a faster GPU than the A16 (16.7 ms per picture); an A4000-class GPU (about 4× faster, §11) has room.

## 13. Testing

- **Unit (no GPU, no libmxl):** timing (α and pair choice for 59.94 → 50 over a long stretch: every output time once, five out per six in, no drift after 24 h of indexes; every pair of supported rates at TAI-sized indexes; exact copies and drops for whole ratios), rate parsing and names, v210 pack and unpack, CPU blend and black, config and its store, routes, REST and probes.
- **MXL (no GPU, runs in the image build):** `mxl-tests`: the input flow is replaced under the same id, and goes away and comes back under another path; the converter opens it again. Two directories with one domain id, a source with only invalid grains, and the clean-up of the output domain are tested there too.
- **Integration (no GPU, runs in the image build):** `tests/integration/sender_enable.py`: three converters; the sender off and on, twice, scheduled, with `null` and foreign ids, over a restart and after a kill, with two readers; the output directory with another domain id; empty and second names of settings.
- **GPU (skips with exit 77 without a GPU):** synthetic moving textures (pan, two objects crossing, still areas): motion above 40 dB and at least 10 dB better than blend, a still picture stays bit-exact, α = 0 gives `A`; deinterlacing: a still picture split into fields comes back bit-exact, one field alone gives more than 30 dB.
- **Lab:** `mxl-frc-eval` on the test clips (§4.7) after every change to the engine, plus a visual check of crops (thin lines, picture border, crossing objects). 1 h run on the lab host with `mxl-frc-labtool feed` as the source (a test clip, looped) and `mxl-frc-labtool grab` for a look at the output. Routing with IS-05 (activate, disable, restart restores the route).
- **NMOS (CI):** AMWA nmos-testing IS-04-01, IS-05-01, IS-05-02 and BCP-007-03-01 against the node in the image, with an nmos-cpp registry and DNS-SD off (`tests/nmos/amwa.sh`). Every result that is not Pass is listed with its reason in `tests/nmos/amwa-expected-off.json`; any other result fails the job. After the suites: SIGTERM gives 143 and removes the own domain, a restart has the same ids, `/readyz` stays 200 without the registry, and at the end the node must be gone from the registry. Never in the lab: the registry's mDNS responder would announce itself there.

## 14. Open questions

1. **Output grain time.** Commit at `tout(n)` with content of `tout(n) − D` (simple; video `D` late against audio; the platform delays audio) or write the content of `s` into the grain of `s` (lip sync kept by time, but readers that read "now" see the grain `D` late). *Recommendation:* the first, and report `D`.
2. **Ports.** 8200/3352 (3353 reserved), the next free step after the audio mixer (8190/3342); free in the platform's port table (checked 2026-11-27).
3. **GPU sharing.** Own GPU or MPS on the platform (§11).
4. No patent check was made.

## 15. References

- MXL — https://github.com/dmf-mxl/mxl (pin `218ddaa`)
- AMWA IS-04 v1.3, IS-05 v1.2, BCP-007-03, BCP-004-01
- R. Keys, "Cubic convolution interpolation for digital image processing", 1981
- C. Kuglin, D. Hines, "The phase correlation image alignment method", 1975
- G. de Haan et al., "True-motion estimation with 3-D recursive search block matching", 1993 (candidate idea)
