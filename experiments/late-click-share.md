# Late click share target

## Hypothesis

Design Economy targeted only the post-second-tier average click share, which hid clicking fading to near zero by the end of a run (saved candidates ended at 0-4%). A separate target over the final third of elapsed time might keep clicking relevant.

## Method

Design Economy (clicking 50.2, milestones 50.2, prestige 50, goal 1e9, 5 minutes, 3 candidates, 120 s search, all cores, Clang profile build), working tree on `dec5598` with compounding prestige and global milestones. Late target 15-35% (`clicking * 50 +/- 10`). A temporary test (not kept) ran the design and printed optimized candidate metrics. Runs are wall-time bounded, so they are not exactly repeatable.

## Results

Late click share of the three candidates:

| Weight / penalty distance | Late share (%) | Score |
|---|---|---|
| 0 | 24, 8, 8 | 0.92-0.95 |
| 2 / 25 | 5, 6, 17 | 0.87-0.89 |
| 20 / 25 | 22, 26, 41 | 0.79-0.94 |
| 6 / 15, seed 1 | 22, 27, 20 | 0.81-0.88 |
| 6 / 15, seed 2 | 28, 27, 20 | 0.93-0.94 |

Scores with different weights are not directly comparable.

## Conclusions

The search can hit the target, but weight 2 was too weak to matter. Design Economy uses weight 6 with penalty distance 15. This is one design configuration with few seeds, and has not been playtested.

## Follow-up: click upgrade payback and maximum wait

A playtest of a click-focused design (clicking 76, prestige 50, no milestones) still found clicking irrelevant and endgame waits long. The first click upgrade there paid back about 13 times slower than the best first generator at one click per second (4 times at the simulated three). Design Economy gained a 0-30 s maximum-wait target (weight 3) and a payback limit for generated candidates. The limit was compared with two 60 s runs per setting (temporary test, not kept), measured as payback at one click per second relative to the best generator:

| Limit | Late share (%) | Later share (%) | Longest wait (s) | Best score |
|---|---|---|---|---|
| none | 30-54 | 14-38 | 23-29 | 0.91, 0.89 |
| 6 | 41-68 | 41-62 | 9-32 | 0.87, 0.81 |
| 3 | 35-69 | 38-60 | 7-54 | 0.84, 0.87 |
| 1 | 47-73 | 62-78 | 2-12 | 0.64, 0.84 |

The targets were later 61 +/- 10 and late 38 +/- 10. A limit of 1 made clicking dominate and some games ended in under two minutes. Limit 3 (parity at the simulated three clicks per second) was chosen. Scores with and without the limit use the same targets. Not yet playtested.

## Follow-up: fewer, larger click upgrades

Playtests enjoyed the payback limit, but buying hundreds of click upgrades cost clicks that could have earned income. New designs now make each upgrade span about five old ones: income growth per level is raised to the fifth power and cost changes from `10 * 1.2 ^ x` to `75 * 2.5 ^ x`. In two 60 s runs (clicking 68.5, prestige 68, temporary test, not kept), five optimized candidates bought 45-66 click upgrades, against 27-121 purchases for each of the first five generators; late share was 44-48%, longest wait 12-28 s and scores 0.85-0.94. Existing economies keep their click curves.

## Click curve families

Design settings (clicking 68.5, prestige 68, 5 minutes, goal 1e9), 45 s searches, seeds 1-3, candidate score ranges:

| Variation | Score |
| --- | --- |
| Click magnitudes only | 0.87-0.94 |
| All curve families (generators and click) | 0.64-0.90 |
| Click families, resampled like generators | 0.70-0.91 |
| Click families, changed with probability 0.25 | 0.81-0.95 |

Design uses the last row and leaves generator families fixed. These are short single runs per seed, so treat differences under about 0.05 as noise.
