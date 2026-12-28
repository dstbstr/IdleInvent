# Opportunist milestone credit

**Date:** 2026-12-27. **Revision:** based on `f3fe36c` with uncommitted experimental changes. Windows, optimized Clang profile build, 32 logical processors.

## Hypothesis

Crediting purchases for approaching a generator milestone can improve ranking agreement with the saved reference without a milestone search.

## Method

For each generator, find the next local income or payout-speed milestone and the most recent preceding one, treating zero as the start. Estimate the next milestone's income-per-second bonus at its threshold with other generator counts held fixed. Before the threshold purchase, add the fraction of that bonus corresponding to progress after the purchase to Opportunist's immediate income gain for its payback calculation. The threshold purchase uses its actual gain, so the bonus is not counted twice. The bonus is hypothetical: it is not added to simulated income.

For example, if the normal gain is 3 and the milestone purchase's actual gain is 100, a linear generator with a 97 milestone bonus is valued at 22.4, 41.8, 61.2, 80.6, then 100. Progress restarts at each threshold. This does not account for intervening purchase costs or time to earn the milestone; the future gain estimate can change as other counts change. Global all-generator milestones and click-upgrade milestones are not credited in advance, though immediate gains on reaching them remain part of ordinary Opportunist evaluation.

The [rerun tool](rerun-ranking.py) used all 104 frozen candidates, settings and references from the [ranking study](strategy-ranking.md). Four policies were run sequentially with one worker and the same executable: original Opportunist, milestone credit, [prestige threshold](prestige-threshold.md), and both. Times below are sums of 13 simulation-invocation durations, including preparation but excluding scoring and process startup; each is a single sample, not a controlled benchmark. The executable and input hashes are in the raw results.

## Results

Fitness Kendall tau-b, with reference top-three candidates recovered in the top-eight shortlist in parentheses:

| Features | Baseline | Milestone | Prestige | Both |
|---|---:|---:|---:|---:|
| Milestones | 0.667 (3/3) | 0.615 (3/3) | 0.667 (3/3) | 0.615 (3/3) |
| Milestones + prestige | 0.615 (3/3) | 0.513 (3/3) | 0.795 (3/3) | 0.641 (3/3) |
| Milestones + clicking | 0.641 (3/3) | 0.436 (3/3) | 0.641 (3/3) | 0.436 (3/3) |
| All three | 0.000 (1/3) | 0.154 (3/3) | 0.154 (2/3) | -0.359 (2/3) |

For all features, top-three shortlist recall was respectively 1/3, 0/3, 1/3 and 1/3. Single-run simulation totals for those 13 candidates were 0.090, 0.130, 0.280 and 0.410 seconds respectively. All experimental prestige cases still reset seven times. The four configurations without generator milestones matched the corresponding baseline or prestige-only scores and measurements; all 416 runs scored successfully.

## Conclusions

Milestone credit alone recovered all three all-feature reference winners in the top eight, but its overall ranking fell in the other milestone configurations. Combining the heuristics produced negative all-feature tau-b despite a slightly faster median simulated completion time, illustrating that finishing faster need not track the fitness score. The fixed related candidate family and single timing sample limit generalization. Keep both rules experimental; assess the overly optimistic milestone credit and prestige reset behavior before changing production screening.

## Evidence

[Baseline](raw/ranking/milestone-comparison-baseline.json), [milestone credit](raw/ranking/milestone-comparison-milestone.json), [prestige threshold](raw/ranking/milestone-comparison-prestige-threshold.json), and [combined](raw/ranking/milestone-comparison-milestone-prestige.json). Use `--policy milestone` or `--policy milestone-prestige` with the [rerun instructions](opportunist-recheck.md).
