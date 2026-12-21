<div align="center">

# Kairos

**Phase-aware GPU clock control for local LLM inference on NVIDIA GPUs.**

[![CI](https://github.com/KireinaR/kairos/actions/workflows/ci.yml/badge.svg)](https://github.com/KireinaR/kairos/actions/workflows/ci.yml)
![C++17](https://img.shields.io/badge/C%2B%2B-17-00599C?logo=cplusplus&logoColor=white)
![NVIDIA NVML](https://img.shields.io/badge/NVIDIA-NVML-76B900?logo=nvidia&logoColor=white)
![CMake](https://img.shields.io/badge/CMake-3.24%2B-064F8C?logo=cmake&logoColor=white)
![Platforms](https://img.shields.io/badge/platform-Windows%20%7C%20Linux-555555)
![Status](https://img.shields.io/badge/status-early%20development-B8A6FF)

[Overview](#overview) · [Features](#current-features) · [Build](#build) · [Use](#use) · [Errors](#errors) · [Safety](#safety) · [Limits](#supported-configurations-and-limits)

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
- Uses a decode clock that `kairos bench sweep` measured on this GPU and
  driver. Without this calibration, Kairos does not lower the clock: it does
  not guess a value.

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
| `kairos bench sensor [secs]`   | Measure how often each power source of the GPU gives a new value. |
| `kairos bench energy [secs] [compute\|memory]` | Measure the energy of a GPU load with every energy source. |
| `kairos bench sweep [compute\|memory\|both] [secs]` | Measure the energy and time per launch at a range of locked clocks. Saves a JSON file, and saves the decode clock for this GPU. Needs administrator rights. |
| `kairos calibrate [--max-slowdown %] [--force] -- <llama-bench command>` | Choose the decode clock from real llama.cpp runs and save it. |
| `kairos bench run -- <program> [arguments]` | Measure the GPU energy and time of another program, from its start to its end. |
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

### Decode clock (calibration)

`kairos calibrate` selects the decode clock from real llama.cpp runs. Run it
once as administrator, with no other program on the GPU:

```powershell
kairos calibrate -- llama-bench -m model.gguf -ngl 99 -p 0 -n 256 -r 3
```

Kairos runs the command at the driver default and at a spread of locked
clocks, 3 times each, then at more clocks near the limit. It selects the clock
with the lowest energy that is at most 5 % slower in decode (`--max-slowdown`
changes the limit), if the saving is larger than the spread between runs.
Kairos saves the clock for this GPU and driver, and the runs in a
`kairos-calibrate-<time>.json` file in the current folder:

| Platform | Calibration file |
|----------|------------------|
| Windows  | `%ProgramData%\kairos\calibration-<GPU UUID>.txt` |
| Linux    | `/var/lib/kairos/calibration-<GPU UUID>.txt` |

Kairos stops if the GPU is busy with other work (a video, a game, a video
call): such work changes the results. Add `--force` to continue.

Do not use `kairos bench sweep` to select the decode clock. Its synthetic
memory kernel is less sensitive to the clock than real decode.

`kairos status` shows the decode clock. After a driver update, run the calibration
again: Kairos does not use a calibration from a different driver.

## Errors

Every error and warning has a fixed code. A code does not change its meaning,
so you can search for it.

```
error[KRS-204]: cannot lock the SM clock to 900 MHz
    cause: NVML_ERROR_NO_PERMISSION in nvmlDeviceSetGpuLockedClocks (Insufficient Permissions)
      fix: run the terminal as administrator
```

| Code | Meaning |
|------|---------|
| **Command line** | |
| KRS-101 | Unknown command |
| KRS-102 | Wrong number of arguments for a command |
| KRS-103 | A value is not a whole number |
| KRS-104 | A value is out of range |
| KRS-105 | The clock is outside the lockable range of this GPU |
| **Device (NVML)** | |
| KRS-201 | NVML could not start (no driver, or the driver is not running) |
| KRS-202 | No GPU at this index |
| KRS-203 | Cannot read GPU information (name, clocks, power, energy) |
| KRS-204 | Cannot lock the SM clock |
| KRS-205 | Cannot reset the SM clock |
| KRS-206 | Warning: the SM clock is lower than locked (power or temperature limit) |
| **Platform** | |
| KRS-301 | Another Kairos process controls this GPU (exit code 2) |
| KRS-302 | Cannot create the owner lock |
| KRS-303 | Cannot create or write the state folder or file |
| KRS-304 | The state folder is not safe (a link, wrong owner, or writable by others) |
| KRS-305 | Warning: a stopped Kairos left the clock locked; Kairos reset it |
| **Profiler** | |
| KRS-401 | CUDA error in the GPU load |
| KRS-402 | Not enough free GPU memory for the GPU load |
| KRS-403 | This energy source is not available on this GPU |
| KRS-404 | The energy counter went backwards (the driver restarted) |
| KRS-405 | Warning: the GPU temperature did not become stable during the warm-up |
| KRS-406 | Cannot start the program to measure (`kairos bench run`) |
| KRS-407 | Cannot read the results in the output of llama-bench |
| KRS-408 | Warning: other work uses the GPU, so measurements can be wrong |
| KRS-409 | The GPU is too busy with other work to calibrate (`--force` to continue) |
| KRS-410 | The benchmark program stopped with an error |
| **Clock controller** | |
| KRS-501 | Warning: the clock controller could not lock the decode clock |
| KRS-502 | Warning: the clock controller could not reset the clock |
| **Internal** | |
| KRS-901 | A bug in Kairos. Please report it with the log file. |

## Logs

Kairos writes every action to a log file in
[logfmt](https://brandur.org/logfmt) format: GPU calls, clock locks and resets,
owner lock, state file, measurements and errors. Each line has a UTC
timestamp, a level (`error`, `warn`, `info`, `debug`), the part of Kairos that
wrote it, a message and fields:

```
ts=2026-12-20T13:25:01.589Z level=info comp=lock msg="rounded to the nearest supported clock" asked_mhz=901 mhz=900
ts=2026-12-20T13:25:01.590Z level=debug comp=owner msg=acquired lock=Global\kairos-gpu-00000000_01_00_0
ts=2026-12-20T13:25:01.643Z level=error comp=main msg="cannot lock the SM clock to 900 MHz" code=KRS-204 cause="NVML_ERROR_NO_PERMISSION in nvmlDeviceSetGpuLockedClocks (Insufficient Permissions)"
```

People can read it, and scripts can filter it by any key, for example all
lines with `code=KRS-204`.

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
  profiler/        Measurement: GPU load kernels, power sensors, energy meter, sweep
  platform/        Operating system: owner lock, state file, shutdown
  common/          Error codes, logging and console colours
  tools/           The kairos program: command line, output, one file per command
tests/             Unit tests and the simulated GPU
results/           Measured results: a JSON data file and a report for each test
```
