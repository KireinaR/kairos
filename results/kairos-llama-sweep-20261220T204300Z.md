# Result: llama.cpp decode clock sweep (20261220T204300Z)

Data file: `kairos-llama-sweep-20261220T204300Z.json`. Status: **valid**.

## Setup

- GPU: NVIDIA GeForce RTX 3050 Laptop GPU, driver 621.47.
- llama.cpp: b13551 (9a618ae3f). Model: Qwen2.5 1.5B Instruct, Q4_K_M.
- Command: `llama-bench -m <model> -ngl 99 -p 0 -n 256 -r 3`. This test does decode only.
- Kairos locks the SM clock with `kairos lock <mhz> 50`. `kairos bench run` measures the energy.
- "Default" means no lock. The driver controls the clock.
- Each clock has 3 runs. The order is low to high, high to low, low to high.
- The laptop is plugged in, on a cooler pad. All other programs are closed.

## Results (mean of 3 runs)

| SM clock | tg256 (t/s) | Speed | Energy (J) | Energy |
|---|---|---|---|---|
| default | 147.7 | 0% | 432.4 | 0% |
| 1650 MHz | 144.3 | -2.3% | 357.0 | -17.4% |
| 1500 MHz | 140.2 | -5.1% | 319.7 | -26.1% |
| 1372 MHz | 134.0 | -9.3% | 299.6 | -30.7% |
| 1125 MHz | 121.0 | -18.1% | 280.5 | -35.1% |

The spread between runs is small: at most 1.1 t/s and at most 6% energy.

## Observations

1. Real decode is sensitive to the SM clock. A 35% lower clock (1735 to 1125 MHz) makes decode 18% slower.
2. The memory kernel sweep (`172600Z`) chose 1125 MHz with +2.2% time. That choice is not correct for this model. Do not use a synthetic kernel to calibrate the decode clock.
3. In this range, energy decreases at each lower clock. The minimum energy point is below 1125 MHz or at 1125 MHz.
4. 1650 MHz gives -17.4% energy for -2.3% speed. 1500 MHz is at the 5% limit.
5. An earlier pair of runs gave -28% speed at 1125 MHz. Other programs (Google Meet, video) used the GPU during those runs. Do not use those runs.

## Limits

- The energy is for the full process. It includes model load and idle time. The saving during decode only is larger.
- One model, one GPU, one context length (256 tokens).
