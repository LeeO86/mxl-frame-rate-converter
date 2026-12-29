# Conformance with the media function contract

State: version 1.2.0, contract version 1.0 (27 December 2026). "Lab" means checked by hand with this code on one A16 GPU host. Requirements for the platform (PLT) are not listed.

Gaps: OBS-2, HLT-4, REL-8, REL-9 (and so CON-1).

## 1. Conformance

| Requirement | Status | Evidence or reason |
| --- | --- | --- |
| CON-1 | gap | All MUST rules that apply are met except the ones marked "gap" below |
| CON-2 | met | This table |
| CON-3 | met | This table: the reason is in the row |
| CON-4 | met | This file |

## 2. Configuration

| Requirement | Status | Evidence or reason |
| --- | --- | --- |
| CFG-1 | met | `src/config/config.cpp` (`kSchema`), `FRC_CONFIG_FILE` |
| CFG-2 | met | `loadConfig()`; `tests/unit/test_config.cpp` |
| CFG-3 | met | Only the names in `kSchema` are read from the environment |
| CFG-4 | met | Lab: `FRC_DELAY_MS=5` → exit 78, the message names the setting; CI step "Exit codes" |
| CFG-5 | met | README "Settings" |
| CFG-6 | met | All names of Annex A that apply; `STATE_DIR` is a second name of the older `FRC_STATE_DIR` (`tests/unit/test_config.cpp`) |
| CFG-7 | not applicable | The function has no secrets |
| CFG-8 | met | No outgoing connections except the NMOS registry; proxy variables are not read |
| CFG-9 | met | Environment before `config.json` for every key; the import skips keys set by the environment (`Api::importConfig`) |

## 3. MXL

| Requirement | Status | Evidence or reason |
| --- | --- | --- |
| MXL-1 | met | `src/domain/scan.cpp`, looked up at every open and while there is no signal; `tests/unit/test_scan.cpp` (origin and mirror with one id), `tests/mxl/test_reopen.cpp` (dead files in one of them) |
| MXL-2 | met | `Pipeline::Impl::ensureDomain()` |
| MXL-3 | met | `MXL_OUTPUT_DOMAIN_ID` set: exit 78, directory unchanged (`tests/integration/sender_enable.py`); not set: error `domain_id_mismatch`, file unchanged |
| MXL-4 | met | Only `MXL_OUTPUT_DOMAIN_DIR` is written; a mirror as output domain is refused. With `MXL_OUTPUT_DOMAIN_ID` set, a directory with another id ends with exit 78. Limit: without that setting the converter logs `domain_id_mismatch` and still writes its flow (and `options.json`, if there is none) there |
| MXL-5 | met | `writeDomainFiles()` writes `domain_def.json` and `options.json` only when they are missing; looked at once a second |
| MXL-6 | met | No `hostIPC` in `deploy/k8s/deployment.yaml`; lab: separate containers with only the MXL root in common |
| MXL-7 | met | `video/v210` in and out |
| MXL-8 | met | Flow id from seed and format; README "Inputs and output" |
| MXL-9 | met | `MXL_HISTORY_DURATION_NS`, default 200 ms |
| MXL-10 | met | README "Inputs and output" |
| MXL-11 | not applicable | No audio flows |
| MXL-12 | met | `tests/mxl/test_reopen.cpp` (also the flow going on in another directory with the same domain id); lab: source paused, stopped, killed, replaced (also by another rate or raster), domain gone, files renamed. Not tested with a real replication agent |
| MXL-13 | met | `pairs_missing_total`, `input_resyncs_total`, `output_frames_repeated_total` |
| MXL-14 | met | `FRC_DELAY_MS` (40–200 ms) |
| MXL-15 | met | `MXL_REF` in `docker/Dockerfile` is a commit |
| MXL-16 | met | Label `io.dmf.mxl.revision`; the common commit is up to the platform |
| MXL-17 | met | The commit has not changed since 0.1.0; a change gets its own CHANGELOG line |
| MXL-18 | met | `removeOwnDeadFlows()`: only flows with an own id that nobody writes, and only when the output directory has the own domain id; `tests/mxl/test_reopen.cpp`. In a directory with another id nothing is cleaned up, but the own flow is written (see MXL-4) |

