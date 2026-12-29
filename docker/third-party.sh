#!/bin/bash
# Writes the list of the third-party software in the image and the licence texts:
#   docker/third-party.sh OUT  ->  OUT/THIRD_PARTY_LICENSES.md, OUT/licenses/<name>.txt
# Runs in the build stage of docker/Dockerfile, which has all the sources; a missing licence text ends it with an
# error. The copy in the repository is the output of the last run.
set -euo pipefail
out=$1
repo=$(cd "$(dirname "$0")/.." && pwd)
: "${MXL_REF:?}" "${NMOS_CPP_REF:?}"
: "${MXL_SRC:=/tmp/mxl}" "${NMOS_SRC:=/opt/nmos-cpp}" "${VUE_LICENSE:=/tmp/vue-LICENSE}"
vcpkg=$MXL_SRC/build/vcpkg_installed/x64-linux/share
nmos_vendored=$NMOS_SRC/Development/third_party
mkdir -p "$out/licenses"
list=$out/THIRD_PARTY_LICENSES.md

# row <name> <version> <licence> <source> <use> <file with the licence text>
row() {
    cp "$6" "$out/licenses/$1.txt"
    echo "| $1 | $2 | $3 | $4 | $5 | \`licenses/$1.txt\` |" >> "$list"
}
port() { sed -n "/\"versionInfo\"/{s/.*: \"\(.*\)\".*/\1/p;q}" "$vcpkg/$1/vcpkg.spdx.json"; }
package() { dpkg-query -W -f '${Version}' "$1"; }
mit() { printf '%s\n\n' "$1"; sed -n '/^Permission is hereby granted/,$p' "$vcpkg/fmt/copyright" | sed '/^--- Optional/,$d'; }

cat > "$list" <<'TEXT'
# Third-party software in the image

Made by `docker/third-party.sh` during the image build. The source code of mxl-frame-rate-converter is MIT (`LICENSE`). The container image is not only MIT: the program in it is linked with Apache-2.0 code (MXL, nmos-cpp) and with NVIDIA's CUDA runtime and cuFFT, which are not open source and come under the NVIDIA CUDA EULA. In the image this file and the licence texts are in `/usr/share/doc/mxl-frame-rate-converter/`; a text is named there relative to that directory.

| Name | Version | Licence | Source | Use | Text |
| --- | --- | --- | --- | --- | --- |
TEXT

row MXL "$MXL_REF" Apache-2.0 https://github.com/dmf-mxl/mxl "shared library" "$MXL_SRC/LICENSE.txt"
row fmt "$(port fmt)" MIT https://github.com/fmtlib/fmt "in libmxl" "$vcpkg/fmt/copyright"
row spdlog "$(port spdlog)" MIT https://github.com/gabime/spdlog "in libmxl" "$vcpkg/spdlog/copyright"
row stduuid "$(port stduuid)" MIT https://github.com/mariusbancila/stduuid "in libmxl" "$vcpkg/stduuid/copyright"
row ms-gsl "$(port ms-gsl)" MIT https://github.com/microsoft/GSL "in libmxl" "$vcpkg/ms-gsl/copyright"
row libuuid "$(port libuuid)" BSD-3-Clause https://sourceforge.net/projects/libuuid/ "in libmxl" /usr/share/doc/uuid-dev/copyright
row picojson 1.3.0 BSD-2-Clause https://github.com/kazuho/picojson "in the binary and in libmxl" "$vcpkg/picojson/copyright"
row nmos-cpp "$NMOS_CPP_REF" Apache-2.0 https://github.com/sony/nmos-cpp "in the binary, with the AMWA NMOS schemas (Apache-2.0)" "$NMOS_SRC/LICENSE"
mit "$(sed -n '/^# jwt-cpp/,$p' "$nmos_vendored/jwt-cpp/README.md")" > "$out/jwt-cpp.tmp"
row jwt-cpp "as in nmos-cpp" MIT https://github.com/Thalhammer/jwt-cpp "in the binary" "$out/jwt-cpp.tmp"
mit "$(cat "$nmos_vendored/nlohmann/README.md")" > "$out/nlohmann.tmp"
row nlohmann-json 3.11.3 MIT "https://github.com/nlohmann/json, https://github.com/pboettch/json-schema-validator" "in the binary, with its schema validator" "$out/nlohmann.tmp"
rm "$out/jwt-cpp.tmp" "$out/nlohmann.tmp"
row websocketpp "$(package libwebsocketpp-dev)" BSD-3-Clause https://github.com/zaphoyd/websocketpp "in the binary (headers)" /usr/share/doc/libwebsocketpp-dev/copyright
row boost "$(package libboost1.83-dev)" BSL-1.0 https://www.boost.org "in the binary (headers); its libraries are Ubuntu packages" /usr/share/doc/libboost1.83-dev/copyright
row vue "$(sed -n '/"node_modules\/vue": {/,/}/s/.*"version": "\(.*\)".*/\1/p' "$repo/web/package-lock.json")" MIT https://github.com/vuejs/core "in the web UI" "$VUE_LICENSE"
row cuda-runtime "$(package cuda-cudart-12-6)" "NVIDIA CUDA EULA" https://developer.nvidia.com/cuda-toolkit "shared library, from the base image" /usr/share/doc/cuda-cudart-12-6/copyright
row cufft "$(package libcufft-12-6)" "NVIDIA CUDA EULA" https://developer.nvidia.com/cufft "shared library" /usr/share/doc/libcufft-12-6/copyright

cat >> "$list" <<'TEXT'

The base image is `nvidia/cuda` on Ubuntu 24.04; it also has NVIDIA's `cuda-compat` libraries (NVIDIA licence). The rest are packages of Ubuntu, among them cpprestsdk (MIT), OpenSSL (Apache-2.0) and the Avahi client libraries (LGPL-2.1-or-later), which the program is linked with, and the usual programs of a Ubuntu base system, some of them under the GPL. The names and versions of all packages are in `ubuntu-packages.txt` next to this file in the image, their licence texts in `/usr/share/doc/<package>/copyright`, the sources of Ubuntu's at https://launchpad.net/ubuntu.
TEXT
if find "$out/licenses" -type f -size -40c | grep .; then
    echo "licence text missing or empty" >&2
    exit 1
fi
chmod -R a+rX "$out"
