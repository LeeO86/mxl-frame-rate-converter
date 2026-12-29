# Third-party software in the image

Made by `docker/third-party.sh` during the image build. The source code of mxl-frame-rate-converter is MIT (`LICENSE`). The container image is not only MIT: the program in it is linked with Apache-2.0 code (MXL, nmos-cpp) and with NVIDIA's CUDA runtime and cuFFT, which are not open source and come under the NVIDIA CUDA EULA. In the image this file and the licence texts are in `/usr/share/doc/mxl-frame-rate-converter/`; a text is named there relative to that directory.

| Name | Version | Licence | Source | Use | Text |
| --- | --- | --- | --- | --- | --- |
| MXL | 218ddaa0a08c12ffe75fc475ae65aa3d9eef16d7 | Apache-2.0 | https://github.com/dmf-mxl/mxl | shared library | `licenses/MXL.txt` |
| fmt | 12.2.1 | MIT | https://github.com/fmtlib/fmt | in libmxl | `licenses/fmt.txt` |
| spdlog | 1.17.0#1 | MIT | https://github.com/gabime/spdlog | in libmxl | `licenses/spdlog.txt` |
| stduuid | 1.2.3 | MIT | https://github.com/mariusbancila/stduuid | in libmxl | `licenses/stduuid.txt` |
| ms-gsl | 4.2.2 | MIT | https://github.com/microsoft/GSL | in libmxl | `licenses/ms-gsl.txt` |
| libuuid | 1.0.3#17 | BSD-3-Clause | https://sourceforge.net/projects/libuuid/ | in libmxl | `licenses/libuuid.txt` |
| picojson | 1.3.0 | BSD-2-Clause | https://github.com/kazuho/picojson | in the binary and in libmxl | `licenses/picojson.txt` |
| nmos-cpp | fe303849527394b03bdedc8f161f377fe458bb62 | Apache-2.0 | https://github.com/sony/nmos-cpp | in the binary, with the AMWA NMOS schemas (Apache-2.0) | `licenses/nmos-cpp.txt` |
| jwt-cpp | as in nmos-cpp | MIT | https://github.com/Thalhammer/jwt-cpp | in the binary | `licenses/jwt-cpp.txt` |
| nlohmann-json | 3.11.3 | MIT | https://github.com/nlohmann/json, https://github.com/pboettch/json-schema-validator | in the binary, with its schema validator | `licenses/nlohmann-json.txt` |
| websocketpp | 0.8.2-4 | BSD-3-Clause | https://github.com/zaphoyd/websocketpp | in the binary (headers) | `licenses/websocketpp.txt` |
| boost | 1.83.0-2.1ubuntu3.3 | BSL-1.0 | https://www.boost.org | in the binary (headers); its libraries are Ubuntu packages | `licenses/boost.txt` |
| vue | 3.5.47 | MIT | https://github.com/vuejs/core | in the web UI | `licenses/vue.txt` |
| cuda-runtime | 12.6.77-1 | NVIDIA CUDA EULA | https://developer.nvidia.com/cuda-toolkit | shared library, from the base image | `licenses/cuda-runtime.txt` |
| cufft | 11.3.0.4-1 | NVIDIA CUDA EULA | https://developer.nvidia.com/cufft | shared library | `licenses/cufft.txt` |

The base image is `nvidia/cuda` on Ubuntu 24.04; it also has NVIDIA's `cuda-compat` libraries (NVIDIA licence). The rest are packages of Ubuntu, among them cpprestsdk (MIT), OpenSSL (Apache-2.0) and the Avahi client libraries (LGPL-2.1-or-later), which the program is linked with, and the usual programs of a Ubuntu base system, some of them under the GPL. The names and versions of all packages are in `ubuntu-packages.txt` next to this file in the image, their licence texts in `/usr/share/doc/<package>/copyright`, the sources of Ubuntu's at https://launchpad.net/ubuntu.
