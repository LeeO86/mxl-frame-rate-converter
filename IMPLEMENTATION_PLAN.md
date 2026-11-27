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

## M2 — MXL function

- Reader (every grain, upload to the device ring), converter thread, TAI-paced writer (§2).
- Config, REST, status page, metrics, probes, exit codes.
- Docker image (CUDA runtime base, uid 1000), `publish` workflow to the private GHCR package.
- Lab: mxl-test-player 1080p59.94 → converter → mxl-webrtc-monitor; 1 h, 0 late grains.

Check: the lab run, `/metrics` numbers, a look at the monitor.

## M3 — NMOS and deployment

- nmos-cpp node, IS-05 receiver, sender, route persistence, BCP-007-03.
- AMWA tests (IS-04-01, IS-05-01, IS-05-02, BCP-007-03-01) in CI.
- `docker/docker-compose.demo.yaml`, `deploy/k8s/deployment.yaml`, `deploy/grafana/`.

Check: AMWA results; routing from a controller in the lab.

## M4 — First test release

- Performance on an A4000-class GPU and on the lab GPU (`docs/performance.md`).
- Patent check of the method (maintainer).
- Release 0.1.0 (test) to the private package; platform test with the maintainer's OK.
- Repository and package public after the maintainer's OK.

## Deviations

1. 1.0 uses only the pictures A and B (§2.1, §4). The prototype's one-sided occlusion errors needed P and N but made the result worse, so they are off; P and N return with the occlusion work of M1. Minimum delay drops to one input frame plus processing; default 50 ms.
