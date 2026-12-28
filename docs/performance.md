# Performance

Measured with 1080p59.94 v210 in and 1080p50 out, mode `motion`. The input was the synthetic moving scene from `mxl-frc-labtool feed --synthetic`, unless a row says otherwise.

"Per picture" is the converter's own time for one output picture: upload of new input pictures, motion search and interpolation on the GPU, download (`convert_seconds`, `ms_avg`/`ms_max` in `/api/v1/status`).

## Which delay to use

| GPU | `FRC_DELAY_MS` | Why |
| --- | --- | --- |
| A4000 class (also shared by time-slicing) | 50 (default) | 11 ms average, 23 ms worst in 70 min |
| A4000 class, shared and busy, output at 59.94 or 60 | 80 | at 50: 0.85 % blended, 0.27 % repeated (1.0.0) |
| A16 (one of its four GPUs) | 80 | 18–20 ms average, up to about 30 ms |

A picture that would not be ready in time is blended instead (`frames_fallback_total{reason="late"}`). If the writer still has no picture, it repeats the last one (`output_frames_repeated_total`). Both should stay at 0, or very close to it, with the delays above.

## A4000 (platform, shared GPU)

The A4000 was time-sliced with two other real-time functions (SRT encoder, multiviewer). NMOS was registered, and the route was set over IS-05. Image git-94910d3, before the CPU fix.

| Run | Delay | Length | Average / max per picture | Late, repeated, fallback, missing | Copied |
| --- | --- | --- | --- | --- | --- |
| 1 | 80 ms | 2.5 min | 12.2 / 20.6 ms | 0 | 4.0 % |
| 2 + 3 | 50 ms | 70 min (212,567 pictures) | 11.2 / 22.7 ms | 0 | 4.1 % |

- Spread over runs 2 and 3: 93 % of the pictures under 16 ms, 99.6 % under 20 ms, none over 30 ms. So p99 is between 16 and 20 ms, not under the 8 ms first estimated (SPECIFICATION §12). The A4000 was shared, and 0 late at delay 50 is what counts.
- GPU memory: about 340 MB of the converter's own buffers, steady over the hour. With the CUDA context, `nvidia-smi` shows about 560 MiB (1.0.0 below).
- The other functions on the GPU got no new late or missed frames.

## A4000 (platform, shared GPU), 1.0.0 rate pairs

Image 1.0.0, `FRC_DELAY_MS=50`, 10 minutes per test. The A4000 was time-sliced with three other real-time functions (SRT encoder, replay, multiviewer) and was about 94 % busy. Source: mxl-test-player 1.3.4, a 1080p25 clip converted by the player to each format and looped (so some input pictures repeat). Per-test numbers come from the increase of `convert_seconds` over the window.

| Test | Delay | Average per picture | Over 20 ms | Late, repeated, fallback | Interpolated / copied | CPU avg / max |
| --- | --- | --- | --- | --- | --- | --- |
| 1080p59.94 → 1080p50 | 60 ms | 16.7 ms | 5.4 % (max 32 ms) | 0, 0, 0 | 96 % / 4 % | 0.49 / 0.51 core |
| 1080i50 → 1080p50 | 100 ms | 4.9 ms | 0 | 0, 0, 0 | 0 % / 100 % (deinterlace only) | 0.37 / 0.38 core |
| 1080i59.94 → 1080p50 | 100 ms | 11.3 ms | 8 pictures (none over 30 ms) | 0, 0, 0 | 96 % / 4 % | 0.36 / 0.37 core |
| 1080p50 → 1080p59.94 | 50 ms | 15.0 ms | 6.2 % (none over 30 ms) | 0, 97 (0.27 %), 308 (0.85 %) | 96 % / 4 % | 0.58 / 0.60 core |

