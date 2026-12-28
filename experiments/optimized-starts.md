# Optimizing different starting paths

**Date:** 2026-12-27. **Revision:** based on `f3fe36c` with uncommitted experimental changes. Windows, optimized Clang profile build, 32 logical processors.

## Hypothesis

A faster initial playthrough produces an equally fast or faster optimized playthrough with the same optimizer settings.

## Method

For four deliberately selected candidates from the [bundle trace analysis](bundle-trace-analysis.md), compare prestige-threshold Opportunist against the same strategy with milestone bundles. Starting paths use the frozen inputs and scenario from the [ranking study](strategy-ranking.md). Each is followed by one complete ForwardPass, 31 configured workers, no restarts and no wall deadline; the optimizer minimizes simulated completion time, not fitness. Fixed pass count does not mean equal optimizer evaluations: starting sequences have different lengths and change during the pass.

Cases were selected for contrasting prior rank changes, not sampled randomly. The pilot runs execute sequentially, with policy order reversed for every other case. A separate confirmation repeats the same cases and independently replays the optimized action sequences. Optimizer elapsed seconds exclude initial simulation, fitness scoring and replay, but include optimizer setup and worker management. No global optimum or convergence is claimed.

## Results

| Features, variation | Prestige-only start → optimized | Bundle + prestige start → optimized | Optimizer elapsed: prestige / bundle | Optimized resets: prestige / bundle |
|---|---:|---:|---:|---:|
| All features, 11 | 121.668 → 79.668 s | 97.334 → 90.668 s | 7.84 / 20.95 s | 3 / 6 |
| Milestones + prestige, 9 | 229 → 176 s | 210 → 197 s | 6.80 / 10.68 s | 3 / 5 |
| All features, 0 | 127.334 → 121.002 s | 110 → 105.002 s | 40.17 / 40.57 s | 7 / 7 |
| Milestones + prestige, 10 | 221 → 165 s | 217 → 190 s | 3.68 / 5.87 s | 2 / 3 |

The bundle start was faster in all four cases, but prestige-only was faster after optimization in three. The confirmation reproduced the pilot's action sequences, scores, evaluation counts and completion times; the optimized sequences replayed successfully. Both starts used seven resets in every case. The three reversals ended with fewer resets in the prestige-only result, but this association does not establish that reset count alone caused the differences.

## Conclusions

A faster starting path does not guarantee a faster result from one ForwardPass: the optimizer's local edits and sequential decisions depend on the input sequence. Here, bundle paths also required more evaluations in every case. These four related, deliberately chosen candidates are not enough to estimate how often the reversal happens, or whether multiple passes, a different optimizer, or improved prestige decisions would change the outcome.

## Evidence

[Pilot records](raw/ranking/optimized-starts-pilot/), [replay-verified confirmation](raw/ranking/optimized-starts-confirmation/), and [comparison runner](compare-optimized-starts.py). Each record includes initial and optimized actions, fitness measurements, evaluation count and optimizer time; metadata records the executable and input hashes. Run with `--executable <path> --output <new-directory> --cases 7:11 3:9 7:0 3:10`.
