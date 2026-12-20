# Kairos for llama.cpp

This patch adds Kairos to llama.cpp. Before each batch, llama.cpp calls
`kairos_on_batch()`. Kairos keeps the driver default SM clock for prefill
(many tokens) and locks the calibrated decode clock for decode (few tokens).

All llama.cpp tools that use the library get Kairos: `llama-cli`,
`llama-server`, `llama-bench` and others.

| Item | Value |
|------|-------|
| Patch | `kairos-b13551.patch` |
| llama.cpp version | `b13551` (commit `9a618ae3ffc12abc4a205b6413cd7935d1c617c1`) |
| Changed files | `src/llama-context.cpp`, `src/CMakeLists.txt` (64 added lines) |

The patch is for this llama.cpp version only. With a different version, the
patch can fail to apply.

## Requirements

- Kairos is built: `kairos_api.dll` (Windows) or `libkairos_api.so` (Linux)
  is in the Kairos `build` folder.
- A calibration for this GPU and driver: run `kairos bench sweep memory` as
  an administrator. Without a calibration, Kairos does not change the clock.

## Apply the patch

```
cd <llama.cpp>
git checkout b13551
git apply <kairos>/integrations/llama.cpp/kairos-b13551.patch
```

## Build llama.cpp with Kairos

On Windows (from the llama.cpp folder):

```
cmake -S . -B build -G "Visual Studio 18 2026" -DGGML_CUDA=ON -DCMAKE_CUDA_ARCHITECTURES=native -DLLAMA_KAIROS=ON -DKAIROS_DIR=C:/Users/<you>/Documents/kairos -DLLAMA_BUILD_TESTS=OFF
cmake --build build --config Release --target llama-bench llama-cli
copy <kairos>\build\Release\kairos_api.dll build\bin\Release\
```

`CMAKE_CUDA_ARCHITECTURES=native` builds the CUDA code only for the GPU in
this computer. This makes the build faster and smaller.

`kairos_api.dll` must be in the same folder as the llama.cpp programs, or in
a folder in `PATH`.

## Use

Kairos is active only when the environment variable `KAIROS` is `1`. Thus,
the same build can run with and without Kairos.

PowerShell, as an administrator:

```
$env:KAIROS = "1"
.\build\bin\Release\llama-bench.exe -m <model.gguf> -ngl 99
```

At the start, llama.cpp shows:

```
kairos: on, decode clock 1125 MHz
```

Without Kairos:

```
Remove-Item Env:KAIROS
.\build\bin\Release\llama-bench.exe -m <model.gguf> -ngl 99
```

| Variable | Function |
|----------|----------|
| `KAIROS=1` | Turn on Kairos |
| `KAIROS_GPU=<n>` | The GPU that Kairos controls (default 0) |
| `KAIROS_VERBOSE=1` | Show the Kairos log on stderr |

## Limits

- Kairos controls one GPU. With more than one GPU, set `KAIROS_GPU`.
- Kairos resets the clock at a normal exit. If llama.cpp stops without a
  normal exit, the next Kairos start, or `kairos reset`, resets the clock.
- After a request, the decode clock can stay locked until the next prefill.
  This has no effect on the speed, because the GPU has no work at that time.
