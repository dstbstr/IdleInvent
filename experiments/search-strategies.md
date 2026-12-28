# Search strategies and reference solvers

**Date:** historical studies before 2026-12-27; exact dates not retained. Implementations and defaults evolved between runs. This report reconstructs settings and conclusions from saved results and contemporaneous notes.

## Hybrid and sequence optimization

**Hypothesis:** combining planned purchases with Opportunist rollouts, then optimizing the purchase sequence, can find better routes than the saved baseline.

**Method:** compare saved variations 4/1, 4/3, 4/68, 4/83 and 8/1, seed 42, against fresh Opportunist, Hybrid at depths 1 and 3, and hill-climb/ForwardPass optimization. The initial comparison used eight optimizer workers, batch size five, up to five passes and 15 seconds. Hybrid depth 3 was allowed up to 90 seconds. Human total times are actual elapsed times; action timestamps in human replays are reconstructed.

| Variation | Human elapsed | Fresh Opportunist | Hybrid depth 3 | Hybrid + hill climb | Hybrid + ForwardPass |
|---|---:|---:|---:|---:|---:|
| 4/1 | 92 s | 78 s | 73 s | 73 s | 73 s |
| 4/3 | 88 s | 78 s | 73 s | 73 s | 73 s |
| 4/68 | 132.907 s | 203.205 s | 132.035 s | 129.676 s | 129.949 s |
| 4/83 | 102 s | 115 s | 104 s | 95 s | 94 s |
| 8/1 | 287 s | 230 s | 230 s | 230 s | 230 s |

**Conclusion:** Hybrid improved several routes, but fresh Opportunist already improved some older baselines; neither optimizer consistently won. Measured Opportunist compute was roughly 3–13 ms, Hybrid depth 1 around 0.3–3.1 s, and depth 3 around 7–85 s. These five hand-selected cases do not establish global performance or optimality. [Hybrid results and bounded/convergence probes](raw/search/).

## Restarts and restricted A*

**Hypothesis:** seeded optimizer restarts and a restricted A* neighborhood can improve route quality within practical compute and memory budgets.

**Method:** restart probes used both sequence optimizers, seed 42, up to four restarts and a 15-second budget. A* tested unrestricted, last/next tier and previous/last/next tier neighborhoods on the same five variations, initially with 15 seconds and 100,000 stored nodes. The first purchase was unrestricted. A separate refinement compared 100,000 and 200,000 nodes, then applied optimizers to the resulting routes. The separate-wallet heuristic was also compared with a zero heuristic and checked against exhaustive toy paths.

| Variation | Unrestricted A* goal time | Two-choice A* goal time | Two-choice compute |
|---|---:|---:|---:|
| 4/1 | 78 s | 69 s | 2.64 s |
| 4/3 | 78 s | 69 s | 2.66 s |
| 4/68 | 203.205 s | 128.523 s | 0.96 s |
| 4/83 | 115 s | 92 s | 0.84 s |
| 8/1 | 230 s | 230 s | 4.94 s |

**Conclusion:** in these cases two-choice search found better routes than unrestricted search within the same cap; it is not unrestricted optimality. Doubling the node cap did not improve those routes, and only 4/68 improved further under sequence optimization, to 127.863 s. The 8/1 result remained the unrestricted Opportunist incumbent. Exhaustive heuristic checks found no overestimates in 48 toy cases / 12,240 paths, not a proof for arbitrary inputs. [A*, heuristic and restart evidence](raw/search/).

## Milestones and prestige

**Hypothesis:** planning toward milestones and independently solving prestige cycles can find better routes than short-horizon play when resets or threshold bonuses matter.

**Method:** run milestone-aware and cycle-aware solvers against selected saved economies, preserving the prior scenarios and comparing goal completion times and reset actions.

**Results and conclusion:** for 8/16 scenario 5, Prestige Cycles finished in 286 s with one reset versus the earlier Milestone Hybrid result of 313 s. For 8/17 scenario 1, Prestige Cycles finished in 419 s with two resets versus 446 s with Milestone Hybrid. Both solvers are heuristic; improving completion time does not establish a more enjoyable playthrough. [Milestone and prestige result files](raw/search/).

The original temporary benchmark runners and full snapshots for these older comparisons are not all available. Saved economy/variation IDs identify the historical data but are not portable inputs.
