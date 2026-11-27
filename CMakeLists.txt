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

set(FRC_WARNINGS -Wall -Wextra -Wno-unused-parameter)

# frc-core: timing and v210 on the CPU. No CUDA, no libmxl, no nmos-cpp.
add_library(frc-core STATIC
    src/engine/timing.cpp
    src/engine/v210.cpp
)
target_include_directories(frc-core PUBLIC src)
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
endif()

if(FRC_BUILD_TESTS)
    enable_testing()
    add_executable(unit-tests tests/unit/main.cpp tests/unit/test_timing.cpp tests/unit/test_v210.cpp)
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