- GPU memory: 562 MiB in `nvidia-smi` (the converter's buffers plus the CUDA context). Plan about 640 MB.
- 59.94 output leaves only 16.7 ms per picture. On a busy shared A4000, delay 50 is too short for it: some pictures are blended or repeated. Use delay 80 there, or a GPU with less load.
- CPU is at the 0.5-core target for 59.94 → 50 and above it for 50 → 59.94 (more output pictures per second).

## A16 (lab, one GPU to itself)

| Image | Delay | Length | CPU | Average / max per picture | Late, repeated, fallback |
| --- | --- | --- | --- | --- | --- |
| M2 | 80 ms | 1 h | — | 18 / 25 ms | 0 |
| before the CPU fix | 50 ms | 2 × 3 min | 1.01 core | 18.1–19.4 / 28.5 ms | 0 late; up to 4 repeated, 2 fallback |
| after the CPU fix | 50 ms | 2 × 3 min | 0.20 core | 19.3–19.9 / 30–32 ms | 0 late; up to 5 repeated, 8 fallback |
| after the CPU fix | 80 ms | 5 min | 0.18 core | 19.5 / 29.1 ms | 0 late, 0 repeated, 1 fallback |

Delay 50 is too short for the A16: use 80 there.

### 1080p50 → 1080p59.94 on the A16, every output picture checked

Code of 1.1.0 before the release, 3 minutes each, one A16 GPU, host load 7–21 of 48 threads. The source writes its picture number as a grey level into a strip, so the time of the content can be read back from every output picture. The synthetic scene has a hard cut every 1.2 s.

| Run | Delay `D` | Age of the content (1st to 99th percentile) | Late | Repeated | Blended instead of motion | Average / max per picture |
| --- | --- | --- | --- | --- | --- | --- |
| 50 → 59.94, `motion`, `FRC_DELAY_MS=80` | 83.4 ms | 83.2–83.7 ms | 0 | 56 of 11,019 (0.5 %) | 1,541 (14 %) | 16.5 / 28.5 ms |
| 50 → 59.94, `motion`, `FRC_DELAY_MS=50` | 50.05 ms | 49.8–50.3 ms | 0 | 57 of 10,983 (0.5 %) | 1,476 (13 %) | 16.7 / 28.2 ms |
| 50 → 59.94, `blend`, `FRC_DELAY_MS=80` | 83.4 ms | 83.2–83.7 ms | 0 | 0 of 10,954 | – | 3.7 / 13.4 ms |
| 59.94 → 50, `motion`, `FRC_DELAY_MS=80` | 80 ms | 79.8–80.2 ms | 0 | 15 of 9,145 (0.2 %) | 66 (0.7 %) | 18.7 / 30.8 ms |

- The timing is right: the content is always exactly `D` old, without drift, and the motion steps evenly. Audio that is delayed by `D` (`delay_seconds`) stays in sync.
- Repeated pictures show content one picture older. The ones looked at were at the hard cut of the scene.
- A longer delay does not help the A16 here: it needs 16.5 ms per picture and has 16.7 ms. It needs a faster GPU; delay 80 on an A4000-class GPU is not measured yet.

## CPU

The converter thread used to spin a CPU core while it waited for the GPU (CUDA's default way of waiting). That cost about `ms_avg` × 50 ms of CPU per second: 0.71 core on the platform, 1.0 core in the lab. Since 0.1.0 the thread sleeps while it waits (`cudaDeviceScheduleBlockingSync`).

- Lab A16 (Intel Xeon Gold 6136, 3.0 GHz): 1.01 → 0.20 core. About 0.06 core of that is the writer thread copying pictures into the output flow.
- Waking up costs about 0.5–1 ms per picture, and 2–3 ms on the maximum.
- On a busy host the wake-up can come late. Lab A16, delay 80, 3 min each, host load 2–12: spinning 0 fallback (0 and 2 repeated); sleeping 2 and 28 fallback (1 and 11 repeated), 0 late in all runs. On the A4000 (11 ms per picture, delay 50) the margin is much larger. If the platform shows fallbacks, a later version can spin again for the last part of the GPU time.

## Memory

- Host memory: about 145 MB with the CPU type above and one A16 (container, 1080p50 → 1080p59.94, including the output flow).
- The output flow is shared memory and counts towards the container: 5.5 MB per picture, 10 pictures (55 MB) at 50p with the default history of 200 ms, 12 pictures (66 MB) at 60p. A longer history needs more.

## Image size

Since 0.1.0 the image uses the small CUDA `base` image (with cudart) and copies in only cuFFT. Before, it used the full CUDA `runtime` image. Uncompressed size: 2.43 GB → 0.84 GB.
