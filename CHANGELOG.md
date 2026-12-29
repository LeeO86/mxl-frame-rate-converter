# Changelog

## [Unreleased]

## [1.2.0] - 2026-12-29

Changes to know before the update:

- **The sender can now really be switched off by NMOS.** IS-05 `master_enable: false` stops writing the output flow and removes it from the disk; `true` writes it again with the same flow id. Before, the sender said "off" and the flow went on, so a controller that sends `false` now takes the output away. The input and the conversion go on, and `/readyz` stays 200. The state survives a restart (`senders.json` in the state directory). An older version ignores that file and writes the flow; a later update reads the old file again and switches the sender off again. Delete the file if you do not want that. A flow left by a killed process is removed at the start, also with the sender off, but only in an output directory with the own domain id; in a directory with another id, remove it by hand. With `NMOS_ENABLE=false` the sender is always on.
- **An output directory of another domain ends the start with exit code 78.** This is when `MXL_OUTPUT_DOMAIN_ID` is set and the `domain_def.json` in `MXL_OUTPUT_DOMAIN_DIR` has another id. Nothing is written there. Before, it was only logged. Without `MXL_OUTPUT_DOMAIN_ID` nothing changes.
- **`STATE_DIR` now works**, as a second name of `FRC_STATE_DIR` in the environment. It was ignored before, so check whether it is set. Both names with different values end the start with exit code 78.
- **An empty value means "not set", for every setting.** Before, most settings ended with exit code 78, and an empty variable in the environment hid the value of the settings file; now the value of the file counts.
- **`/livez` answers 503 when a media thread has not moved for 10 s** (was 5 s), with its name in the body and in the log (`media_thread_stalled`). It stays 200 during the shutdown.
- **Only own files are removed from the output directory**, also when it is the MXL root or another directory with files of others. At the start only dead flows with an id of this instance go, and only in a directory with the own domain id; before, all dead flows in it went. `MXL_CLEANUP_ON_EXIT` removes the own flows, and the directory only when nothing else is inside. Otherwise the directory stays with its `domain_def.json`, and `domain_cleanup_skipped` in the log says what was found. In a directory with another domain id, or after a change of `NMOS_SEED` in the same directory, remove an old flow by hand.
- **`MXL_CLEANUP_ON_EXIT` keeps the output directory when it is the MXL root itself** (the same directory as `MXL_DOMAIN_SCAN_PATH`, also through a link). Before, an MXL root with nothing else inside was removed. The own flows go.
- **No more image tags `X.Y` and `X`.** Use the full version. The old ones stay on 1.1.0 and older. The tag `git-<commit>` is made for `main` only.
- **The licence label of the image is `MIT AND Apache-2.0 AND LicenseRef-NVIDIA-CUDA`; it was `MIT`.** The program in the image is linked with Apache-2.0 code and with NVIDIA's CUDA runtime and cuFFT. This was so in earlier images too; only the label was wrong. The source code stays MIT.

### Added

- Metric `sender_enabled{sender}` (0/1), `output.enabled` in `GET /api/v1/status`, "off by NMOS" in the web UI, and the log lines `sender_enabled` and `sender_disabled` with the address of the client.
- Yes/no settings also take `yes`, `no`, `on` and `off`, in capital or small letters.
- `THIRD_PARTY_LICENSES.md`: the third-party software in the image with version, licence and source. The image has the licence texts in `/usr/share/doc/mxl-frame-rate-converter/`.
- A release image is only built after all tests, the AMWA tests too, passed on the tagged commit.

### Fixed

- Domain ids with capital letters are the same id: an input domain with capital letters in its `domain_def.json` is now found. `MXL_OUTPUT_DOMAIN_ID` is used in small letters, as NMOS wants it.
- NMOS: `null` for the sender's `mxl_domain_id` or `mxl_flow_id` means its own ids, as `auto` does. Before, `/active` showed `null`.
- An own flow directory without its data file (left by a crash) no longer stops the output for ever, in an output directory with the own domain id. In a directory with another id, remove it by hand.
- The release job stops when the registry does not clearly say that the version is new.

