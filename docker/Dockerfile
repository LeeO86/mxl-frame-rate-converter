# syntax=docker/dockerfile:1
# The function image (SPECIFICATION §3, §11): CUDA runtime base, uid 1000. MXL_REF is the MXL pin
# (also the io.dmf.mxl.revision label). nmos-cpp comes with M3.
ARG CUDA_VERSION=12.6.3

FROM nvidia/cuda:${CUDA_VERSION}-devel-ubuntu24.04 AS build
ARG MXL_REF=218ddaa0a08c12ffe75fc475ae65aa3d9eef16d7
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
        build-essential cmake ninja-build git pkg-config curl zip unzip tar ca-certificates python3 \
    && rm -rf /var/lib/apt/lists/*

# libmxl at the pin, its dependencies through vcpkg (as the sibling functions).
RUN git clone --depth 1 https://github.com/microsoft/vcpkg /opt/vcpkg \
    && /opt/vcpkg/bootstrap-vcpkg.sh -disableMetrics
RUN git init /tmp/mxl \
    && git -C /tmp/mxl remote add origin https://github.com/dmf-mxl/mxl.git \
    && git -C /tmp/mxl fetch --depth 1 origin "${MXL_REF}" \
    && git -C /tmp/mxl checkout FETCH_HEAD
COPY docker/mxl-vcpkg.json /tmp/mxl-manifest/vcpkg.json
RUN BASELINE="$(git -C /opt/vcpkg rev-parse HEAD)" \
    && sed -i "1a\\  \"builtin-baseline\": \"${BASELINE}\"," /tmp/mxl-manifest/vcpkg.json
RUN cmake -S /tmp/mxl -B /tmp/mxl/build -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE=/opt/vcpkg/scripts/buildsystems/vcpkg.cmake \
        -DVCPKG_MANIFEST_DIR=/tmp/mxl-manifest \
        -DCMAKE_BUILD_TYPE=Release \
        -DBUILD_TESTS=OFF -DBUILD_TOOLS=OFF -DBUILD_UTILS=OFF -DBUILD_DOCS=OFF \
        -DMXL_ENABLE_FABRICS_OFI=OFF \
        -DCMAKE_INSTALL_PREFIX=/opt/mxl \
    && cmake --build /tmp/mxl/build -j"$(nproc)" \
    && cmake --install /tmp/mxl/build

WORKDIR /src
COPY CMakeLists.txt ./
COPY src/ src/
COPY tools/ tools/
COPY tests/ tests/
COPY third_party/ third_party/
RUN cmake -B /build -G Ninja -DCMAKE_BUILD_TYPE=Release -DFRC_MXL_REVISION="${MXL_REF}" \
        -DCMAKE_PREFIX_PATH="/opt/mxl;/tmp/mxl/build/vcpkg_installed/x64-linux" \
    && cmake --build /build -j"$(nproc)" \
    && /build/unit-tests

FROM nvidia/cuda:${CUDA_VERSION}-runtime-ubuntu24.04 AS runtime
ARG MXL_REF=218ddaa0a08c12ffe75fc475ae65aa3d9eef16d7
ENV NVIDIA_DRIVER_CAPABILITIES=compute,utility
COPY --from=build /opt/mxl/lib/ /usr/local/lib/
COPY --from=build /tmp/mxl/build/vcpkg_installed/x64-linux/lib/ /usr/local/lib/
COPY --from=build /build/mxl-frame-rate-converter /build/mxl-frc-eval /build/mxl-frc-labtool /build/gpu-tests /usr/local/bin/
COPY LICENSE NOTICE /usr/share/doc/mxl-frame-rate-converter/
LABEL io.dmf.mxl.revision="${MXL_REF}"
# The CUDA image has a user with uid 1000 already (ubuntu); /config is the state directory.
RUN ldconfig && mkdir -p /config && chown 1000:1000 /config
USER 1000:1000
# Web, REST, probes, metrics; NMOS (+1 reserved) from M3.
EXPOSE 8200 3352 3353
ENTRYPOINT ["/usr/local/bin/mxl-frame-rate-converter"]
