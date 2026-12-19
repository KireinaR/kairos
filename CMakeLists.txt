cmake_minimum_required(VERSION 3.20)
project(kairos VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(KAIROS_WITH_NVML "Build the NVIDIA backend and the kairos program (needs the CUDA Toolkit)" ON)
option(KAIROS_BUILD_TESTS "Build the unit tests (no GPU needed)" ON)

# Core: pure logic, no GPU dependency
add_library(kairos_core
    src/common/console.cpp
    src/common/log.cpp
    src/dvfs/clock_controller.cpp
    src/platform/owner_lock.cpp
    src/platform/shutdown.cpp
    src/platform/state_file.cpp
    src/profiler/sensor.cpp
)
target_include_directories(kairos_core PUBLIC include)

# NVIDIA backend and the kairos program
if(KAIROS_WITH_NVML)
    find_package(CUDAToolkit REQUIRED)

    add_library(kairos_gpu_nvml src/device/nvml_gpu.cpp)
    target_include_directories(kairos_gpu_nvml PUBLIC include)
    target_link_libraries(kairos_gpu_nvml PUBLIC CUDA::nvml kairos_core)

    add_executable(kairos src/tools/main.cpp)
    target_link_libraries(kairos PRIVATE kairos_core kairos_gpu_nvml)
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
    add_executable(kairos_tests tests/test_clock_controller.cpp tests/test_state_file.cpp tests/test_sensor.cpp)
    target_include_directories(kairos_tests PRIVATE tests)
    target_link_libraries(kairos_tests PRIVATE kairos_core doctest::doctest)
    add_test(NAME kairos_tests COMMAND kairos_tests)
endif()