## [1.1.0] - 2026-12-28

The input comes back by itself after a source restart, old and new instances can overlap during an update, and the probes no longer depend on the registry. No setting was added, removed or got a new default.

### Changed

- `/readyz` stays 200 when the registry is lost after the node was registered once. To see a lost registry, use the metric `mxl_frc_nmos_registry_up`. The body has `nmos_registered`, `timing_trusted` and, with 503, the `reason`. It is 503 until the first registration; before, it could be 200 for a moment at the start.
- `/livez` is 200 during the start (GPU set-up, 60 s at most) instead of 503.
- A source that sends only invalid grains gives black after `FRC_HOLD_MS`, and the status `input.reason` is `invalid_grains`. Before, the last picture stayed for as long as they came.
- `MXL_CLEANUP_ON_EXIT` removes the output domain whenever the directory carries this instance's domain id, also when the directory existed at the start. It stays when its `domain_def.json` has another id, when another domain is inside it, or when another process still writes a flow in it (`domain_cleanup_skipped` in the log).
- Dead flows are cleaned up at the start only when the output directory has this instance's domain id. In a directory with another id (`domain_id_mismatch` in the log) the converter still writes its own flow, but leaves the others alone.
- Shutdown order: first media stops, then the node leaves the registry, then the own output domain is removed.
- The web server keeps at most 256 connections. For a new one it closes the quietest one, a WebSocket last, so the probes keep answering.
- The check at the start that the NMOS port is really ours waits up to 10 s (was about 3 s). When another node answers there, the start still ends at once with exit code 75.

### Fixed

- An input flow that was removed or replaced under the same id (source restarted, mirror rebuilt) is opened again by itself, also when its domain comes back under another path. Before, the output stayed black until the route was switched off and on. Counts in `input_resyncs_total`, logs `input_replaced`.
- A domain id that exists twice below the MXL root (origin and mirror on one host): the directory where the flow is written now is used. The converter also changes over about 1 s after the last grain when the flow goes on in the other directory. Counts in `input_resyncs_total`, logs `input_other_directory`.
- While a flow is missing, the converter looks for it every 2 s at most (was 5 s, which could also make `/livez` fail for a moment). A dead flow whose files were copied by another tool is no longer opened again without a pause.
- When the output domain or the output flow is removed while the converter runs, it is made again within about a second (`output_domain_lost` in the log). Before, the converter wrote into deleted files until a restart.
- A malformed request is refused (400).
- `input_grains_total` no longer jumps by billions when a flow is opened before its first grain.
- The metric `mode` shows `blend` when the GPU is there but cannot be set up (for example its memory is full).
- NMOS: `auto` in a PATCH of the sender gives its real domain and flow; the receiver's IS-04 subscription is `active` also when it was routed without a `sender_id`.
- `config.json` and `routes.json` are synced to disk before they replace the old file; an import and an activation at the same time no longer share the temporary file.
- The links to the raw NMOS resources in the web UI use the announced address (`NMOS_HOST_ADDRESS`), so they also work through a proxy.

### Added

- Metric `timing_trusted` and an error in the log when the host clock's TAI offset is not 37 s.
- `docs/contract-conformance.md`: the media function contract, requirement by requirement.
- CI checks the life cycle: exit code 143, own domain removed, the same ids after a restart, `/readyz` without the registry.

## [1.0.0] - 2026-12-06

First stable release. Everything below is new since the 0.1.0 test release (59.94 → 50 only).

