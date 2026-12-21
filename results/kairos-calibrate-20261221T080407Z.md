# Result: kairos calibrate, Qwen2.5 3B (20261221T080407Z)

Data file: `kairos-calibrate-20261221T080407Z.json`. Status: **valid**.

## Setup

- GPU: NVIDIA GeForce RTX 3050 Laptop GPU, driver 621.47.
- llama.cpp: b13551 (9a618ae3f). Model: Qwen2.5 3B Instruct, Q4_K_M.
- Kairos: the installed version 0.1.0 (setup from `packaging/windows/kairos.iss`).
- Command: `kairos calibrate -- llama-bench -m <model> -ngl 99 -p 0 -n 256 -r 3`.
- The GPU was quiet at the start (at most 4 % busy). All other programs are closed.

## Results (mean of 3 runs)

| SM clock | Decode t/s | Speed | Energy (J) | Energy | Spread |
|---|---|---|---|---|---|
| default | 81.3 | 0% | 742.2 | 0% | 2.5% |
| 1927 MHz | 81.4 | +0.1% | 759.5 | +2.3% | 0.9% |
| 1747 MHz | 81.3 | -0.1% | 749.6 | +1.0% | 0.9% |
| 1575 MHz | 80.1 | -1.5% | 643.7 | -13.3% | 5.5% |
| **1402 MHz** | **78.0** | **-4.1%** | **569.0** | **-23.3%** | 6.6% |
| 1335 MHz | 77.0 | -5.3% | 556.9 | -25.0% | 1.9% |
| 1282 MHz | 76.2 | -6.3% | 547.9 | -26.2% | 0.9% |
| 1222 MHz | 74.7 | -8.2% | 524.6 | -29.3% | 3.2% |
| 1050 MHz | 68.3 | -16.0% | 497.9 | -32.9% | 4.7% |

Kairos selected 1402 MHz and saved it as the calibration. This replaced the
calibration for Qwen2.5 1.5B (1575 MHz): Kairos keeps one calibration for each GPU.

## Comparison with Qwen2.5 1.5B (`kairos-calibrate-20261221T044202Z`)

| | 1.5B | 3B |
|---|---|---|
| Selected clock | 1575 MHz | 1402 MHz |
| Energy at the selected clock | -16.4% | -23.3% |
| Speed at the selected clock | -3.5% | -4.1% |
| Speed at 1050 MHz | -22.1% | -16.0% |

## Observations

1. The 3B model is less sensitive to the SM clock than the 1.5B model. At 1050 MHz it is 16% slower, the 1.5B model is 22% slower. A larger model reads more weights for each token, so memory limits decode more.
2. Because of this, Kairos selects a lower clock for the 3B model, and the saving is larger: -23.3% energy for -4.1% speed.
3. The best decode clock is different for each model. One calibration for each GPU is not sufficient. Kairos must keep a calibration for each model.
4. With a lock at 1927 MHz, the real clock is near 1750 MHz. The 3B model uses more power, and the GPU reaches its power limit.

## Limits

- This is the calibration only. The llama.cpp hook is not checked with this model yet.
- One GPU. Two models of one family (Qwen2.5).