## 4. Time

| Requirement | Status | Evidence or reason |
| --- | --- | --- |
| TIM-1 | met | `mxlGetTime`, `mxlIndexToTimestamp`; `tests/unit/test_timing.cpp` |
| TIM-2 | met | The writer is paced by TAI; there is no other clock |
| TIM-3 | met | `src/util/taiclock.hpp`; log `timing_untrusted`, `/readyz` `timing_trusted`, metric `timing_trusted`. The offset 37 s is fixed in the code. The wrong-offset case is not tested |
| TIM-4 | not applicable | One output flow |
| TIM-5 | met | README "How it works", metric `delay_seconds`; lab: measured content delay equals it (83.4 ms at 59.94p) |

## 5. NMOS

| Requirement | Status | Evidence or reason |
| --- | --- | --- |
| NMOS-1 | met | `src/nmos/node.cpp`; AMWA IS-04-01, IS-05-01, IS-05-02 in CI |
| NMOS-2 | met | AMWA BCP-007-03-01 in CI |
| NMOS-3 | met | `src/nmos/ids.cpp`; same ids after a restart in `tests/nmos/amwa.sh` |
| NMOS-4 | met | The names are fixed (`in/video`, `out/video/sender`) |
| NMOS-5 | met | The seed is part of every UUIDv5 name |
| NMOS-6 | met | Node label, and the start of the device label |
| NMOS-7 | met | Lab: `NMOS_TAGS` on node and device |
| NMOS-8 | met | `FRC In:Video`, `FRC Out:Video` |
| NMOS-9 | met | README "Inputs and output" |
| NMOS-10 | met | One port per direction |
| NMOS-11 | not applicable | Users cannot change labels |
| NMOS-12 | met | One receiver and one sender, format from `FRC_OUTPUT_RATE` |
| NMOS-13 | met | README "Settings" |
| NMOS-14 | met | DNS-SD off by default; AMWA runs with it off |
| NMOS-15 | met | Lab: registry restarted empty, the node was back after 3 s, media went on |
| NMOS-16 | met | Lab: node, endpoint and control addresses are the address literal |
| NMOS-17 | met | `announceableIpv4()`: loopback and 0.0.0.0 end with exit 78 |
| NMOS-18 | not applicable | No public browser URLs are announced |
| NMOS-19 | met | Lab, also after a PATCH with `auto`; the format cannot change while it runs |
| NMOS-20 | met | AMWA IS-05-01, IS-05-02 |
| NMOS-21 | met | Lab: `false`, 1 s, `true` closes and opens the flow. Two PATCHes within one picture (about 20 ms) count as no change |
| NMOS-22 | met | Lab: receiver compared in IS-04 and IS-05 after every kind of PATCH; sender: `tests/integration/sender_enable.py` compares both with the status, the metric and the disk |
| NMOS-23 | met | State `waiting`; README "Inputs and output" |
| NMOS-24 | met | `routes.json`; lab: SIGKILL and start, the input runs again |
| NMOS-25 | met | It sends nothing to other nodes |
| NMOS-26 | met | `tests/integration/sender_enable.py`: `master_enable` of the sender is followed; ids that are not in `/constraints`, or not a UUID on the receiver, give 400 and change nothing |
| NMOS-27 | met | The APIs answer about 2 s after the start (lab) |

## 6. Network

| Requirement | Status | Evidence or reason |
| --- | --- | --- |
| NET-1 | met | `WEB_PORT`, `NMOS_PORT` (+1 reserved) |
| NET-2 | met | Lab: two instances with other ports in one network namespace, both ready |
| NET-3 | met | Lab: web or NMOS port taken → exit 75 |
| NET-4 | met | `deploy/k8s/deployment.yaml` uses the pod network; lab: bridge network |
| NET-5 | not applicable | No other listeners |
| NET-6 | not applicable | No listeners inside the container only |
| NET-7 | met | One HTML file, relative API and WebSocket addresses. The links to the raw NMOS resources go to the announced NMOS address and are not needed for the page. Not tested under a sub-path |
| NET-8 | not applicable | No uploads |

## 7. Health

