# mxl-frame-rate-converter

Motion-compensated frame-rate converter for [MXL](https://github.com/dmf-mxl/mxl) video flows, on NVIDIA GPUs, with NMOS. Part of mxl-stack.

First target: 1080p59.94 in, 1080p50 out.

Status: test release 0.1.0 (private image `ghcr.io/leeo86/mxl-frame-rate-converter:0.1.0`). The GPU engine (M0, M1), the MXL function (M2) and its NMOS node (M3) are done. See `SPECIFICATION.md`, `IMPLEMENTATION_PLAN.md`, and `docs/performance.md` for speed per GPU and which `FRC_DELAY_MS` to use (50 on an A4000, 80 on an A16).

## How it works, in short

To make a 50p picture that falls between two 59.94p pictures, the converter finds out how every 8×8 block moved from the first picture to the second (the motion vectors). It then moves the content of both pictures to the in-between position and mixes them. A plain blend would show a double image of everything that moves; moving the content first avoids that.

## Build

Needs the CUDA toolkit 12, CMake ≥ 3.24 and Ninja. Or use Docker:

```sh
docker build -t mxl-frc:dev -f docker/Dockerfile .                       # also runs the unit tests
docker run --rm --gpus all --entrypoint gpu-tests mxl-frc:dev             # GPU tests
docker run --rm --gpus all -v "$PWD/clips:/clips:ro" mxl-frc:dev /clips/clip.yuv
```

Run the function. It is an NMOS node with one receiver (the 1080p59.94 input) and one sender (the 1080p50 output). A controller routes the input with IS-05; the route is saved in `routes.json` in the state directory and comes back after a restart.

```sh
docker run -d --gpus '"device=0"' --network host \
  -e NMOS_REGISTRY_ADDRESS=<registry> -v /dev/shm/mxl:/Volumes/mxl -v "$PWD/state:/config" mxl-frc:dev
```

`/api/v1/info` shows the receiver id. Without a controller, route it by hand:

```sh
curl -X PATCH -H 'Content-Type: application/json' \
  http://<host>:3352/x-nmos/connection/v1.2/single/receivers/<receiver id>/staged \
  -d '{"master_enable":true,"activation":{"mode":"activate_immediate"},
       "transport_params":[{"mxl_domain_id":"<input domain id>","mxl_flow_id":"<input flow id>"}]}'
```

`docker/docker-compose.demo.yaml` runs everything on one machine with a GPU: a registry, a moving test picture, the converter, Prometheus and Grafana. `deploy/k8s/deployment.yaml` is an example for Kubernetes.

The status page is on port 8200; `/api/v1/status`, `/metrics`, `/livez` and `/readyz` are there too. Without a GPU the function still runs, with a plain blend on the CPU, and says so on the page.

The AMWA NMOS tests run in CI (`tests/nmos/amwa.sh`, with the node from the image through `tests/nmos/node-in-image.sh`).

`mxl-frc-labtool` helps in the lab: `feed` writes a 1080p59.94 flow from a raw clip (looped) or a synthetic scene, `grab` saves output grains to a file.

`mxl-frc-eval` takes a raw `yuv422p10le` 1080p clip at 59.94 or 60 frames per second (`ffmpeg -i clip.mov -pix_fmt yuv422p10le -f rawvideo clip.yuv`), or `--synthetic`. It drops every second picture, rebuilds it, and prints the PSNR of the motion path and of a plain blend, and the GPU time.

## Licence

MIT, see `LICENSE`.
