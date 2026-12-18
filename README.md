# Kairos

[![CI](https://github.com/KireinaR/kairos/actions/workflows/ci.yml/badge.svg)](https://github.com/KireinaR/kairos/actions/workflows/ci.yml)

Phase-aware GPU clock control for local LLM inference on NVIDIA GPUs.

> **Status: early development.** Kairos reads the GPU state, and locks and
> resets the SM clock safely. Kairos is not connected to an inference engine,
> and it does not measure energy.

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

- Read the GPU name, the power, and the SM clock limits (maximum, and minimum
  at the highest memory clock) through NVML.
- Lock the SM clock and reset it to the driver default.
- Clock controller: finds the phase from the batch size, locks the decode
  clock, and limits how often it locks. It calculates the decode clock from
  the limits of the GPU. It does not use fixed clock values.
- Reset of the clock on normal exit, on Ctrl+C and when the console window
  closes. After a crash, reset at the next start.
- One controller for each GPU: a second Kairos process does not change the
  clock.
- Unit tests that do not need a GPU. CI builds and runs them on Linux and
  Windows.

## Requirements

- An NVIDIA GPU and driver.
- The CUDA Toolkit (for NVML).
- CMake 3.20 or later.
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

## Test

```
ctest --test-dir build -C Release --output-on-failure
```

The tests use a simulated GPU. They do not need a GPU or the CUDA Toolkit.

## Use

Show the GPU name, the SM clock limits and the power:

```
build\Release\kairos.exe
```

Lock the SM clock to a given frequency in MHz for a given number of seconds
(the default is 5 seconds). Run this command as an administrator:

```
build\Release\kairos.exe --lock <MHz> [seconds]
```

Press Ctrl+C to stop early. Kairos then resets the clock.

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

To reset the clock manually, run this command as an administrator:

```
nvidia-smi -rgc
```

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
  `nvidia-smi -lgc`). NVML does not report the locked range. `kairos --lock`
  replaces such a lock, and Kairos resets the clock to the driver default when
  it stops.

## Project layout

```
include/kairos/   Public headers
src/              Implementation and the kairos program
tests/            Unit tests and the simulated GPU
```
