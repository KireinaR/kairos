# Result: per-model calibration, Qwen2.5 3B (20261221T110011Z)

Data file: `kairos-calibrate-20261221T110011Z.json`. Status: **valid**.

## Setup

- GPU: NVIDIA GeForce RTX 3050 Laptop GPU, driver 621.47.
- Kairos: 0.1.2 with per-model calibration (before release 0.2.0).
- llama.cpp: b13551. Model: Qwen2.5 3B Instruct, Q4_K_M.
- Command: `kairos calibrate -- llama-bench -m <model> -ngl 99 -p 0 -n 256 -r 3`.
- The GPU was quiet at the start (0 % busy).

## Results (mean of 3 runs)

| SM clock | Decode t/s | Speed | Energy (J) | Energy | Spread |
|---|---|---|---|---|---|
| default | 81.1 | 0% | 756.0 | 0% | 5.8% |
| 1927 MHz | 80.8 | -0.4% | 787.1 | +4.1% | 6.0% |
| 1747 MHz | 80.8 | -0.4% | 765.1 | +1.2% | 2.5% |
| 1575 MHz | 79.6 | -1.9% | 657.3 | -13.0% | 4.7% |
| **1402 MHz** | **78.0** | **-3.8%** | **579.1** | **-23.4%** | 3.4% |
| 1335 MHz | 76.9 | -5.1% | 563.0 | -25.5% | 1.0% |
| 1282 MHz | 76.1 | -6.1% | 547.5 | -27.6% | 1.4% |
| 1222 MHz | 74.4 | -8.2% | 537.8 | -28.9% | 2.0% |
| 1050 MHz | 68.2 | -15.9% | 504.3 | -33.3% | 1.4% |

Kairos selected 1402 MHz. It saved the clock in the file for this model:
`calibration-<GPU UUID>-qwen2_3B_Q4_K___Medium.txt`.

## Observations

1. The result is almost the same as `kairos-calibrate-20261221T080407Z` (1402 MHz: -23.3% energy, -4.1% speed). The calibration of this model is repeatable.
2. The noise is low: at most 6% spread.

## Check with the llama.cpp hook

With `KAIROS=1`, llama-bench opened Kairos with the model name from
`llama_model_desc()`. The Kairos log shows:

| Model loaded by llama.cpp | Calibration used | Decode clock |
|---|---|---|
| `qwen2 1.5B Q4_K - Medium` | `qwen2 1.5B Q4_K - Medium` | 1575 MHz |
| `qwen2 3B Q4_K - Medium` | `qwen2 3B Q4_K - Medium` | 1402 MHz |

Kairos selects the correct clock for each model without user input.
