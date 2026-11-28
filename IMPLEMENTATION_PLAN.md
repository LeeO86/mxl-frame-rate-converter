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
2. M1 "picture border" item dropped: the glitch seen in the prototype crops was at a face outline, not at the picture border; propagation fixed it.
3. M1 occlusion item dropped. The error maps of the worst test pictures show thin lines along all edges (zoom while driving, bending cloth), not bands at object edges. With only A and B there is no signal for which side is hidden; P and N need straight motion over 4 frames in the test (twice the real gap), which made them fail before. Revisit only if lab pictures show halos at object edges.
