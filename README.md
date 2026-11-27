# mxl-frame-rate-converter

Motion-compensated frame-rate converter for [MXL](https://github.com/dmf-mxl/mxl) video flows, on NVIDIA GPUs, with NMOS. Part of mxl-stack.

First target: 1080p59.94 in, 1080p50 out.

Status: work in progress, no release yet. The GPU engine (M0, M1) and the MXL function without NMOS (M2) exist; NMOS comes next. See `SPECIFICATION.md` and `IMPLEMENTATION_PLAN.md`.

## How it works, in short

To make a 50p picture that falls between two 59.94p pictures, the converter finds out how every 8×8 block moved from the first picture to the second (the motion vectors). It then moves the content of both pictures to the in-between position and mixes them. A plain blend would show a double image of everything that moves; moving the content first avoids that.

## Build

Needs the CUDA toolkit 12, CMake ≥ 3.24 and Ninja. Or use Docker:

```sh
docker build -t mxl-frc:dev -f docker/Dockerfile .                       # also runs the unit tests
docker run --rm --gpus all --entrypoint gpu-tests mxl-frc:dev             # GPU tests
docker run --rm --gpus all -v "$PWD/clips:/clips:ro" mxl-frc:dev /clips/clip.yuv
```

Run the function (the input route comes from `routes.json` in the state directory until NMOS is there):

```sh
docker run -d --gpus '"device=0"' -p 8200:8200 \
  -v /dev/shm/mxl:/Volumes/mxl -v "$PWD/state:/config" mxl-frc:dev
# state/routes.json:
# {"routes":[{"enable":true,"domain_id":"<input domain id>","flow_id":"<input flow id>","sender_id":""}]}
```

The status page is on port 8200; `/api/v1/status`, `/metrics`, `/livez` and `/readyz` are there too. Without a GPU the function still runs, with a plain blend on the CPU, and says so on the page.

`mxl-frc-labtool` helps in the lab: `feed` writes a 1080p59.94 flow from a raw clip (looped) or a synthetic scene, `grab` saves output grains to a file.

`mxl-frc-eval` takes a raw `yuv422p10le` 1080p clip at 59.94 or 60 frames per second (`ffmpeg -i clip.mov -pix_fmt yuv422p10le -f rawvideo clip.yuv`), or `--synthetic`. It drops every second picture, rebuilds it, and prints the PSNR of the motion path and of a plain blend, and the GPU time.

## Licence

MIT, see `LICENSE`.
