# Performance

Measured with 1080p59.94 v210 in and 1080p50 out, mode `motion`. The input was the synthetic moving scene from `mxl-frc-labtool feed --synthetic`, unless a row says otherwise.

"Per picture" is the converter's own time for one output picture: upload of new input pictures, motion search and interpolation on the GPU, download (`convert_seconds`, `ms_avg`/`ms_max` in `/api/v1/status`).

## Which delay to use

| GPU | `FRC_DELAY_MS` | Why |
| --- | --- | --- |
| A4000 class (also shared by time-slicing) | 50 (default) | 11 ms average, 23 ms worst in 70 min |
| A16 (one of its four GPUs) | 80 | 18–20 ms average, up to about 30 ms |

A picture that would not be ready in time is blended instead (`frames_fallback_total{reason="late"}`). If the writer still has no picture, it repeats the last one (`output_frames_repeated_total`). Both should stay at 0, or very close to it, with the delays above.

## A4000 (platform, shared GPU)

The A4000 was time-sliced with two other real-time functions (SRT encoder, multiviewer). NMOS was registered, and the route was set over IS-05. Image git-94910d3, before the CPU fix.

| Run | Delay | Length | Average / max per picture | Late, repeated, fallback, missing | Copied |
| --- | --- | --- | --- | --- | --- |
| 1 | 80 ms | 2.5 min | 12.2 / 20.6 ms | 0 | 4.0 % |
| 2 + 3 | 50 ms | 70 min (212,567 pictures) | 11.2 / 22.7 ms | 0 | 4.1 % |

- Spread over runs 2 and 3: 93 % of the pictures under 16 ms, 99.6 % under 20 ms, none over 30 ms. So p99 is between 16 and 20 ms, not under the 8 ms first estimated (SPECIFICATION §12). The A4000 was shared, and 0 late at delay 50 is what counts.
- GPU memory: about 340 MB for the converter, steady over the hour.
- The other functions on the GPU got no new late or missed frames.

## A16 (lab, one GPU to itself)

| Image | Delay | Length | CPU | Average / max per picture | Late, repeated, fallback |
| --- | --- | --- | --- | --- | --- |
| M2 | 80 ms | 1 h | — | 18 / 25 ms | 0 |
| before the CPU fix | 50 ms | 2 × 3 min | 1.01 core | 18.1–19.4 / 28.5 ms | 0 late; up to 4 repeated, 2 fallback |
| after the CPU fix | 50 ms | 2 × 3 min | 0.20 core | 19.3–19.9 / 30–32 ms | 0 late; up to 5 repeated, 8 fallback |
| after the CPU fix | 80 ms | 5 min | 0.18 core | 19.5 / 29.1 ms | 0 late, 0 repeated, 1 fallback |

Delay 50 is too short for the A16: use 80 there.

## CPU

The converter thread used to spin a CPU core while it waited for the GPU (CUDA's default way of waiting). That cost about `ms_avg` × 50 ms of CPU per second: 0.71 core on the platform, 1.0 core in the lab. Since 0.1.0 the thread sleeps while it waits (`cudaDeviceScheduleBlockingSync`).

- Lab A16: 1.01 → 0.20 core. About 0.06 core of that is the writer thread copying pictures into the output flow.
- Waking up costs about 0.5–1 ms per picture, and 2–3 ms on the maximum.
- On a busy host the wake-up can come late. Lab A16, delay 80, 3 min each, host load 2–12: spinning 0 fallback (0 and 2 repeated); sleeping 2 and 28 fallback (1 and 11 repeated), 0 late in all runs. On the A4000 (11 ms per picture, delay 50) the margin is much larger. If the platform shows fallbacks, a later version can spin again for the last part of the GPU time.

## Image size

Since 0.1.0 the image uses the small CUDA `base` image (with cudart) and copies in only cuFFT. Before, it used the full CUDA `runtime` image. Uncompressed size: 2.43 GB → 0.84 GB.
