# Closing the gap between Extended Opportunist and optimized play

**Date:** 30 December 2026. **Revision:** development build on top of `a1da6b1`. **Machine:** Ryzen 9 9950X (16 cores, 32 threads), Windows, `clang-profile` build.

## Hypothesis

The design search scores designs on unoptimized Extended Opportunist runs. Optimized runs were much better, so designs lost score once optimized. If the strategy's mistakes follow a pattern, fixing them should shrink that gap.

## What was different

The optimized runs were compared with their starting runs in ten games. Two differences stood out, both about prestige:

- The strategy kept buying right up to a reset, which wipes those purchases. Optimized runs stopped buying earlier in all ten games.
- It chose a poor number of resets. Short games reset 3-4 times when 1-2 was better, and all three 10-hour games hit a fixed limit of 10.

Click share barely differed, and milestones showed no consistent pattern.

## Changes

- **Payback before reset.** A purchase must pay for itself before the next reset.
- **Copied cycles.** A reset multiplies all income, so the next cycle repeats the same choices faster and then goes further. Cycles and trial runs now share one list of choices. This is not used for generator chains or income targets, where the scaling does not hold.
- **Simulated reset counts.** The strategy tries as many resets as possible (up to 100), then one fewer at a time until the result stops improving.

## Method

The ten games are the ones in [Comparing purchase optimizers](purchase-optimizers.md). "Optimized" is grouped pass applied to the new run, with 16 workers, no restarts and at most 5, 20 or 60 seconds for short, mid and long games. The design searches used grouped pass, 16 workers and equal time budgets before and after the change. Everything ran once. Raw results: [opportunist-gap.json](raw/opportunist-gap.json).

## Results: runs

Short games show seconds to reach the goal (lower is better). The others show the final balance (higher is better).

| Case | Before | After | After, optimized | Resets before | Resets after | Compute before | Compute after |
|---|---:|---:|---:|---:|---:|---:|---:|
| short 1 | 263 s | 183 s | 182 s | 3 | 1 | 7 ms | 3 ms |
| short 2 | 276 s | 193 s | 189 s | 4 | 1 | 8 ms | 3 ms |
| short 3 | 337 s | 269 s | 268 s | 3 | 2 | 6 ms | 4 ms |
| short 4 | 296 s | 190 s | 187 s | 3 | 1 | 4 ms | 3 ms |
| mid 1 | 1.00e20 | 2.33e20 | 2.34e20 | 7 | 7 | 389 ms | 71 ms |
| mid 2 | 8.69e19 | 4.51e20 | 4.65e20 | 6 | 7 | 344 ms | 78 ms |
| mid 3 | 1.00e20 | 1.09e21 | 1.10e21 | 8 | 9 | 438 ms | 86 ms |
| long 1 | 1.00e60 | 1.41e110 | 1.45e110 | 10 | 22 | 1915 ms | 803 ms |
| long 2 | 1.00e60 | 7.16e72 | 7.17e72 | 10 | 13 | 1618 ms | 546 ms |
| long 3 | 1.00e60 | 8.40e69 | 8.40e69 | 10 | 12 | 2501 ms | 570 ms |

Optimizing the new runs improves them by about 3% at most. Trying every reset count instead of stopping early picked the same count in all ten games.

## Results: Design Economy scores

Scores are for the optimized run of the best design.

| Searches | Mean score before | Mean score after | Seeds improved | Designs checked before | Designs checked after |
|---|---:|---:|---:|---:|---:|
| short | 0.910 | 0.919 | 3 of 6 | 8569 | 14259 |
| mid | 0.785 | 0.833 | 3 of 3 | 360 | 528 |
| long | 0.757 | 0.803 | 3 of 3 | 229 | 391 |

## Limitations

- One run per case and seed. The short searches are mixed, so their small mean gain may be noise.
- A small remaining gap means grouped pass finds little to improve nearby. It rarely changes the number of resets, so better play may still exist.
- Compute times before and after were measured in separate sessions.
- Stopping early on the reset count is not guaranteed to find the best count.
- Copied cycles are approximate because payouts arrive in steps. Results stayed within about 1.5% of a prototype that decided every purchase again.
- Generator chains get the payback rule and reset search, but were not measured here.

## Conclusion

Most of the gap came from handling resets badly. With that fixed, unoptimized runs are close to what grouped pass can reach, and they cost less to compute. Scores from earlier searches are not directly comparable with new ones.
