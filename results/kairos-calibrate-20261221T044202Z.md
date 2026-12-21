# Result: kairos calibrate with llama-bench (20261221T044202Z)

Data file: `kairos-calibrate-20261221T044202Z.json`. Status: **valid**.

## Setup

- GPU: NVIDIA GeForce RTX 3050 Laptop GPU, driver 621.47.
- llama.cpp: b13551 (9a618ae3f). Model: Qwen2.5 1.5B Instruct, Q4_K_M.
- Command: `kairos calibrate -- llama-bench -m <model> -ngl 99 -p 0 -n 256 -r 3`.
- Kairos added `-o json` and read the decode speed from it.
- The laptop is plugged in, on a cooler pad. All other programs are closed.
- At the start, the GPU peak use was 12 % (warning KRS-408). The default runs at the start and at the end agree, so this did not change the result.

## Results (mean of 3 runs)

| SM clock | Decode t/s | Speed | Energy (J) | Energy | Spread |
|---|---|---|---|---|---|
| default | 147.2 | 0% | 427.3 | 0% | 6.7% |
| 1927 MHz | 148.2 | +0.7% | 437.8 | +2.5% | 2.4% |
| 1747 MHz | 145.4 | -1.2% | 419.1 | -1.9% | 7.2% |
| **1575 MHz** | **142.0** | **-3.5%** | **357.3** | **-16.4%** | 1.0% |
| 1515 MHz | 139.3 | -5.3% | 347.8 | -18.6% | 2.8% |
| 1462 MHz | 138.3 | -6.0% | 335.9 | -21.4% | 2.3% |
| 1402 MHz | 136.3 | -7.4% | 320.1 | -25.1% | 1.2% |
| 1222 MHz | 128.4 | -12.8% | 297.7 | -30.3% | 8.2% |
| 1050 MHz | 114.7 | -22.1% | 289.6 | -32.2% | 3.7% |

Kairos selected 1575 MHz and saved it as the calibration.

## Check with the llama.cpp hook (one run each)

`kairos bench run -- llama-bench -m <model> -ngl 99 -p 512 -n 256 -r 3`, without and with `KAIROS=1`:

| | Without Kairos | With Kairos | Change |
|---|---|---|---|
| pp512 (prefill) | 5307 ± 469 t/s | 5562 ± 76 t/s | no slowdown |
| tg256 (decode) | 147.4 ± 0.4 t/s | 143.8 ± 0.4 t/s | -2.4% |
| Energy | 450.1 J | 372.1 J | **-17.3%** |
| Time | 7.44 s | 7.58 s | +1.9% |
| Mean SM clock | 1691 MHz | 1573 MHz | |

## Observations

1. Kairos selected the decode clock without help. The result agrees with the manual sweep `kairos-llama-sweep-20261220T204300Z` (1650 MHz: -17.4% energy, -2.3% speed).
2. With the hook, prefill stays at the full speed and decode is 2.4% slower. The GPU energy of the full process is 17.3% lower.
3. 1927 MHz gives the same result as the default. The GPU does not hold 1927 MHz (the real clock is near 1800 MHz).
4. The refine step tested 1462 and 1515 MHz. Both are more than 5% slower. The limit is between 1515 and 1575 MHz. A second refine step can find a clock with a little more saving.

## Limits

- The hook check is one run without and one run with Kairos. Do more runs before a claim.
- One model, one GPU, one context length (256 tokens).
- The energy is for the full process. It includes the model load.
