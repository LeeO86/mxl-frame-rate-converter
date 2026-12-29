# mxl-frame-rate-converter

Motion-compensated frame-rate converter and deinterlacer for [MXL](https://github.com/dmf-mxl/mxl) video flows, on NVIDIA GPUs, with NMOS. Part of mxl-stack.

- Converts 1080p between any of the progressive rates 23.98, 24, 25, 29.97, 30, 50, 59.94 and 60. The first target, and the most measured case, is 59.94 → 50.
- Deinterlaces 1080i50 and 1080i59.94 input, to any of those output rates.

Status: 1.2.0 (image `ghcr.io/leeo86/mxl-frame-rate-converter:1.2.0`): any progressive rate pair and 1080i input. The 0.1.0 test release had 59.94 → 50 only. See `SPECIFICATION.md` (behaviour), `IMPLEMENTATION_PLAN.md` (what was measured, deviations) and `docs/performance.md` (speed per GPU, which delay to use).

## How it works

**In-between pictures.** To make an output picture that falls between two input pictures (for example a 50p picture between two 59.94p pictures), the converter finds out how every 8×8 block moved from the first picture to the second (the motion vectors). It then moves the content of both pictures to the in-between position and mixes them. A plain blend would show a double image of everything that moves; moving the content first avoids that.

**Copies and drops.** An output picture that falls exactly on an input picture is a plain copy: 25p → 50p copies every second picture and builds the others; 50p → 25p only drops pictures; equal rates pass the pictures through. That works because the delay is rounded up to whole output pictures.

**Interlaced input.** Each MXL grain of an interlaced flow is one field (every second line). Each field is first made into a full picture: where the picture is still, the missing lines come from the fields before and after (full detail); where it moves, they are built from the lines above and below, along edges (no combing). 1080i50 → 1080p50 is then just that; 1080i59.94 → 1080p50 adds the rate conversion.

**Time.** Input and output flows both run on TAI. Output picture `n` shows the scene one fixed delay `D` earlier (`FRC_DELAY_MS`, default 50 ms, rounded up to whole output pictures; interlaced input adds two fields). There is no clock recovery and no drift. Audio is not touched: MXL audio has no frame rate. Delay audio by `D` if lip sync matters; `D` is in `/api/v1/status` and in the metric `delay_seconds`.

| Input → output | What runs | Delay with the default 50 ms |
| --- | --- | --- |
| 1080p59.94 → 1080p50 | motion interpolation in 96 % of the pictures | 60 ms |
| 1080p25 → 1080p50 | every second picture copied, the others interpolated | 60 ms |
| 1080p50 → 1080p25 | drops only | 80 ms |
| 1080i50 → 1080p50 | deinterlace only | 100 ms |
| 1080i59.94 → 1080p50 | deinterlace, then motion interpolation | 100 ms |
| 1080i50 → 1080p59.94 | deinterlace, then motion interpolation | 100 ms |

Without a GPU the function still runs: plain blends instead of motion, line averages instead of the deinterlacer, and the web UI says so.

## Quick start

The function is an NMOS node with one receiver (the input) and one sender (the output at `FRC_OUTPUT_RATE`). A controller routes the input with IS-05; the route is saved in `routes.json` in the state directory and comes back after a restart.

```sh
docker run -d --gpus '"device=0"' --network host \
  -e NMOS_REGISTRY_ADDRESS=<registry> -e FRC_OUTPUT_RATE=50 \
  -v /dev/shm/mxl:/Volumes/mxl -v "$PWD/state:/config" ghcr.io/leeo86/mxl-frame-rate-converter:<version>
```

`/api/v1/info` shows the receiver id. Without a controller, route it by hand:

```sh
curl -X PATCH -H 'Content-Type: application/json' \
  http://<host>:3352/x-nmos/connection/v1.2/single/receivers/<receiver id>/staged \
  -d '{"master_enable":true,"activation":{"mode":"activate_immediate"},
       "transport_params":[{"mxl_domain_id":"<input domain id>","mxl_flow_id":"<input flow id>"}]}'
```

The web UI is on `http://<host>:8200/`.

## Settings

All settings come from the environment, else from `FRC_CONFIG_FILE` (flat JSON; empty: `<FRC_STATE_DIR>/config.json`), else the defaults. The web UI and `PUT /api/v1/config` change the file; keys set in the environment win and cannot be changed there. An empty value means not set. Yes/no settings take `true`/`false`, `1`/`0`, `yes`/`no`, `on`/`off`. An invalid setting stops the process with exit code 78.

| Variable | Default | Applies | Meaning |
| --- | --- | --- | --- |
| `FRC_OUTPUT_RATE` | `50` | restart | Output rate: `23.98`, `24`, `25`, `29.97`, `30`, `50`, `59.94`, `60` (or a fraction such as `60000/1001`). A new rate is a new output flow |
| `FRC_MODE` | `motion` | at once | `motion`, `blend` (mix of the two pictures) or `nearest` (the nearest picture, no new pictures) |
| `FRC_DELAY_MS` | `50` | restart | Delay `D`, 40–200 ms, rounded up to whole output pictures; interlaced input adds two fields. 50 on an A4000-class GPU (80 for 59.94 or 60 output on a busy shared one), 80 on an A16 (`docs/performance.md`) |
| `FRC_SNAP` | `0.02` | at once | Copy instead of interpolate when the phase is this close to an input picture |
| `FRC_ZERO_BONUS` | `1.5` | at once | Bonus of the zero vector, so still areas stay still |
| `FRC_GPU` | `0` | restart | CUDA device index |
| `FRC_HOLD_MS` | `1000` | at once | Black output after this long without a new picture (before: the last picture) |
| `FRC_STATE_DIR` | `/config` | restart | `config.json`, `routes.json`, `senders.json`. `STATE_DIR` in the environment is a second name; both with different values: exit code 78 |
| `FRC_CONFIG_FILE` | empty | restart | Settings file; empty uses `<FRC_STATE_DIR>/config.json` |
| `HOST_ID` | host name | restart | Node label and default seed |
| `MXL_DOMAIN_SCAN_PATH` | `/Volumes/mxl` | restart | Where input domains are found by their id |
| `MXL_OUTPUT_DOMAIN_DIR` | `<scan path>/frc-<seed short>` | restart | Own output domain |
| `MXL_OUTPUT_DOMAIN_ID` | from `NMOS_SEED` | restart | Output domain id (UUID). When it is set and the directory already has a domain with another id: exit code 78 |
| `MXL_HISTORY_DURATION_NS` | `200000000` | restart | History of a new output domain |
| `MXL_CLEANUP_ON_EXIT` | `false` | restart | Remove the own flows and the output domain on exit, if its `domain_def.json` has this instance's domain id and no other process writes there. The directory stays when anything else is inside, or when it is `MXL_DOMAIN_SCAN_PATH` itself |
| `NMOS_ENABLE` | `true` | restart | NMOS node on or off |
| `NMOS_REGISTRY_ADDRESS`, `NMOS_REGISTRY_PORT` | empty, `3210` | restart | Static registry; empty: no registration |
| `NMOS_QUERY_ADDRESS`, `NMOS_QUERY_PORT` | registry address, registry port + 1 | restart | Query API, used by `/readyz` |
| `NMOS_DNS_SD` | `false` | restart | DNS-SD browsing and mDNS |
| `NMOS_PORT` | `3352` | restart | Node and Connection API (`+1` reserved) |
| `NMOS_SEED` | `<HOST_ID>-frc` | restart | Seed of every NMOS id and of the output domain id |
| `NMOS_LABEL` | empty | restart | Node and device label |
| `NMOS_HOST_ADDRESS` | first non-loopback IPv4 | restart | Address in the NMOS hrefs |
| `NMOS_TAGS` | empty | restart | Tags on the node and the device, JSON (name → array of strings) |
| `WEB_ENABLE`, `WEB_PORT` | `true`, `8200` | restart | Web UI, REST, probes, metrics |
| `LOG_LEVEL`, `LOG_FORMAT` | `info`, `json` | restart | `trace` … `error`; `json` or `text` |
| `SHUTDOWN_TIMEOUT_S` | `10` | restart | Time limit for the shutdown |

## Inputs and output

- **Input:** one `video/v210` 1920×1080 flow, progressive at one of the eight rates, or `interlaced_tff`/`interlaced_bff` at 25 or 30000/1001 frames (50 or 59.94 fields) per second. Anything else shows as `format_mismatch` and the output is black.
- **Output:** one `video/v210` 1920×1080 progressive flow at `FRC_OUTPUT_RATE`, in the process's own domain. Its flow id comes from `NMOS_SEED` and the format (`1920x1080p50`), so it stays the same over restarts. Only a new `FRC_OUTPUT_RATE` gives a new flow id: connections to the output then have to be made again. Shared memory: 5.5 MB per picture times the history (`MXL_HISTORY_DURATION_NS`), e.g. 10 pictures or 55 MB at 50p, 66 MB at 60p.
- **NMOS:** receiver `FRC In Video`, source, flow and sender `FRC Out Video`, group hints `FRC In:Video` and `FRC Out:Video`. The receiver caps list the progressive rates and the interlaced formats. MXL transport (BCP-007-03). The labels are fixed. A domain or flow that is not there yet is accepted; the converter starts when it appears.
- **Source stops or is replaced:** the output holds the last picture for `FRC_HOLD_MS`, then goes black. When a flow with the same id is back, it goes on by itself.
- **Switched off by NMOS:** IS-05 `master_enable: false` on the sender stops writing the output flow and removes it from the disk; `true` writes it again with the same flow id, the first picture within a second. The input and the conversion go on, and `/readyz` stays 200. The state is kept over a restart, but it is not in the export. If two instances write the same flow, it goes only when both have stopped. The flow and domain id are fixed: `auto` and `null` mean them, other ids are refused with 400.
- **Tally:** `FRC Out Video` always shows `FRC In Video`, so tally on the output belongs to the source of the input.

## Ports and exit codes

| Port | Use |
| --- | --- |
| `WEB_PORT` (8200) | Web UI, REST, live WebSocket `/api/v1/events`, `/livez`, `/readyz`, `/metrics` |
| `NMOS_PORT` (3352) | NMOS Node and Connection API (3353 reserved) |

| Exit code | Meaning |
| --- | --- |
| 0 | `--help`, `--version` |
| 75 | A port is taken, the state directory is not writable, or another startup failure |
| 78 | Invalid configuration |
| 143 | Stopped by SIGTERM or SIGINT (after deregistration) |

## API

| Method | Path | Purpose |
| --- | --- | --- |
| GET | `/api/v1/info` | Version, MXL revision, GPU, CUDA, NMOS node, device, receiver and sender ids |
| GET | `/api/v1/status` (also `/statusz`) | Input (state, format), output (format, frames, late, repeated), converter (conversion, mode, delay, deinterlacer, ms per picture, counters), NMOS |
| GET, PUT | `/api/v1/config` | All settings with value, source and when they apply; PUT changes keys (strings, `null` removes one) and says if a restart is needed |
| GET | `/api/v1/config/export` | Settings and route as JSON |
| POST | `/api/v1/config/import` | Takes an export back (`Content-Type: application/json`). Merges: settings in the document are set, others stay, keys set by the environment are skipped and listed; the route is replaced. Never refused while running; the route and restart settings apply after a restart |
| GET | `/api/v1/config/env` | The settings as an env block |
| GET (WebSocket) | `/api/v1/events` | The status (as `/api/v1/status`) about three times a second, for the web UI |
| GET | `/metrics` | Prometheus metrics (below) |
| GET | `/livez` | 200 while the converter and the writer run, and during the start (60 s at most) and the shutdown; 503 with the name of the `thread` when one has not moved for 10 s |
| GET | `/readyz` | 200 when the output flow is written (or its sender is switched off by NMOS) and the node was registered once since the start (with a registry); else 503 with the `reason`. It does not wait for an input, and a registry lost later only shows as `"nmos_registered": false` (always true without a registry) |

## Web UI

The web UI on `/` (Vue 3, built into the binary, the same look as the other media functions) has three tabs. It gets the status live over the WebSocket `/api/v1/events`, and polls every 2 s while the socket is down.

- **Status:** the input (state, format, flow, age of the newest grain), what is converted and how (mode, deinterlacer, delay, GPU, time per picture), the output (format, pictures, late and repeated ones), health, and the counters with their share of the output.
- **Settings:** the mode (applies at once), the output rate (with a "restart needed" hint while the saved rate is not the one that runs), every setting with its value, default, source (`ENV`, `FILE`, `DEFAULT`) and when it applies; settings not set by the environment can be edited and reset there. Export and import of the settings and the route.
- **NMOS:** the node (registration, ids, address, activations), how routing works, and the receiver (with the routed input domain and flow) and the sender (with the output flow), with links to their IS-05 `active` documents.

![Status tab](docs/screenshots/status.png)

## Metrics

Prometheus text on `/metrics`, prefix `mxl_frc_`:

| Metric | Meaning |
| --- | --- |
| `info{version,mxl_revision,gpu}` | Build and GPU |
| `conversion{input,output,deinterlace}` | What runs now, e.g. `1080i59.94` → `1080p50`, `motion_adaptive` |
| `mode{mode,reason}` | Mode that runs (`blend` with `reason="no_gpu"` without a GPU) |
| `input_state{state}` | 1 for the current input state |
| `input_grains_total`, `input_resyncs_total` | Input grains (fields for interlaced input) and resyncs |
| `frames_interpolated_total`, `frames_copied_total` | Output pictures built from two pictures, or copied |
| `fields_deinterlaced_total` | Fields made into full pictures |
| `pairs_estimated_total`, `pairs_missing_total` | Motion searches; pairs not complete in time |
| `frames_fallback_total{reason="late"}` | Pictures blended because motion would be late |
| `convert_seconds` | Time per output picture (histogram) |
| `delay_seconds` | The delay `D` that runs |
| `output_frames_total`, `output_frames_late_total`, `output_frames_repeated_total` | Output grains, late ones, repeated ones |
| `nmos_registry_up`, `nmos_activations_total` | Registration, IS-05 activations |
| `sender_enabled{sender}` | 1 when the sender is on, 0 when IS-05 `master_enable` has switched it off |
| `timing_trusted` | 1 when the host clock's TAI offset is right (37 s), else 0 |

Plus the process metrics `process_cpu_seconds_total`, `process_start_time_seconds`, `process_resident_memory_bytes` and `process_open_fds`. `deploy/grafana/mxl-frame-rate-converter.json` is a dashboard; `deploy/prometheus/prometheus.yml` scrapes the demo.

## Platform and Kubernetes

- **GPU:** one NVIDIA GPU (`nvidia.com/gpu: 1`, `NVIDIA_DRIVER_CAPABILITIES=compute,utility`). Interpolation takes 13–21 ms per picture on an A16 and about 11 ms on an A4000. Output at 59.94 or 60 with interpolation in most pictures (e.g. 50 → 59.94) needs the faster class; the A16 falls back to blend for about 8 % of the pictures there. Deinterlacing costs about 1.2 ms per field. GPU slots shared by time-slicing work (measured on an A4000 next to two other functions), with the delay as headroom.
- **MXL:** the MXL root as a `hostPath` (or a tmpfs in the demo) at `MXL_DOMAIN_SCAN_PATH`; uid/gid 1000.
- **State:** `/config` keeps `config.json`, `routes.json` and `senders.json` (these files are the whole state); give it a volume so the route survives a new pod.
- **Rights:** any uid and gid that may write the MXL root and `/config`; no capabilities, no privilege escalation, a read-only root file system without a temporary directory (all checked with `--read-only --cap-drop ALL --security-opt no-new-privileges`).
- **Example:** `deploy/k8s/deployment.yaml` (Deployment and Service; pod network, probes, NMOS address from the pod IP).
- **Monitoring:** `deploy/monitoring/servicemonitor.yaml` (Prometheus Operator) scrapes `/metrics` of that Service every 5 s; `deploy/grafana/mxl-frame-rate-converter.json` is the dashboard.
- **Image:** `ghcr.io/leeo86/mxl-frame-rate-converter`; tag `X.Y.Z` on a release (never moved), `nightly-dev` and `git-<sha>` from `main`. Label `io.dmf.mxl.revision` gives the MXL pin. A `vX.Y.Z` tag runs all tests, builds the image and creates the GitHub release with the CHANGELOG section, `image-digest.txt` and the deploy manifests.

## Run a demo

`docker/docker-compose.demo.yaml` runs everything on one machine with a GPU: a registry, a moving test picture, the converter, an IS-05 route, Prometheus and Grafana. The registry announces itself with mDNS, so run it on a machine of its own.

```sh
docker compose -f docker/docker-compose.demo.yaml up
```

Then open the web UI at `http://127.0.0.1:8200/` and Grafana at `http://127.0.0.1:3000/`.

## Build and test

Needs the CUDA toolkit 12, CMake ≥ 3.24 and Ninja. Or use Docker:

```sh
docker build -t mxl-frc:dev -f docker/Dockerfile .                       # web UI, app, unit tests
docker run --rm --gpus all --entrypoint gpu-tests mxl-frc:dev             # GPU tests
```

- The image build also runs `tests/integration/sender_enable.py` (the sender switched on and off by IS-05, with real processes and no GPU).
- `mxl-frc-eval` measures quality and speed on a raw `yuv422p10le` 1080p clip at 59.94 or 60 frames per second (`ffmpeg -i clip.mov -pix_fmt yuv422p10le -f rawvideo clip.yuv`), or `--synthetic`. It drops every second picture (`--step N`: keeps every Nth), rebuilds it, and prints the PSNR of the motion path and of a plain blend, and the GPU time. `--deinterlace` splits the pictures into fields, rebuilds them and compares line average, edge-only and adaptive deinterlacing.
- `mxl-frc-labtool feed` writes a 1080p flow (59.94, or `--rate R`; `--interlaced tff|bff` for 1080i at field rate R) from a raw clip (looped) or a synthetic scene; `grab` saves output grains to a file (`ffmpeg -f v210 -video_size 1920x1080 -i file`).
- The web UI lives in `web/` (`npm ci && npm run dev` for work on it; `npm run build` makes `web/dist/index.html`). A local CMake build embeds it when npm is installed; `-DFRC_USE_PREBUILT_WEBUI=ON` embeds an existing `web/dist/index.html` (the image does that); without either, `/` shows a short notice and the API still works.
- The AMWA NMOS tests run in CI (`tests/nmos/amwa.sh`).

The state of this function against the media function contract is in [`docs/contract-conformance.md`](docs/contract-conformance.md).

## Limitations

- 1920×1080 `video/v210` only; no key (`v210a`), no UHD, no interlaced output.
- The deinterlacer is motion adaptive, not motion compensated: fast pans are built from one field and are a little softer than still areas. Tested with fields made from progressive clips, not yet with interlaced camera material.
- Areas seen in only one of the two pictures (occlusion) are not handled specially; thin lines at the edges of moving objects can show small errors.
- Audio is not delayed: delay it by `D` downstream if lip sync matters.
- No patent check was made.

## Licence

The source code is MIT, see `LICENSE`. The container image is not only MIT: the program in it is linked with Apache-2.0 code (MXL, nmos-cpp) and with NVIDIA's CUDA runtime and cuFFT, which come under the NVIDIA CUDA EULA. The base system of the image has GPL programs, as every Ubuntu image. `THIRD_PARTY_LICENSES.md` lists the software in the image, `NOTICE` what is adapted from the sibling functions.
