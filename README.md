<div align="center">

# Kairos

**Phase-aware GPU clock control for local LLM inference on NVIDIA GPUs.**

[![CI](https://github.com/KireinaR/kairos/actions/workflows/ci.yml/badge.svg)](https://github.com/KireinaR/kairos/actions/workflows/ci.yml)
![C++17](https://img.shields.io/badge/C%2B%2B-17-00599C?logo=cplusplus&logoColor=white)
![NVIDIA NVML](https://img.shields.io/badge/NVIDIA-NVML-76B900?logo=nvidia&logoColor=white)
![CMake](https://img.shields.io/badge/CMake-3.24%2B-064F8C?logo=cmake&logoColor=white)
![Platforms](https://img.shields.io/badge/platform-Windows%20%7C%20Linux-555555)
![Status](https://img.shields.io/badge/status-early%20development-B8A6FF)

[Overview](#overview) · [Features](#current-features) · [Build](#build) · [Use](#use) · [Safety](#safety) · [Limits](#supported-configurations-and-limits)

</div>

> [!NOTE]
> **Early development.** Kairos reads the GPU state, and locks and resets the
> SM clock safely. Kairos is not connected to an inference engine yet, and it
> does not measure energy yet.

```
  +---------------------------------------------------------------------------+
  | kairos 0.1.0                                                        GPU 0 |
  +===========================================================================+
  | Name      NVIDIA GeForce RTX 3050 Laptop GPU | Bus ID    00000000:01:00.0 |
  |----------------------------------------------+----------------------------|
  | SM clock  210 MHz                            | Lockable  405 - 2100 MHz   |
  | Power     4.9 W                              | Steps     114 clocks       |
  +---------------------------------------------------------------------------+
```

## Overview

LLM inference has two phases with different hardware limits:

| Phase   | Work                                         | Limit          |
|---------|----------------------------------------------|----------------|
| Prefill | The model reads the prompt.                  | Compute        |
| Decode  | The model writes the reply, one token at a time. | Memory bandwidth |

During decode, the GPU waits for memory most of the time. A high SM clock does
not make decode much faster, but it uses more power. Decode is usually most of
the inference time.

The Kairos clock controller sets the SM clock for each phase:

| Phase   | SM clock               |
|---------|------------------------|
| Prefill | Driver default         |
| Decode  | Locked to a lower clock |
| Idle    | Driver default         |

The objective is less energy for each token, with a small effect on speed.
This is not measured. Energy is power multiplied by time: if decode becomes
too slow, the total energy can increase.

## Current features

**GPU control**

- Reads the GPU name, the power, the current SM clock, the SM clock limits and
  the list of supported clocks through NVML.
- Locks the SM clock and resets it to the driver default. A requested clock
  goes to the nearest supported clock.
- After a lock, reads the real clock until it settles, and shows the time.
  A warning shows only for a real limit (power or temperature).

**Clock controller**

- Finds the phase from the batch size, locks the decode clock and limits how
  often it switches.
- Calculates the decode clock from the limits of the GPU. It does not use
  fixed clock values.

**Safety**

- Resets the clock on normal exit, on Ctrl+C and when the console window
  closes. After a crash, resets at the next start.
- One controller for each GPU: a second Kairos process does not change the
  clock.
- On Linux, keeps its lock and state files in a folder that only root can
  write, and does not follow links.

**Tools**

- Commands: `status`, `lock`, `reset`, with clear errors and exit codes.
- A log file with UTC timestamps for every action. `-v` shows it on the
  console.
- Unit tests that do not need a GPU. CI builds and runs them on Linux and
  Windows.

## Requirements

- An NVIDIA GPU and driver.
- The CUDA Toolkit (for NVML).
- CMake 3.24 or later.
- A C++17 compiler. On Windows, use MSVC.
- Administrator rights to lock the clock.

## Build

Run these commands from the root folder of the repository.

On Windows:

```
cmake -S . -B build -G "Visual Studio 18 2026"
cmake --build build --config Release
```

On Linux:

```
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

To build only the core and the tests on a computer without the CUDA Toolkit,
add `-DKAIROS_WITH_NVML=OFF` to the first command.

Kairos builds its CUDA code for the GPU in the computer. To build for other
GPUs, add for example `-DCMAKE_CUDA_ARCHITECTURES="75;86;89"`.

### If CMake reports "CUDA compiler not found" on Windows

The Visual Studio generator needs the CUDA files for Visual Studio. The CUDA
installer adds them only to the Visual Studio versions that it knows. If your
Visual Studio is newer than your CUDA Toolkit, do one of these:

- Copy the files. Run this in PowerShell as an administrator:

  ```powershell
  $vc = Get-ChildItem "C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\MSBuild\Microsoft\VC" -Directory | Select-Object -Last 1
  Copy-Item "$env:CUDA_PATH\extras\visual_studio_integration\MSBuildExtensions\*" "$($vc.FullName)\BuildCustomizations\"
  ```

  Change `18\BuildTools` if your Visual Studio is in a different folder (for
  example `18\Community`).

- Or use Ninja from a Developer PowerShell for Visual Studio. Ninja does not
  need these files. The program is then at `build\kairos.exe`.

  ```
  cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
  cmake --build build
  ```

If `nvcc` reports "unsupported Microsoft Visual Studio version", add
`-DCMAKE_CUDA_FLAGS="-allow-unsupported-compiler"` to the configure command.

## Test

```
ctest --test-dir build -C Release --output-on-failure
```

The tests use a simulated GPU. They do not need a GPU or the CUDA Toolkit.

## Use

| Command                        | Function |
|--------------------------------|----------|
| `kairos` or `kairos status`    | Show the GPU, the SM clock limits, the power and the owner of the GPU. Does not change the clock. |
| `kairos lock <MHz> [seconds]`  | Lock the SM clock for a number of seconds (default 5). Needs administrator rights. |
| `kairos reset`                 | Reset the SM clock to the driver default. Needs administrator rights. |
| `kairos help`                  | Show the commands. |
| `kairos version`               | Show the version. |

On Windows, the program is at `build\Release\kairos.exe`.

Add `-v` or `--verbose` to any command to show the log on the console.

Kairos checks the values before it changes the GPU. The clock must be in the
range that the GPU reports. The number of seconds must be more than 0.

During `kairos lock`, press Ctrl+C to stop early. Kairos then resets the clock.

| Exit code | Meaning |
|-----------|---------|
| 0         | Success |
| 1         | Error (Kairos shows the cause) |
| 2         | Another Kairos process controls the GPU |
| 64        | The command line is not correct |

## Logs

Kairos writes every action to a log file: GPU calls, clock locks and resets,
owner lock, state file and errors. Each line has a UTC timestamp, a level
(`ERROR`, `WARN`, `INFO`, `DEBUG`) and the part of Kairos that wrote it:

```
2026-12-19T11:38:01.589Z INFO  lock     asked 901 MHz, nearest supported 900 MHz
2026-12-19T11:38:01.589Z DEBUG owner    acquired Global\kairos-gpu-00000000_01_00_0
```

| Platform | Log file |
|----------|----------|
| Windows  | `%ProgramData%\kairos\kairos.log` |
| Linux    | `/var/log/kairos.log` as root, else `~/.local/state/kairos/kairos.log` |

When the file is larger than 1 MiB at start, Kairos moves it to `kairos.log.1`
and starts a new file. If Kairos cannot open the file, it continues without it.

## Safety

Kairos changes a setting that applies to the full GPU. While the clock is
locked, all programs on that GPU run at that clock.

| Event                               | Clock reset |
|-------------------------------------|-------------|
| Normal exit                         | Yes         |
| Error that Kairos reports           | Yes         |
| Ctrl+C                              | Yes         |
| Console window closes               | Yes         |
| Task Manager "End task", `kill -9`  | At the next start of Kairos |
| Crash of Kairos                     | At the next start of Kairos |
| Reboot                              | Expected (not tested) |

When Kairos locks the clock, it writes a state file. If Kairos stops without a
reset, the state file stays. The next time Kairos takes control of the GPU, it
finds the state file and resets the clock. Until then, the clock stays locked.

Only one Kairos process can control a GPU. A second process stops with a
message and does not change the clock.

`kairos status` shows a state file that a stopped Kairos left. To reset the
clock manually, run one of these commands as an administrator:

```
kairos reset
nvidia-smi -rgc
```

`kairos reset` does not change the clock while another Kairos process controls
the GPU.

## Supported configurations and limits

- Tested on one GPU: NVIDIA GeForce RTX 3050 Laptop GPU, on Windows 11.
- On Linux, CI builds and tests the core. The NVIDIA backend is not tested on
  Linux.
- Kairos controls one GPU. It does not support AMD or Intel GPUs.
- Kairos measures the GPU only. If decode takes longer, the CPU and the rest
  of the system can use more energy.
- The clock changes speed and power only. It does not change the output of the
  model.
- Kairos cannot detect a clock lock that another program set (for example
  `nvidia-smi -lgc`). NVML does not report the locked range. `kairos lock`
  replaces such a lock, and Kairos resets the clock to the driver default when
  it stops.

## Project layout

```
include/kairos/    Public headers, in the same folders as src/
src/
  device/          GPU interface and the NVML backend
  dvfs/            Clock control: phase logic, supported clocks
  profiler/        Measurement: power sensor analysis
  platform/        Operating system: owner lock, state file, shutdown
  common/          Logging and console output
  tools/           The kairos program
tests/             Unit tests and the simulated GPU
```
