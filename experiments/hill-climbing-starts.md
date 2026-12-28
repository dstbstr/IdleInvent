# Hill Climbing from different starts

**Date:** 2026-12-27. **Revision:** based on `f3fe36c` with uncommitted experimental changes. Windows, optimized Clang profile build, 32 logical processors.

## Hypothesis

Hill Climbing may preserve the faster starting path's advantage even when a ForwardPass does not.

## Method

Use the four deliberately selected cases from [the ForwardPass comparison](optimized-starts.md). Compare prestige-threshold Opportunist against the same strategy with milestone bundles, on the same frozen inputs. Hill Climbing uses `BestNeighbor`, 31 configured workers, no restarts and no wall deadline: each completed pass picks at most one best single edit. Run one pass for all four pairs, then five passes for three pairs. This is a fixed pass count, not equal evaluations or equal optimizer runtime. Neither run is an optimization to convergence.

Cases run sequentially, with policy order alternating by case. Record elapsed optimization time, evaluations, reset counts, fitness and both action sequences. Independently replay each optimized sequence. Simulated completion time, not fitness, is the optimization objective.

## Results

| Features, variation | Prestige-only start | Bundle start | After 1 pass: prestige / bundle | After 5 passes: prestige / bundle |
|---|---:|---:|---:|---:|
| All features, 11 | 121.668 s | 97.334 s | 114.002 / 94.000 s | 99.668 / 89.668 s |
| Milestones + prestige, 9 | 229 s | 210 s | 219 / 201 s | 190 / 196 s |
| All features, 0 | 127.334 s | 110 s | 126.334 / 109.334 s | Not run |
| Milestones + prestige, 10 | 221 s | 217 s | 207 / 205 s | 172 / 181 s |

After one pass, the faster bundle start remained ahead in all four cases. After five passes, the slower prestige-only start was ahead in two of the three tested cases. None of the 14 runs converged. The five-pass results had prestige/bundle reset counts of 4/6, 3/5 and 2/3 respectively; all starting paths had seven. Optimizer elapsed times were 29.7/45.1, 18.9/32.9 and 10.6/17.9 seconds for those three pairs. Each optimized path replayed successfully.

## Conclusions

Hill Climbing also exhibits the reversal at a fixed five-pass budget. One best-neighbor pass is not equivalent to a ForwardPass, which can accept multiple edits. This small, nonrandom sample does not establish the frequency of reversals or the winner after convergence, and the reset counts alone do not prove their cause.

## Evidence

[One-pass results](raw/ranking/hillclimb-one-pass/), [five-pass results](raw/ranking/hillclimb-five-pass/), and [comparison runner](compare-optimized-starts.py). Each directory includes input and executable hashes, settings, action traces and timings. To reproduce, run the comparison runner with `--mode hill-climb --passes 1` or `--passes 5` and the desired case IDs.
