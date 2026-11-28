# syntax=docker/dockerfile:1
# M0: the engine, the eval tool and the tests (IMPLEMENTATION_PLAN.md). MXL and nmos-cpp come in M2/M3.
ARG CUDA_VERSION=12.6.3

FROM nvidia/cuda:${CUDA_VERSION}-devel-ubuntu24.04 AS build
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
        cmake ninja-build \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY CMakeLists.txt ./
COPY src/ src/
COPY tools/ tools/
COPY tests/ tests/
COPY third_party/ third_party/
RUN cmake -B /build -G Ninja -DCMAKE_BUILD_TYPE=Release \
    && cmake --build /build -j"$(nproc)" \
    && /build/unit-tests

FROM nvidia/cuda:${CUDA_VERSION}-runtime-ubuntu24.04
ENV NVIDIA_DRIVER_CAPABILITIES=compute,utility
COPY --from=build /build/mxl-frc-eval /build/gpu-tests /usr/local/bin/
USER 1000:1000
ENTRYPOINT ["/usr/local/bin/mxl-frc-eval"]
