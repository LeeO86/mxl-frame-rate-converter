# mxl-frame-rate-converter

Motion-compensated frame-rate converter for [MXL](https://github.com/dmf-mxl/mxl) video flows, on NVIDIA GPUs, with NMOS. Part of mxl-stack.

First target: 1080p59.94 in, 1080p50 out.

Status: work in progress, no release yet. The GPU engine and its test tool exist (M0); the MXL function comes next. See `SPECIFICATION.md` and `IMPLEMENTATION_PLAN.md`.

## How it works, in short

To make a 50p picture that falls between two 59.94p pictures, the converter finds out how every 8×8 block moved from the first picture to the second (the motion vectors). It then moves the content of both pictures to the in-between position and mixes them. A plain blend would show a double image of everything that moves; moving the content first avoids that.

## Build

Needs the CUDA toolkit 12, CMake ≥ 3.24 and Ninja. Or use Docker:

```sh
docker build -t mxl-frc:dev -f docker/Dockerfile .                       # also runs the unit tests
docker run --rm --gpus all --entrypoint gpu-tests mxl-frc:dev             # GPU tests
docker run --rm --gpus all -v "$PWD/clips:/clips:ro" mxl-frc:dev /clips/clip.yuv
```

`mxl-frc-eval` takes a raw `yuv422p10le` 1080p clip at 59.94 or 60 frames per second (`ffmpeg -i clip.mov -pix_fmt yuv422p10le -f rawvideo clip.yuv`), or `--synthetic`. It drops every second picture, rebuilds it, and prints the PSNR of the motion path and of a plain blend, and the GPU time.

## Licence

MIT, see `LICENSE`.
