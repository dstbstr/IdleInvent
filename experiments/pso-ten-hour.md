# Simplified ten-hour particle swarm pilot

## Hypothesis and method

The magnitude-only PSO pilot might retain its advantage over mutation search when moving from five tiers and five minutes to twenty tiers and ten hours.

Measured on 2026-12-31 using `clang-profile` EconomyHeadless, based on `ab84b37` plus the uncommitted PSO pilot and updated Design Economy defaults (Post-opening click-share weight zero). All searches used RPC, unsaved economies, eight workers, seeds 1-3, a 30-second search cap, and separate final optimization/calibration. No saved user economies were modified.

The objective was **Most balance**, not reach-balance: maximize balance over 36,000 simulated seconds, then calibrate money to a target of `1e60`. The design used twenty generated tiers, clicking emphasis 25, waiting emphasis 25, progression consistency 50, one candidate and no target-match early exit. Milestones were off. A second comparison enabled prestige emphasis 50 but kept its generated rules fixed.

Both methods varied only 42 magnitudes: income and cost for twenty generators, plus click income and upgrade cost. Curve families, payout intervals, milestones and prestige rules were fixed. Both had 32 starts and 200 scheduled generations; mutation used one variation per start and a stalled-pass limit of 200. All searches hit the time cap before completing 200 generations. PSO's attraction schedule therefore did not reach its final settings.

PSO bounds were 0.1x-10x each template magnitude; mutation retained its existing unbounded magnitude search. These are comparisons of the implemented methods, not a controlled isolation of the PSO update equation. Final optimization used Grouped Pass, one pass, no restarts and a one-second per-finalization cap. Calibration can invoke additional finalization, so total RPC wall time was about 32 seconds rather than 30.

## Results

Scores are finalized fitness. Screening columns report the best recorded screening score, which need not be the same candidate as the final winner.

| Prestige | Method | Seed | Screening | Final | Evaluated | Passes | Longest wait (s) |
|---|---|---:|---:|---:|---:|---:|---:|
| Off | Mutation | 1 | 0.5664 | 0.5664 | 4140 | 130 | 4812 |
| Off | Mutation | 2 | 0.5646 | 0.5646 | 4833 | 151 | 6578 |
| Off | Mutation | 3 | 0.5771 | 0.5771 | 4297 | 135 | 6078 |
| Off | PSO | 1 | 0.5366 | 0.5269 | 3626 | 114 | 10207 |
| Off | PSO | 2 | 0.5438 | 0.5343 | 3169 | 99 | 16000 |
| Off | PSO | 3 | 0.5430 | 0.5310 | 2865 | 90 | 17018 |
| Fixed | Mutation | 1 | 0.4609 | 0.4609 | 3712 | 116 | 4122 |
| Fixed | Mutation | 2 | 0.4626 | 0.4626 | 3681 | 115 | 3655 |
| Fixed | Mutation | 3 | 0.4656 | 0.4656 | 3777 | 118 | 4153 |
| Fixed | PSO | 1 | 0.4626 | 0.4626 | 2049 | 64 | 4545 |
| Fixed | PSO | 2 | 0.4582 | 0.4582 | 1905 | 60 | 3893 |
| Fixed | PSO | 3 | 0.4568 | 0.4568 | 2026 | 64 | 3888 |

| Prestige | Method | Mean final fitness | Mean evaluated | Mean longest wait |
|---|---|---:|---:|---:|
| Off | Mutation | 0.5694 | 4423 | 97 minutes |
| Off | PSO | 0.5307 | 3220 | 240 minutes |
| Fixed | Mutation | 0.4630 | 3723 | 66 minutes |
| Fixed | PSO | 0.4592 | 1993 | 68 minutes |

## Interpretation and limitations

- The small-case PSO advantage did not transfer to this configuration. With prestige off, mutation won all three seeds; with fixed prestige, results were nearly tied and poor for both.
- Without prestige, PSO met the final-third click-share range (about 3.6%-4.8%), while mutation's endgame click share was effectively zero. PSO paid for this with poorer purchase pace, much longer stalls and larger calibrated openings.
- Both methods had enormous opening-cost penalties: without prestige, mutation's opening costs were around `1e33`-`1e36`, PSO's around `1e53`-`1e54`. With fixed prestige they were around `1e48`-`1e49`, while endgame clicking supplied roughly 98%-100% of income, far above its preferred range.
- PSO rejected fewer proposals but evaluated fewer total designs. Valid simulations can cost more than quick rejections, so evaluation counts alone are not throughput-quality measures.
- Unlike the five-minute winners, each no-prestige PSO winner had one or two coordinates within the outer 5% of its log bounds. Mutation winners also used magnitudes outside those bounds. Broader bounds are now a plausible experiment, not an established fix.
- This comparison also changed tier count, target, duration and objective relative to the five-minute reach-balance pilot. It does not isolate duration alone.
- Three seeds and time-limited searches establish only preliminary trends. Fixed prestige was generated for this no-milestone design, not copied from the stronger full-featured ten-hour design.

Next experiments should compare wider bounds and matched completed generation budgets, then add continuous prestige requirement/bonus dimensions before reintroducing milestone complexity. Keep the pre/post-optimization scores and individual pacing metrics alongside aggregate fitness.

## Five-minute searches and wider bounds

The follow-up kept prestige and milestones off and clicking available, but set `late_click_share.weight` to zero. All three methods used seeds 1-3, eight workers, 32 starts, 2,000 scheduled generations, a 300-second search budget and the same separate finalization settings. PSO used either the original factor-10 bounds (0.1x-10x) or factor-100 bounds (0.01x-100x); its velocity cap scaled with the log bound. Mutation remained unbounded. All nine searches hit the time budget. RPC wall time was approximately 302 seconds per search.

| Method | Seed 1 fitness | Seed 2 fitness | Seed 3 fitness | Mean fitness | Mean evaluated | Mean longest wait |
|---|---:|---:|---:|---:|---:|---:|
| Mutation | 0.5239 | 0.5649 | 0.5655 | 0.5515 | 37002 | 72 minutes |
| PSO, factor 10 | 0.4236 | 0.4258 | 0.4296 | 0.4264 | 28860 | 107 minutes |
| PSO, factor 100 | 0.4650 | 0.4676 | 0.4263 | 0.4530 | 24974 | 69 minutes |

Wider bounds improved mean PSO fitness by 0.0266 and shortened its longest waits substantially, but mutation still won every seed. The remaining PSO deficits include opening-cost and purchase-rate penalties, not just longest waits: mutation openings were around `1e18`-`1e20`, factor-10 PSO around `1e46`-`1e49`, and factor-100 PSO around `1e42`-`1e47`. Mean purchase rates were about 1.03, 0.30 and 0.41 per minute respectively.

The best recorded screening and final scores differed by at most 0.0059, so final optimization does not explain the large method gap. PSO completed only 743-939 of its scheduled 2,000 generations; its attraction schedule was still well short of the endpoint. Mutation completed 1,088-1,216 passes. Larger bounds also alter initial spread and velocity, so this is not solely a boundary-pressure test.

Do not compare these scores directly with the earlier 30-second scores: disabling final-third scoring changes both the objective and its weight normalization. This follow-up supports broader PSO bounds over the original ones for this configuration, but not replacing mutation search. A completed-generation or time-based attraction-schedule comparison, followed by continuous prestige dimensions, remains more informative than simply allocating more particles.