| Requirement | Status | Evidence or reason |
| --- | --- | --- |
| HLT-1 | met | `Api::stalledThread()`: heartbeats of the media threads only, 10 s (`tests/unit/test_api.cpp`; a thread that really hangs was not tested); lab: 200 without the registry |
| HLT-2 | met | `Api::notReadyReason()`; `tests/unit/test_api.cpp`, `tests/nmos/amwa.sh`. Limit: the node is looked up in the Query API, so after a kill the record of the previous run can count as registered for the moment before this run registers |
| HLT-3 | met | Inputs are not part of it |
| HLT-4 | gap | Own HTTP thread, bounded queue per client; lab: 40 WebSocket clients that do not read, slowest `/livez` 22 ms in 30 s, 0 late pictures; 1200 idle connections on the web port with 1024 open files allowed: `/livez` answers (at most 256 are kept; `tests/unit/test_http.cpp`). Gap: 1200 idle connections on the NMOS port (nmos-cpp, no limit) use up the open files, and `/livez` does not answer until they close. Not tested on a fully loaded host |
| HLT-5 | met | `/livez` 200 and `/readyz` 503 during the GPU set-up (60 s at most) |
| HLT-6 | met | README "Ports and exit codes"; lab: 75, 78, 143 |

## 8. Shutdown

| Requirement | Status | Evidence or reason |
| --- | --- | --- |
| SHD-1 | met | End of `src/main.cpp`; `tests/nmos/amwa.sh` |
| SHD-2 | met | `removeDomain()` reads the id again and removes only own flows and the own domain files; the directory stays when anything else is inside, or when another process writes a flow; `tests/mxl/test_reopen.cpp`, lab: two instances with the same settings, the second one stopped or ended with 75 |
| SHD-3 | not applicable | No child processes or long jobs |
| SHD-4 | met | Lab: 7 s with a registry that does not answer (limit 10 s) |
| SHD-5 | met | Lab: SIGKILL and start, same ids, input runs, domain removed at the next clean end |
| SHD-6 | met | `strategy: Recreate` in the example |

## 9. State

| Requirement | Status | Evidence or reason |
| --- | --- | --- |
| STA-1 | met | `FRC_STATE_DIR` or `STATE_DIR` |
| STA-2 | not applicable | No library and no runtime data |
| STA-3 | met | README "Platform and Kubernetes": `config.json`, `routes.json`, `senders.json` |
| STA-4 | met | Read in `main()` before the media starts |
| STA-5 | met | `src/util/atomicfile.hpp` |
| STA-6 | met | The environment wins; `routes.json` holds only ids, `senders.json` only the state of the sender |
| STA-7 | met | An unknown key in `config.json` ends with exit 78 and its name; the file is not changed |
| STA-8 | not applicable | No library |
| STA-9 | not applicable | No library |
| STA-10 | not applicable | No uploads |
| STA-11 | met | Lab: full state volume: the old files stay complete, error in the log or in the answer, media goes on. A connection made then is not saved, although the PATCH gives 200 |
| STA-12 | not applicable | No playback; the saved connection comes back (NMOS-24) |
| STA-13 | not applicable | No secrets |

## 10. Export and import

| Requirement | Status | Evidence or reason |
| --- | --- | --- |
| EXP-1 | met | `Api::exportJson()`: settings and route |
| EXP-2 | met | `tests/unit/test_api.cpp`; lab: export, change, import, export again gives the same document |
| EXP-3 | met | README "API" |
| EXP-4 | not applicable | No secrets (`"secrets": false`) |
| EXP-5 | not applicable | No media files |

## 11. API and user interface

| Requirement | Status | Evidence or reason |
| --- | --- | --- |
| API-1 | met | README "API". No OpenAPI document (only recommended) |
| API-2 | met | WebSocket `/api/v1/events`; a client that does not read is dropped at 1 MiB (HLT-4) |
| API-3 | met | The page shows `/api/v1/events` and `/api/v1/status` only |
| API-4 | not applicable | No API token is supported |
| API-5 | met | `/api/v1/info`, metric `info` |

## 12. Observability

