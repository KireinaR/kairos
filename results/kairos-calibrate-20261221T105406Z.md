# Result: per-model calibration, Qwen2.5 1.5B (20261221T105406Z)

Data file: `kairos-calibrate-20261221T105406Z.json`. Status: **valid**, with
high noise (see Observations).

## Setup

- GPU: NVIDIA GeForce RTX 3050 Laptop GPU, driver 621.47.
- Kairos: 0.1.2 with per-model calibration (before release 0.2.0).
- llama.cpp: b13551. Model: Qwen2.5 1.5B Instruct, Q4_K_M.
- Command: `kairos calibrate -- llama-bench -m <model> -ngl 99 -p 0 -n 256 -r 3`.
- The GPU was quiet at the start (at most 3 % busy).

## Results (mean of 3 runs)

| SM clock | Decode t/s | Speed | Energy (J) | Energy | Spread |
|---|---|---|---|---|---|
| default | 145.2 | 0% | 454.6 | 0% | 14.0% |
| 1927 MHz | 143.1 | -1.4% | 483.4 | +6.3% | 3.3% |
| 1747 MHz | 142.0 | -2.2% | 440.6 | -3.1% | 5.0% |
| **1575 MHz** | **138.3** | **-4.7%** | **375.4** | **-17.4%** | 5.1% |
| 1515 MHz | 138.8 | -4.4% | 390.3 | -14.1% | 8.4% |
| 1462 MHz | 137.1 | -5.6% | 367.9 | -19.1% | 16.6% |
| 1402 MHz | 132.2 | -8.9% | 342.2 | -24.7% | 11.5% |
| 1222 MHz | 124.2 | -14.5% | 325.5 | -28.4% | 16.5% |
| 1050 MHz | 113.3 | -22.0% | 302.5 | -33.4% | 22.3% |

Kairos selected 1575 MHz. It saved the clock in the file for this model:
`calibration-<GPU UUID>-qwen2_1_5B_Q4_K___Medium.txt`.

## Observations

1. Kairos selected the same clock as in `kairos-calibrate-20261221T044202Z` (1575 MHz).
2. The noise is high. The 3 default runs used 426.5, 447.2 and 490.0 J (14% spread). In the earlier runs, the spread was 1-7%.
3. The first pass is slower at most clocks than the third pass. The GPU temperature probably changed during the test.
4. Because of the noise, 1515 MHz shows less saving than 1575 MHz. This is not a real effect.
5. The slowdown at 1575 MHz is -4.7%. In the earlier run it was -3.5%. Both are in the limit (5%).

## Limits

- Calibrate this model again after the GPU is cool, to get a result with less noise.
