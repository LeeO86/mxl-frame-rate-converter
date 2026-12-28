cmake_minimum_required(VERSION 3.24)
project(mxl-frame-rate-converter VERSION 1.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

option(FRC_BUILD_TESTS "Build the tests" ON)
option(FRC_WITH_CUDA "Build the CUDA engine" ON)
option(FRC_WITH_NMOS "Link Sony nmos-cpp (the NMOS node, §5, §6.1)" OFF)
set(NMOS_CPP_DIR "" CACHE PATH "Path to sony/nmos-cpp Development/")

set(FRC_MXL_REVISION "unknown" CACHE STRING "MXL revision the app is built against (the image label)")
# -Wno-maybe-uninitialized: a GCC 13 false positive inside picojson when it is inlined.
set(FRC_WARNINGS -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-maybe-uninitialized)

find_package(Threads REQUIRED)
configure_file(src/version.hpp.in ${CMAKE_CURRENT_BINARY_DIR}/generated/version.hpp @ONLY)

# frc-core: timing, v210, config, state, REST and metrics. No CUDA, no libmxl, no nmos-cpp, so the
# unit tests run anywhere.
add_library(frc-core STATIC
    src/engine/timing.cpp
    src/engine/formats.cpp
    src/engine/v210.cpp
    src/config/config.cpp
    src/config/store.cpp
    src/app/state.cpp
    src/domain/scan.cpp
    src/nmos/ids.cpp
    src/ops/api.cpp
    src/ops/httpserver.cpp
    src/ops/metrics.cpp
    src/util/httpclient.cpp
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
        # The Vue web UI (web/) as one HTML file in a generated header (as mxl-talktome-bridge). The
        # image build makes web/dist/index.html in a Node stage; a local build runs npm when it is there.
        option(FRC_USE_PREBUILT_WEBUI "Embed web/dist/index.html instead of running npm" OFF)
        set(WEBUI_GENERATED ${CMAKE_CURRENT_BINARY_DIR}/generated/ops/webui_generated.hpp)
        find_program(NPM_EXECUTABLE npm)
        set(FRC_UI_SOURCE "")
        set(WEBUI_HTML "")
        if(FRC_USE_PREBUILT_WEBUI)
            set(WEBUI_HTML ${CMAKE_CURRENT_SOURCE_DIR}/web/dist/index.html)
            if(NOT EXISTS ${WEBUI_HTML})
                message(FATAL_ERROR "FRC_USE_PREBUILT_WEBUI=ON but ${WEBUI_HTML} is missing")
            endif()
        elseif(NPM_EXECUTABLE AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/web/package-lock.json)
            file(GLOB_RECURSE WEBUI_SOURCES CONFIGURE_DEPENDS web/src/* web/index.html web/package.json web/vite.config.js)
            set(WEBUI_HTML ${CMAKE_CURRENT_SOURCE_DIR}/web/dist/index.html)
            add_custom_command(
                OUTPUT ${WEBUI_HTML}
                COMMAND ${NPM_EXECUTABLE} ci --no-fund --no-audit
                COMMAND ${NPM_EXECUTABLE} run build
                WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/web
                DEPENDS ${WEBUI_SOURCES}
                COMMENT "Building the Vue web UI"
                VERBATIM)
        endif()
        if(WEBUI_HTML)
            add_custom_command(
                OUTPUT ${WEBUI_GENERATED}
                COMMAND ${CMAKE_COMMAND} -DINPUT=${WEBUI_HTML} -DOUTPUT=${WEBUI_GENERATED} -DVAR=indexHtml -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedFile.cmake
                DEPENDS ${WEBUI_HTML} cmake/EmbedFile.cmake
                COMMENT "Embedding the web UI")
            set(FRC_UI_SOURCE ${WEBUI_GENERATED})
        endif()

        add_executable(mxl-frame-rate-converter src/main.cpp src/mxlio/pipeline.cpp src/nmos/node.cpp ${FRC_UI_SOURCE})
        target_link_libraries(mxl-frame-rate-converter PRIVATE frc-engine mxl::mxl)
        if(FRC_UI_SOURCE)
            target_compile_definitions(mxl-frame-rate-converter PRIVATE FRC_HAS_UI=1)
        endif()
        target_compile_options(mxl-frame-rate-converter PRIVATE ${FRC_WARNINGS})
        if(FRC_WITH_NMOS)
            if(NOT NMOS_CPP_DIR)
                message(FATAL_ERROR "FRC_WITH_NMOS=ON needs -DNMOS_CPP_DIR")
            endif()
            # As mxl-scopes: nmos-cpp builds as C++17, without its examples, tests and Avahi.
            set(NMOS_CPP_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
            set(NMOS_CPP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
            set(NMOS_CPP_USE_SUPPLIED_JSON_SCHEMA_VALIDATOR ON CACHE BOOL "" FORCE)
            set(NMOS_CPP_USE_SUPPLIED_JWT_CPP ON CACHE BOOL "" FORCE)
            set(NMOS_CPP_USE_AVAHI OFF CACHE BOOL "" FORCE)
            set(CMAKE_CXX_STANDARD 17)
            add_subdirectory(${NMOS_CPP_DIR} ${CMAKE_BINARY_DIR}/nmos-cpp EXCLUDE_FROM_ALL)
            set(CMAKE_CXX_STANDARD 20)
            target_compile_definitions(mxl-frame-rate-converter PRIVATE FRC_WITH_NMOS=1)
            target_link_libraries(mxl-frame-rate-converter PRIVATE nmos-cpp::nmos-cpp)
            set_source_files_properties(src/nmos/node.cpp PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON COMPILE_OPTIONS "-w")
        endif()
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
        tests/unit/test_api.cpp tests/unit/test_http.cpp tests/unit/test_scan.cpp)
    target_include_directories(unit-tests PRIVATE third_party)
    target_link_libraries(unit-tests PRIVATE frc-core)
    add_test(NAME unit-tests COMMAND unit-tests)
    if(FRC_WITH_CUDA)
        add_executable(gpu-tests tests/gpu/test_gpu.cpp)
        target_include_directories(gpu-tests PRIVATE tools)
        target_link_libraries(gpu-tests PRIVATE frc-engine)
        add_test(NAME gpu-tests COMMAND gpu-tests)
        set_tests_properties(gpu-tests PROPERTIES SKIP_RETURN_CODE 77)
        if(mxl_FOUND)
            add_executable(mxl-tests tests/mxl/test_reopen.cpp src/mxlio/pipeline.cpp)
            target_link_libraries(mxl-tests PRIVATE frc-engine mxl::mxl)
            add_test(NAME mxl-tests COMMAND mxl-tests)
        endif()
    endif()
endif()
