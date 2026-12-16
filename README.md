# Kairos

[![CI](https://github.com/KireinaR/kairos/actions/workflows/ci.yml/badge.svg)](https://github.com/KireinaR/kairos/actions/workflows/ci.yml)

Kairos controls the GPU clock during local LLM inference. It sets the clock
for each phase of inference. This decreases the energy that the GPU uses.

## How Kairos works

LLM inference has two phases:

- **Prefill.** The model reads the prompt. This phase is compute-bound. A high
  clock makes this phase faster.
- **Decode.** The model writes the reply, one token at a time. This phase is
  memory-bound. The GPU waits for memory most of the time. A high clock does
  not make this phase much faster, but it uses more power.

Decode uses most of the inference time. Kairos finds the phase and sets the
SM clock:

| Phase   | Clock   |
|---------|---------|
| Prefill | Default |
| Decode  | Locked low |
| Idle    | Default |

## Status

Version 0.1 is in development. Kairos can now:

- Read the GPU name.
- Read the GPU power.
- Read the SM clock limits of the GPU.
- Lock the SM clock and reset it.

Phase detection is not available yet.

## Requirements

- An NVIDIA GPU.
- The CUDA Toolkit.
- CMake 3.20 or later.
- A C++17 compiler. On Windows, use MSVC.
- Administrator rights. You must have these rights to lock the clock.

## Build

Run these commands from the root folder of the repository:

```
cmake -S . -B build
cmake --build build --config Release
```

To run the unit tests, run this command. The tests do not need a GPU:

```
ctest --test-dir build -C Release --output-on-failure
```

To build only the tests on a computer without the CUDA Toolkit, add
`-DKAIROS_WITH_NVML=OFF` to the first command.

## Use

To show the GPU name and power, run this command:

```
build\Release\kairos.exe
```

To lock the SM clock to 900 MHz for 5 seconds, run this command as an
administrator:

```
build\Release\kairos.exe --lock 900
```

After 5 seconds, Kairos resets the clock.

## Safety

Kairos resets the clock when it stops normally. If Kairos stops unexpectedly,
the clock can stay locked. To reset the clock manually, run this command as an
administrator:

```
nvidia-smi -rgc
```

## Limits

- Kairos measures the energy of the GPU only. If decode takes longer, the CPU,
  the screen and the rest of the system also use more energy.
- Kairos is tested on one GPU only: NVIDIA GeForce RTX 3050 Laptop GPU.
- Kairos controls one GPU. It does not support AMD or Intel GPUs.
