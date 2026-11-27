# Changelog

## Unreleased

- M0: CUDA engine (block search, phase correlation, candidate choice, median, cubic interpolation), exact 59.94 → 50 timing, v210 on CPU and GPU, `mxl-frc-eval`, unit and GPU tests.
- M1 part 1: propagation passes with a capped smoothness term and a true vector median; removes the loop shapes on thin beams and the glitch at object outlines. `mxl-frc-eval --propagate/--smooth/--smooth-cap`.
- M1 part 2: consistency of each vector with the block-search field; removes the last loop on thin lines (TunnelFlag +1.2 dB). `mxl-frc-eval --cons/--cons-cap`.
