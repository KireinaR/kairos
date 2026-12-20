cmake_minimum_required(VERSION 3.24)
project(kairos VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(KAIROS_WITH_NVML "Build the NVIDIA backend and the kairos program (needs the CUDA Toolkit)" ON)
option(KAIROS_BUILD_TESTS "Build the unit tests (no GPU needed)" ON)

# Core: pure logic, no GPU dependency
add_library(kairos_core
    src/common/console.cpp
    src/common/error.cpp
    src/common/log.cpp
    src/dvfs/calibration.cpp
    src/dvfs/clock_controller.cpp
    src/platform/owner_lock.cpp
    src/platform/shutdown.cpp
    src/platform/state_file.cpp
    src/profiler/energy_meter.cpp
    src/profiler/sensor.cpp
    src/profiler/sweep.cpp
)
target_include_directories(kairos_core PUBLIC include)

# The command line of the kairos program: pure logic, also used by the tests
add_library(kairos_cli src/tools/cli.cpp)
target_include_directories(kairos_cli PUBLIC src/tools)
target_link_libraries(kairos_cli PUBLIC kairos_core)

# NVIDIA backend and the kairos program
if(KAIROS_WITH_NVML)
    find_package(CUDAToolkit REQUIRED)

    # Build the CUDA code for the GPU in this computer, unless the user sets
    # -DCMAKE_CUDA_ARCHITECTURES=... (for example to build for other GPUs).
    if(NOT DEFINED CMAKE_CUDA_ARCHITECTURES)
        set(CMAKE_CUDA_ARCHITECTURES native)
    endif()
    # Check first, so a missing CUDA setup gives a clear message and not
    # CMake's general "No CUDA toolset found".
    include(CheckLanguage)
    check_language(CUDA)
    if(NOT CMAKE_CUDA_COMPILER)
        message(FATAL_ERROR
            "CUDA compiler not found for the generator \"${CMAKE_GENERATOR}\".\n"
            "Visual Studio generator: copy the CUDA files from\n"
            "  <CUDA>/extras/visual_studio_integration/MSBuildExtensions\n"
            "to <Visual Studio>/MSBuild/Microsoft/VC/<version>/BuildCustomizations\n"
            "or use the Ninja generator (-G Ninja) from a Developer PowerShell.\n"
            "To build without CUDA: -DKAIROS_WITH_NVML=OFF")
    endif()
    enable_language(CUDA)

    # GPU load kernels for the benchmarks
    add_library(kairos_load src/profiler/load.cu)
    target_include_directories(kairos_load PUBLIC include)

    add_library(kairos_gpu_nvml src/device/nvml_gpu.cpp)
    target_include_directories(kairos_gpu_nvml PUBLIC include)
    target_link_libraries(kairos_gpu_nvml PUBLIC CUDA::nvml kairos_core)

    add_executable(kairos
        src/tools/main.cpp
        src/tools/output.cpp
        src/tools/commands.cpp
        src/tools/cmd_status.cpp
        src/tools/cmd_lock.cpp
        src/tools/cmd_bench.cpp
        src/tools/cmd_sweep.cpp
    )
    target_link_libraries(kairos PRIVATE kairos_cli kairos_core kairos_gpu_nvml kairos_load)
    target_compile_definitions(kairos PRIVATE KAIROS_VERSION="${PROJECT_VERSION}")
endif()

# Unit tests
if(KAIROS_BUILD_TESTS)
    include(FetchContent)
    FetchContent_Declare(
        doctest
        GIT_REPOSITORY https://github.com/doctest/doctest.git
        GIT_TAG v2.5.3
    )
    FetchContent_MakeAvailable(doctest)

    enable_testing()
    add_executable(kairos_tests tests/test_clock_controller.cpp tests/test_state_file.cpp tests/test_sensor.cpp tests/test_errors.cpp tests/test_energy_meter.cpp tests/test_cli.cpp tests/test_sweep.cpp tests/test_calibration.cpp)
    target_include_directories(kairos_tests PRIVATE tests)
    target_compile_definitions(kairos_tests PRIVATE KAIROS_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
    target_link_libraries(kairos_tests PRIVATE kairos_cli kairos_core doctest::doctest)
    add_test(NAME kairos_tests COMMAND kairos_tests)
endif()