| Requirement | Status | Evidence or reason |
| --- | --- | --- |
| OBS-1 | met | `/metrics` |
| OBS-2 | gap | The prefix is the short name `mxl_frc_`. It stays on purpose: a rename would break dashboards and alerts |
| OBS-3 | met | No metric was renamed or removed since 1.0.0 |
| OBS-4 | met | Labels are fixed names, formats and the GPU name |
| OBS-5 | met | `info{version,mxl_revision,gpu}` |
| OBS-6 | met | `timing_trusted` |
| OBS-7 | not applicable | No real-time scheduling |
| OBS-8 | met | `output_frames_late_total`, `output_frames_repeated_total`, `pairs_missing_total`, `input_resyncs_total`, `frames_fallback_total{reason}` |
| OBS-9 | met | `Metrics::render()` writes about 40 lines of text under one lock; the effect was not measured on its own |
| OBS-10 | met | JSON to stderr with a level; a missing input is not logged at every try |
| OBS-11 | met | `Metrics::render()` |

## 13. to 15 Previews, widgets, tally

| Requirement | Status | Evidence or reason |
| --- | --- | --- |
| PRV-1 to PRV-8 | not applicable | No preview; the output is an ordinary flow |
| WID-1 to WID-12 | not applicable | No widgets |
| TAL-1 to TAL-6 | not applicable | The function takes no part in tally |
| TAL-7 | met | README "Inputs and output" |

## 16. Resources, real time, security

| Requirement | Status | Evidence or reason |
| --- | --- | --- |
| SEC-1 | met | uid 1000 in the image; lab: also with uid and gid 12345 |
| SEC-2 | met | Lab: `--cap-drop ALL --security-opt no-new-privileges` |
| SEC-3 | met | Lab: `--read-only`; no temporary directory needed (README) |
| SEC-4 | not applicable | It writes its own domain |
| SEC-5 | met | No files or archives; a request body is at most 16 MiB, JSON at most 64 levels deep (`src/util/jsonutil.hpp`, `tests/unit/test_config.cpp`) |
| RES-1 | met | `docs/performance.md` (CPU part with the CPU type, memory) |
| RES-2 | not applicable | It does not bind threads to CPUs |
| RES-3 | not applicable | No memory checks |
| RES-4 | met | Built for plain x86-64 |
| RES-5 | met | Nothing in the function prevents exclusive CPUs; not tested |
| RES-6 | met | `docs/performance.md`, "Memory"; the example has a limit of 1 GiB |
| RT-1 | met | No real-time scheduling, so it is always off |
| RT-2 to RT-5 | not applicable | No real-time scheduling |
| GPU-1 | met | Optional; README, `docs/performance.md` (562 MiB, plan 640 MB) |
| GPU-2 | met | Blend and line average on the CPU; status `mode_effective`, metric `mode{mode="blend",reason="no_gpu"}` |
| GPU-3 | met | Lab: GPU memory full at the start → runs with the CPU blend until the next start. A GPU error while it runs ends the process |
| CLS-1 to CLS-6 | not applicable | A production function, not a gateway or replication agent |

## 17. Image, repository, release

| Requirement | Status | Evidence or reason |
| --- | --- | --- |
| REL-1 | met | `.github/workflows/container.yaml` never pushes a release tag twice, and stops when the registry does not say "not found" (shell part run by hand) |
| REL-2 | met | Versions since 0.1.0 |
| REL-3 | met | Labels of the image 1.0.0 checked; the licence label was changed after that |
| REL-4 | met | `container.yaml` runs all of `ci.yaml` (unit, MXL, integration, AMWA) on the tag before it builds the image; not yet seen on a real tag |
| REL-5 | met | `tests/nmos/amwa.sh` |
| REL-6 | met | README, CHANGELOG, LICENSE, NOTICE, `THIRD_PARTY_LICENSES.md`, `deploy/k8s/deployment.yaml` |
| REL-7 | met | Tracked files searched on 27 December 2026 |
| REL-8 | gap | The release notes of 1.0.0 have the changes, tag and digest, but not the commit, the MXL commit, what the platform has to change, or the rollback. To be written with the next release |
| REL-9 | gap | No fixed step for this yet; what the platform must check for 1.2.0 is at the top of its CHANGELOG section |
