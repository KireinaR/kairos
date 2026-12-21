cmake_minimum_required(VERSION 3.24)
project(kairos VERSION 0.1.2 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# All libraries can go into a shared library (the C API below).
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(KAIROS_WITH_NVML "Build the NVIDIA backend and the kairos program (needs the CUDA Toolkit)" ON)
option(KAIROS_BUILD_TESTS "Build the unit tests (no GPU needed)" ON)

# Core: pure logic, no GPU dependency
add_library(kairos_core
    src/common/console.cpp
    src/common/error.cpp
    src/common/log.cpp
    src/dvfs/calibration.cpp
    src/dvfs/decode_calibration.cpp
    src/dvfs/clock_controller.cpp
    src/platform/owner_lock.cpp
    src/platform/process.cpp
    src/platform/shutdown.cpp
    src/platform/state_file.cpp
    src/profiler/energy_meter.cpp
    src/profiler/llama_bench.cpp
    src/profiler/quiet.cpp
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

    # The C API for inference engines (include/kairos/kairos.h). A shared
    # library, so an engine links only one file: kairos_api.dll / libkairos_api.so.
    add_library(kairos_api SHARED src/api/kairos.cpp)
    target_include_directories(kairos_api PUBLIC include)
    target_link_libraries(kairos_api PRIVATE kairos_core kairos_gpu_nvml)
    target_compile_definitions(kairos_api
        PRIVATE KAIROS_BUILD_SHARED KAIROS_VERSION="${PROJECT_VERSION}"
        INTERFACE KAIROS_USE_SHARED)
    set_target_properties(kairos_api PROPERTIES
        C_VISIBILITY_PRESET hidden
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON)

    # Example: the C API from plain C. It links only kairos_api.
    add_executable(kairos_api_demo examples/api_demo.c)
    target_link_libraries(kairos_api_demo PRIVATE kairos_api)

    add_executable(kairos
        src/tools/main.cpp
        src/tools/output.cpp
        src/tools/commands.cpp
        src/tools/cmd_status.cpp
        src/tools/cmd_lock.cpp
        src/tools/cmd_bench.cpp
        src/tools/cmd_sweep.cpp
        src/tools/cmd_calibrate.cpp
    )
    if(WIN32)
        target_sources(kairos PRIVATE packaging/windows/kairos.rc)  # the program icon
    endif()
    target_link_libraries(kairos PRIVATE kairos_cli kairos_core kairos_gpu_nvml kairos_load)
    target_compile_definitions(kairos PRIVATE KAIROS_VERSION="${PROJECT_VERSION}")
endif()

# ---------------------------------------------------------------------------
# Install and package
#
#   cmake --install build --config Release --prefix <folder>
#   cpack --config build/CPackConfig.cmake -C Release      (a portable .zip)
#
# A package for other computers needs CUDA code for other GPUs:
#   -DCMAKE_CUDA_ARCHITECTURES="75-real;80-real;86-real;89-real;90-real;120"
# (Turing to Blackwell; 120 also adds PTX for newer GPUs).
if(KAIROS_WITH_NVML)
    include(GNUInstallDirs)
    install(TARGETS kairos kairos_api
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
    install(FILES include/kairos/kairos.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/kairos)
    install(FILES README.md LICENSE DESTINATION .)
    install(DIRECTORY integrations/ DESTINATION integrations)
    if(WIN32)
        install(FILES packaging/windows/install.cmd packaging/windows/install.ps1
                      packaging/windows/uninstall.ps1
                DESTINATION .)
        # The Visual C++ runtime DLLs, so the package runs without the
        # Visual C++ Redistributable.
        set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION ${CMAKE_INSTALL_BINDIR})
        include(InstallRequiredSystemLibraries)
    endif()
    # nvml.dll / libnvidia-ml.so is not in the package: the NVIDIA driver has it.

    set(CPACK_PACKAGE_NAME "kairos")
    set(CPACK_PACKAGE_VENDOR "Ujaan Mukherjee")
    set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Phase-aware GPU clock control for local LLM inference")
    set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
    set(CPACK_RESOURCE_FILE_LICENSE ${CMAKE_SOURCE_DIR}/LICENSE)
    if(WIN32)
        set(CPACK_SYSTEM_NAME "windows-x64")
    endif()
    set(CPACK_GENERATOR "ZIP")
    include(CPack)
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
    add_executable(kairos_tests tests/test_clock_controller.cpp tests/test_state_file.cpp tests/test_sensor.cpp tests/test_errors.cpp tests/test_energy_meter.cpp tests/test_cli.cpp tests/test_sweep.cpp tests/test_calibration.cpp tests/test_process.cpp tests/test_decode_calibration.cpp tests/test_llama_bench.cpp tests/test_quiet.cpp)
    target_include_directories(kairos_tests PRIVATE tests)
    target_compile_definitions(kairos_tests PRIVATE KAIROS_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
    target_link_libraries(kairos_tests PRIVATE kairos_cli kairos_core doctest::doctest)
    add_test(NAME kairos_tests COMMAND kairos_tests)
endif()
