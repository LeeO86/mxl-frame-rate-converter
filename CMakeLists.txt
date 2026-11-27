cmake_minimum_required(VERSION 3.24)
project(mxl-frame-rate-converter VERSION 0.0.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

option(FRC_BUILD_TESTS "Build the tests" ON)
option(FRC_WITH_CUDA "Build the CUDA engine" ON)

set(FRC_MXL_REVISION "unknown" CACHE STRING "MXL revision the app is built against (the image label)")
# -Wno-maybe-uninitialized: a GCC 13 false positive inside picojson when it is inlined.
set(FRC_WARNINGS -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-maybe-uninitialized)

find_package(Threads REQUIRED)
configure_file(src/version.hpp.in ${CMAKE_CURRENT_BINARY_DIR}/generated/version.hpp @ONLY)

# frc-core: timing, v210, config, state, REST and metrics. No CUDA, no libmxl, no nmos-cpp, so the
# unit tests run anywhere.
add_library(frc-core STATIC
    src/engine/timing.cpp
    src/engine/v210.cpp
    src/config/config.cpp
    src/config/store.cpp
    src/app/state.cpp
    src/domain/scan.cpp
    src/nmos/ids.cpp
    src/ops/api.cpp
    src/ops/httpserver.cpp
    src/ops/metrics.cpp
    src/util/logging.cpp
    src/util/sha1.cpp
    src/util/uuid.cpp
)
target_include_directories(frc-core PUBLIC src ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_include_directories(frc-core SYSTEM PUBLIC third_party)
target_link_libraries(frc-core PUBLIC Threads::Threads)
target_compile_options(frc-core PRIVATE ${FRC_WARNINGS})

if(FRC_WITH_CUDA)
    enable_language(CUDA)
    find_package(CUDAToolkit REQUIRED)
    set(CMAKE_CUDA_STANDARD 17)
    set(CMAKE_CUDA_STANDARD_REQUIRED ON)
    # Turing to Ada, plus PTX for newer GPUs (SPECIFICATION §3).
    if(NOT DEFINED CMAKE_CUDA_ARCHITECTURES OR CMAKE_CUDA_ARCHITECTURES STREQUAL "52")
        set(CMAKE_CUDA_ARCHITECTURES 75-real 86-real 89-real 89-virtual)
    endif()
    add_library(frc-engine STATIC src/engine/engine.cu)
    target_link_libraries(frc-engine PUBLIC frc-core CUDA::cudart CUDA::cufft)
    target_compile_options(frc-engine PRIVATE $<$<COMPILE_LANGUAGE:CUDA>:--use_fast_math>)

    add_executable(mxl-frc-eval tools/eval.cpp)
    target_include_directories(mxl-frc-eval PRIVATE tools)
    target_link_libraries(mxl-frc-eval PRIVATE frc-engine)
    target_compile_options(mxl-frc-eval PRIVATE ${FRC_WARNINGS})

    # The MXL function itself (§2): needs libmxl.
    find_package(mxl CONFIG QUIET)
    if(mxl_FOUND)
        add_executable(mxl-frame-rate-converter src/main.cpp src/mxlio/pipeline.cpp)
        target_link_libraries(mxl-frame-rate-converter PRIVATE frc-engine mxl::mxl)
        target_compile_options(mxl-frame-rate-converter PRIVATE ${FRC_WARNINGS})
        # Lab helper: a 1080p59.94 feed and an output grabber (tests/tools/labtool.cpp).
        add_executable(mxl-frc-labtool tests/tools/labtool.cpp)
        target_include_directories(mxl-frc-labtool PRIVATE tools)
        target_link_libraries(mxl-frc-labtool PRIVATE frc-core mxl::mxl)
    else()
        message(STATUS "libmxl not found: building the engine, the eval tool and the tests only")
    endif()
endif()

if(FRC_BUILD_TESTS)
    enable_testing()
    add_executable(unit-tests tests/unit/main.cpp tests/unit/test_timing.cpp tests/unit/test_v210.cpp tests/unit/test_config.cpp
        tests/unit/test_api.cpp)
    target_include_directories(unit-tests PRIVATE third_party)
    target_link_libraries(unit-tests PRIVATE frc-core)
    add_test(NAME unit-tests COMMAND unit-tests)
    if(FRC_WITH_CUDA)
        add_executable(gpu-tests tests/gpu/test_gpu.cpp)
        target_include_directories(gpu-tests PRIVATE tools)
        target_link_libraries(gpu-tests PRIVATE frc-engine)
        add_test(NAME gpu-tests COMMAND gpu-tests)
        set_tests_properties(gpu-tests PROPERTIES SKIP_RETURN_CODE 77)
    endif()
endif()
