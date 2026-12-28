# Optimizing extended bundle starts

**Date:** 2026-12-28. **Revision:** `f6d0f3f` with uncommitted experimental changes. Windows, optimized Clang profile build, 32 logical processors.

## Hypothesis

Global and click bundle starts remain competitive after optimization without substantially increasing optimization time.

## Method

Use the [previous synthetic fixture](extended-bundle-comparison.md) with both global and click thresholds, local milestones and a 1B goal. Compare local bundles against extended bundles, with and without the same prestige heuristic, on five deliberately selected variations: 0 and 11 without prestige had large initial improvements; 9 and 11 with prestige had large improvements, while 2 was slightly slower. These are not a representative sample.

Run one complete ForwardPass per start, 31 configured workers, no restarts and no wall deadline, minimizing simulated completion time. Each case runs sequentially with alternating policy order. The optimizer elapsed time includes its setup and worker management but excludes the starting simulation, scoring, independent replay and process startup. A fixed pass is not equal work: starting paths and evaluation counts differ. Initial traces and fitness matched the earlier experiment, and every optimized action sequence was independently replayed.

## Results

| Prestige | Variation | Local start → optimized (simulated s) | Extended start → optimized (simulated s) | Optimizer elapsed local / extended (s) | Evaluations local / extended |
|---|---:|---:|---:|---:|---:|
| No | 0 | 109.334 → 108.334 | 93.667 → 92.667 | 1.64 / 1.78 | 3,414 / 3,414 |
| No | 11 | 79 → 75.334 | 54 → 54 | 0.80 / 1.01 | 2,790 / 3,234 |
| Yes | 9 | 83.668 → 51.668 | 58.336 → 53.668 | 4.13 / 13.82 | 6,671 / 7,959 |
| Yes | 2 | 54.336 → 53.669 | 54.670 → 54.003 | 14.40 / 13.68 | 9,359 / 9,373 |
| Yes | 11 | 87.334 → 63.667 | 58.669 → 50.668 | 7.36 / 12.21 | 7,455 / 9,261 |

Initial simulations took 0.006–0.021 s each. Only the extended no-prestige variation 11 converged within one pass; all other runs stopped at the pass limit. On prestige variation 9 the local result ended with three resets versus six for extended; on variation 11 the results used four versus five. Reset count alone does not establish why outcomes differ.

## Conclusions

Extended starts finished faster after one pass in three cases and slower in two, including a reversal for prestige variation 9. On that case the extended start also took over three times as long to optimize; paths differ in length and optimizer work, so this is not isolated per-evaluation overhead. The single timing sample, small selected pool and fixed pass limit do not establish general performance, convergence or optimality.

## Evidence

[No-prestige records](raw/ranking/extended-optimized-no-prestige/), [prestige records](raw/ranking/extended-optimized-prestige/), [fixture text and prior traces](raw/ranking/extended-bundles-comparison.json), and [runner](compare-optimized-starts.py). Each record contains timings, fitness, actions and replay verification; metadata includes input and executable hashes. Recreate `economy_9.txt` from the `both` fixture in the linked JSON alongside the other [input snapshots](raw/ranking/inputs/), then run the comparison with `--inputs <directory> --policies bundle extended-bundle --cases 5:0 5:11` or `--policies bundle-prestige extended-bundle-prestige --cases 7:9 7:2 7:11`.
