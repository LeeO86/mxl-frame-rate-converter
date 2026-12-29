# syntax=docker/dockerfile:1
# The function image (SPECIFICATION §3, §11): small CUDA base (cudart) plus cuFFT, uid 1000. MXL_REF is the MXL pin
# (also the io.dmf.mxl.revision label). NMOS_CPP_REF is the nmos-cpp pin of the sibling functions.
ARG CUDA_VERSION=12.6.3

# The web UI (Vue 3 + Vite) as one HTML file, embedded into the binary.
FROM node:22-bookworm AS webui
WORKDIR /web
COPY web/package.json web/package-lock.json ./
RUN npm ci --no-fund --no-audit
COPY web/ ./
RUN npm run build

FROM nvidia/cuda:${CUDA_VERSION}-devel-ubuntu24.04 AS build
ARG MXL_REF=218ddaa0a08c12ffe75fc475ae65aa3d9eef16d7
ARG NMOS_CPP_REF=fe303849527394b03bdedc8f161f377fe458bb62
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
        build-essential cmake ninja-build git pkg-config curl zip unzip tar ca-certificates python3 \
        bison flex autoconf automake libtool \
        libboost-system-dev libboost-thread-dev libboost-chrono-dev \
        libboost-date-time-dev libboost-regex-dev libboost-random-dev \
        libboost-filesystem-dev libcpprest-dev nlohmann-json3-dev \
        libssl-dev uuid-dev libavahi-compat-libdnssd-dev \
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

RUN git init /opt/nmos-cpp \
    && git -C /opt/nmos-cpp remote add origin https://github.com/sony/nmos-cpp.git \
    && git -C /opt/nmos-cpp fetch --depth 1 origin "${NMOS_CPP_REF}" \
    && git -C /opt/nmos-cpp checkout FETCH_HEAD

WORKDIR /src
COPY CMakeLists.txt ./
COPY src/ src/
COPY tools/ tools/
COPY tests/ tests/
COPY third_party/ third_party/
COPY cmake/ cmake/
COPY --from=webui /web/dist web/dist
RUN cmake -B /build -G Ninja -DCMAKE_BUILD_TYPE=Release -DFRC_MXL_REVISION="${MXL_REF}" \
        -DFRC_WITH_NMOS=ON -DNMOS_CPP_DIR=/opt/nmos-cpp/Development -DFRC_USE_PREBUILT_WEBUI=ON \
        -DCMAKE_PREFIX_PATH="/opt/mxl;/tmp/mxl/build/vcpkg_installed/x64-linux" \
    && cmake --build /build -j"$(nproc)" \
    && /build/unit-tests && /build/mxl-tests
# In memory: on a slow disk a new flow takes longer than the second the test allows.
RUN --mount=type=tmpfs,target=/run/mxl TMPDIR=/run/mxl LD_LIBRARY_PATH=/opt/mxl/lib python3 tests/integration/sender_enable.py /build/mxl-frame-rate-converter
COPY docker/third-party.sh docker/
COPY web/package-lock.json web/
COPY --from=webui /web/node_modules/vue/LICENSE /tmp/vue-LICENSE
RUN MXL_REF="${MXL_REF}" NMOS_CPP_REF="${NMOS_CPP_REF}" docker/third-party.sh /third-party

FROM nvidia/cuda:${CUDA_VERSION}-base-ubuntu24.04 AS runtime
ARG MXL_REF=218ddaa0a08c12ffe75fc475ae65aa3d9eef16d7
ENV NVIDIA_DRIVER_CAPABILITIES=compute,utility
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
        ca-certificates libcpprest2.10 libboost-chrono1.83.0t64 libboost-thread1.83.0 libssl3t64 libavahi-compat-libdnssd1 \
    && rm -rf /var/lib/apt/lists/*
# The binaries need only cudart (in the base image) and cuFFT, not the whole CUDA runtime image.
COPY --from=build /usr/local/cuda/lib64/libcufft.so.11* /usr/local/lib/
COPY --from=build /opt/mxl/lib/ /usr/local/lib/
COPY --from=build /tmp/mxl/build/vcpkg_installed/x64-linux/lib/ /usr/local/lib/
COPY --from=build /build/mxl-frame-rate-converter /build/mxl-frc-eval /build/mxl-frc-labtool /build/gpu-tests /usr/local/bin/
COPY --from=build /third-party/ /usr/share/doc/mxl-frame-rate-converter/
COPY LICENSE NOTICE /usr/share/doc/mxl-frame-rate-converter/
LABEL io.dmf.mxl.revision="${MXL_REF}"
# The CUDA image has a user with uid 1000 already (ubuntu); /config is the state directory.
RUN ldconfig \
    && dpkg-query -W -f '${Package} ${Version}\n' > /usr/share/doc/mxl-frame-rate-converter/ubuntu-packages.txt \
    && mkdir -p /config && chown 1000:1000 /config
USER 1000:1000
# Web, REST, probes, metrics; NMOS Node and Connection APIs (+1 reserved).
EXPOSE 8200 3352 3353
ENTRYPOINT ["/usr/local/bin/mxl-frame-rate-converter"]