- Any pair of the progressive rates 23.98, 24, 25, 29.97, 30, 50, 59.94 and 60: the input rate comes from the flow, `FRC_OUTPUT_RATE` sets the output rate (restart; a new output flow). The delay is rounded up to whole output pictures, so pictures that fall on an input picture are exact copies (25 → 50 copies every second one, 50 → 25 only drops). NMOS receiver caps list all rates; the status page shows the formats and sets the output rate.
- `mxl-frc-eval --step N` (rebuild N − 1 of N pictures) and `--coarse-range`; `mxl-frc-labtool feed --rate`.
- Interlaced input (1080i50, 1080i59.94, top or bottom field first): every field becomes a full picture with a motion-adaptive deinterlacer on the GPU (1.2 ms per field on an A16), then the rate conversion runs at the field rate. The delay grows by two fields. Without a GPU: line average on the CPU. NMOS receiver caps for 1080i; status `deinterlace`, metric `fields_deinterlaced_total`. `mxl-frc-eval --deinterlace`, `mxl-frc-labtool feed --interlaced tff|bff`.
- Status `converter.conversion` (e.g. `1080i59.94 → 1080p50`), metric `conversion{input,output,deinterlace}`, a `conversion` log line when an input opens.
- Web UI: a Vue 3 single-file page built into the binary (as the sibling functions), with the tabs Status, Settings (mode, output rate with a restart hint, all settings with source, edit and reset, export and import) and NMOS (node, receiver and sender, routed input). Live status over the WebSocket `/api/v1/events`. Replaces the hand-written status page.
- `deploy/monitoring/servicemonitor.yaml` (Prometheus Operator); the example Service has the `app` label it selects.
- Release workflow: a `vX.Y.Z` tag checks the CMake version and the CHANGELOG section, builds the image (tags `X.Y.Z`, `X.Y`, `X`) and creates the GitHub release with the CHANGELOG section, `image-digest.txt` and the deploy manifests.
- README rewritten to the level of the sibling functions: how it works, delays per case, settings, inputs and output, ports, exit codes, API, metrics, platform and Kubernetes hints, demo, build and test, limitations.

## 0.1.0 (2026-11-29, test release)

- M0: CUDA engine (block search, phase correlation, candidate choice, median, cubic interpolation), exact 59.94 → 50 timing, v210 on CPU and GPU, `mxl-frc-eval`, unit and GPU tests.
- M1 part 1: propagation passes with a capped smoothness term and a true vector median; removes the loop shapes on thin beams and the glitch at object outlines. `mxl-frc-eval --propagate/--smooth/--smooth-cap`.
- M1 part 2: consistency of each vector with the block-search field; removes the last loop on thin lines (clip G +1.2 dB). `mxl-frc-eval --cons/--cons-cap`.
- M2: the MXL function `mxl-frame-rate-converter` (without NMOS): converter thread that reads the input pictures it needs from the input flow, TAI-paced 1080p50 writer, late fallback to blend, CPU blend without a GPU; config (env > file > defaults), REST, status page, metrics, probes, exit codes; `mxl-frc-labtool` (lab feed and grabber); image with libmxl; `Container` workflow to the private GHCR package.
- M2 simplifications: GPU cache of 3 pictures instead of 6; the pipeline sets up its own counters.
- M3: NMOS node (nmos-cpp): one IS-05 receiver for 1080p59.94 v210, the 1080p50 source, flow and sender, BCP-007-03 MXL transport, route saved and restored, registration and clean deregistration; `/readyz` waits for the registration; NMOS ids in `/api/v1/info`; `NMOS_TAGS` checked at start. AMWA tests (IS-04-01, IS-05-01, IS-05-02, BCP-007-03-01) in CI. `docker/docker-compose.demo.yaml`, `deploy/k8s/deployment.yaml`, `deploy/grafana/`, `deploy/prometheus/`.
- M3: `NMOS_QUERY_PORT` defaults to the registration port + 1 (was a fixed 3211); the status page uses a dark colour scheme for its controls.
- M3 simplifications: the node gets the output flow in `start()` (no hand-over queue); `tests/nmos/amwa.sh` has only the DNS-SD off mode and takes just the node binary.
- M4: the converter thread sleeps while it waits for the GPU instead of spinning (CPU 1.0 → 0.2 core on the lab GPU).
- M4: smaller image (CUDA `base` plus cuFFT, 2.43 → 0.84 GB uncompressed); `docs/performance.md` (A4000 and A16 numbers, which delay to use).
