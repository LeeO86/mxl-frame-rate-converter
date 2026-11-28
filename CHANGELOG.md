# Changelog

## Unreleased

- M0: CUDA engine (block search, phase correlation, candidate choice, median, cubic interpolation), exact 59.94 → 50 timing, v210 on CPU and GPU, `mxl-frc-eval`, unit and GPU tests.
- M1 part 1: propagation passes with a capped smoothness term and a true vector median; removes the loop shapes on thin beams and the glitch at object outlines. `mxl-frc-eval --propagate/--smooth/--smooth-cap`.
- M1 part 2: consistency of each vector with the block-search field; removes the last loop on thin lines (TunnelFlag +1.2 dB). `mxl-frc-eval --cons/--cons-cap`.
- M2: the MXL function `mxl-frame-rate-converter` (without NMOS): converter thread that reads the input pictures it needs from the input flow, TAI-paced 1080p50 writer, late fallback to blend, CPU blend without a GPU; config (env > file > defaults), REST, status page, metrics, probes, exit codes; `mxl-frc-labtool` (lab feed and grabber); image with libmxl; `Container` workflow to the private GHCR package.
