# Opportunist milestone bundles

**Date:** 2026-12-27. **Revision:** based on `f3fe36c` with uncommitted experimental changes. Windows, optimized Clang profile build, 32 logical processors.

## Hypothesis

Comparing a full milestone bundle to individual purchases can rank economies more reliably than partial credit while remaining substantially cheaper than milestone search.

## Method

Alongside normal Opportunist single-purchase choices and waiting, evaluate each generator's next local milestone as a bundle. Sum every remaining purchase's actual cost with other counts held fixed, and evaluate total income gain at the milestone, including effects on other generators and current prestige. Estimate bundle payback as `max(0, total cost - balance) / current income + total cost / income gain`; compare with existing single-purchase payback and time to the goal. If selected, buy that generator until the milestone, unless the objective, simulation limits, an unavailable purchase, or a prestige reset interrupts the plan. A bundle is not considered if current income is zero or remaining action budget cannot complete it.

The estimate pessimistically assumes the current rate until the full cost is accumulated, ignoring income earned from interim purchases; it also approximates discrete payouts and does not model fitness directly. Individual purchases use the existing exact first-purchase wait and payback rule. Only local generator income and speed milestones are planned, not global or click-upgrade milestones; immediate effects from those remain in normal evaluation. Unlike Milestone Hybrid, this does not simulate each candidate path or its continuation.

The [rerun tool](rerun-ranking.py) used the same 104 frozen candidates and references as the [ranking study](strategy-ranking.md). We compared baseline, bundles, prestige threshold, and their combination. Timing uses the median of three single-worker runs per configuration, alternating forward and reverse policy order with the same executable and no concurrent builds. Sums of 13 simulation-invocation durations include preparation but exclude scoring and process startup; they are elapsed times, not CPU measurements. This is one related candidate family on one machine.

## Results

Fitness Kendall tau-b, with reference top-three candidates recovered in the top-eight shortlist in parentheses:

| Features | Baseline | Bundles | Prestige | Both |
|---|---:|---:|---:|---:|
| Milestones | 0.667 (3/3) | 0.744 (3/3) | 0.667 (3/3) | 0.744 (3/3) |
| Milestones + prestige | 0.615 (3/3) | 0.436 (3/3) | 0.795 (3/3) | 0.590 (3/3) |
| Milestones + clicking | 0.641 (3/3) | 0.744 (3/3) | 0.641 (3/3) | 0.744 (3/3) |
| All three | 0.000 (1/3) | 0.308 (3/3) | 0.154 (2/3) | -0.231 (2/3) |

For the all-feature configuration, each policy recovered one of the reference top three in its top three. The bundle policy without prestige does not reset, even in prestige configurations. Median elapsed simulation-invocation totals for 13 candidates:

| Features | Baseline | Bundles | Prestige | Both |
|---|---:|---:|---:|---:|
| Milestones | 0.0571 s | 0.0784 s | 0.0569 s | 0.0788 s |
| Milestones + prestige | 0.0622 s | 0.0843 s | 0.2074 s | 0.2500 s |
| Milestones + clicking | 0.0846 s | 0.1168 s | 0.0841 s | 0.1155 s |
| All three | 0.0910 s | 0.1249 s | 0.2879 s | 0.3399 s |

Bundles alone took approximately 1.36–1.38 times baseline; with prestige they took 1.18–1.21 times prestige-only in prestige configurations. The repeated samples were consistent in rank and score; configurations without local milestones retained corresponding baseline or prestige-only results.

## Conclusions

Bundles improved three of four milestone configurations over baseline, and recovered all three all-feature reference winners in the top eight. The prestige combination still ranked poorly; this does not identify whether resets, bundle commitment, or their interaction is responsible. Absolute runtime remains small for this pool, so it does not yet justify dropping single-purchase comparisons purely for speed. Test more economy families and consider the estimated wait and prestige interaction before production use.

## Evidence

Full comparisons: [baseline](raw/ranking/bundle-comparison-baseline.json), [bundles](raw/ranking/bundle-comparison-bundle.json), [prestige](raw/ranking/bundle-comparison-prestige-threshold.json), and [combined](raw/ranking/bundle-comparison-bundle-prestige.json). Repeated timings are `bundle-quiet-timing-*.json` in [raw results](raw/ranking/); earlier `bundle-timing-*.json` samples overlapped with builds and are retained separately. Use `--policy bundle` or `--policy bundle-prestige` with the [rerun instructions](opportunist-recheck.md).
