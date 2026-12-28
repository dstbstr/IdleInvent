# Opportunist prestige threshold

**Date:** 2026-12-27. **Revision:** based on `f3fe36c` with the experimental changes in this worktree. Windows, optimized Clang profile build, 32 logical processors.

## Hypothesis

A cheap rule that considers prestige resets can improve fitness-ranking agreement with the saved reference, without the cost of a prestige-cycle search.

## Method

The experimental policy retains Opportunist's ordinary purchase decisions. For the next reset, let `g = bonus_per_level / current_prestige_multiplier`. The reset is considered when its requirement is strictly less than `goal * g / (1 + 2*g)`. If the reset becomes affordable no later than the next chosen purchase, or no purchase is chosen, the policy waits for and performs the reset; otherwise it makes the purchase and re-evaluates. This makes the rule work even when the strategy would otherwise wait without choosing another action.

For unit bonus per level the cutoffs are 1/3, 1/4 and 1/5 of the goal for the first three resets. This is a fixed conservative guess, not an optimality bound; it tests the **requirement**, not the current balance, and does not estimate lost production, rebuild time, payout overshoot, or the fitness effects of resets. The original Opportunist strategy and its use by Hybrid or Design are unchanged.

The [rerun tool](rerun-ranking.py) used the same 104 frozen candidates, goal, initial state, fitness targets and references as the [ranking study](strategy-ranking.md). All 13 reference rows per configuration had completed the original ForwardPass. For timing, three alternating baseline and experimental runs used one worker and the same executable; reported simulation durations include simulation preparation and result construction, but exclude fitness scoring and process startup. This is one machine and a single related candidate family.

## Results

| Features | Baseline fitness tau-b | Threshold tau-b | Baseline top-3 / top-8 recall | Threshold top-3 / top-8 recall | Median elapsed ratio |
|---|---:|---:|---:|---:|---:|
| Prestige | 0.872 | 0.872 | 2/3 / 3/3 | 3/3 / 3/3 | 2.39x |
| Milestones + prestige | 0.615 | 0.795 | 3/3 / 3/3 | 3/3 / 3/3 | 3.36x |
| Prestige + clicking | 0.795 | 0.821 | 2/3 / 3/3 | 2/3 / 3/3 | 2.25x |
| All three | 0.000 | 0.154 | 1/3 / 1/3 | 1/3 / 2/3 | 3.28x |

These are sums of the 13 simulation elapsed times per configuration, taking the median of three totals. For the all-feature configuration the median rose from 0.0869 s to 0.2854 s for 13 candidates. Every experimental prestige candidate completed and reset seven times; the all-feature reference top three reset two or three times. Median simulated completion time for the all-feature pool fell from 355.334 s to 151.667 s. Faster simulated completion is not the same as better experience fitness.

All four configurations without prestige matched the archived Opportunist fitness, measurements, completion time and action count. Historical action sequences were not saved, so this is not a full trace comparison. Eight-worker wall time for all 104 experimental cases was 0.786 s including process startup and scoring.

## Conclusions

The rule modestly improved several rankings and recovered one more reference winner in the all-feature top eight, but did not solve the all-feature ranking gap. All candidates resetting seven times indicates the static rule can over-reset and does not reflect rebuilding cost. It remains experimental; do not promote it to Design screening without wider validation and a better stopping criterion.

## Evidence

[Parallel experimental results](raw/ranking/prestige-threshold-parallel.json), [serial experimental results](raw/ranking/prestige-threshold-serial.json), and [three alternating baseline/threshold samples](raw/ranking/) named `prestige-timing-*.json`. To reproduce use `--policy prestige-threshold` with the [rerun instructions](opportunist-recheck.md).
