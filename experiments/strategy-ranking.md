# Strategy ranking by economy feature

**Date:** 2026-12-27. **Revision:** `f3fe36c` for the plain pilot and feature comparisons. **Environment:** Windows, optimized Clang profile build, 32 logical processors, 31 optimizer workers.

## Hypothesis

A cheap play strategy can rank candidate economies similarly to an expensive reference, potentially allowing several generations of cheap selection between reference evaluations. Agreement may depend on milestones, prestige and clicking, and may differ by fitness attribute.

## Method

The matched pool was the plain economy 8 and its 12 saved variations. Each non-plain configuration adds the same generator thresholds, prestige rule and/or click rule from economy 9 to each candidate; this is one related family, not a representative sample of all economies. The [input snapshots](raw/ranking/inputs/) match the pre-experiment inventory for all 13 candidates. For the all-feature configuration, 13 candidates are used, not 13 independent base economies.

Every run used a 1B `clicks` balance goal, one initial Student and no other generators, seed 0, depth 1, 100,000 simulated seconds, 10,000 actions and 1,000,000 events. Greedy, Lookahead, Opportunist, Hybrid and Milestone Hybrid were tested; Prestige Cycles was also tested when prestige was present. The reference was Hybrid for the plain pilot, Milestone Hybrid for non-prestige feature configurations, and Prestige Cycles for prestige configurations, followed by one complete ForwardPass with 31 workers and no restarts or wall deadline. This is a fixed pass count, not constant work per candidate or proven optimality.

Fitness used default targets except forced and strategic wait weights were set to 1; optimization gain retained weight 0. Kendall tau-b compares each strategy's fitness and per-attribute raw values or penalties against the reference on paired, scored runs. Undefined or tied-constant metrics are null, not zero. Top-3/top-8 recall counts reference top-three candidates present in the strategy shortlist; failed runs are excluded from the shortlist and count as misses. Ties are ordered by variation ID.

The per-run `seconds` measures simulation only, or reference simulation plus optimization, **not fitness evaluation**; reference totals therefore include the starting strategy. Totals cannot be summed across strategies as independent wall time. The reported study wall time includes scoring and orchestration. The recovery runs used separate processes and include their startup and error-handling overhead.

## Results

| Configuration | Opportunist fitness tau-b | Reference top 3 in top 3 | In top 8 | Opportunist simulation total | Reference total |
|---|---:|---:|---:|---:|---:|
| Plain | 0.923 | 3/3 | 3/3 | 0.059 s | 76.707 s |
| Milestones | 0.667 | 1/3 | 3/3 | 0.061 s | 32.777 s |
| Prestige | 0.872 | 2/3 | 3/3 | 0.076 s | 484.080 s |
| Clicking | 0.923 | 3/3 | 3/3 | 0.119 s | 259.139 s |
| Milestones + prestige | 0.615 | 3/3 | 3/3 | 0.082 s | 203.003 s |
| Milestones + clicking | 0.641 | 2/3 | 3/3 | 0.089 s | 63.535 s |
| Prestige + clicking | 0.795 | 2/3 | 3/3 | 0.130 s | 1268.215 s |
| All three | 0.000 | 1/3 | 1/3 | 0.089 s | 525.527 s |

The plain pilot wall time was 170.06 s. The seven feature studies had recorded wall times of approximately 92, 662, 585, 325, 210, 1617 and 702 s respectively in the order above. Their total is roughly 70 minutes, including restart/recovery overhead; they are not pure per-strategy timing measurements.

For the plain pilot, Greedy's completion-time tau-b was 0.939 on 12 scored candidates, but it failed to complete variation 1, a reference top-three candidate. Opportunist's plain streak-length tau-b was -0.144 even though its completion-time tau-b was 1.0. Across the seven feature studies, Opportunist's forced-idle **seconds** tau-b ranged from -0.303 to 0.966; the forced-wait fitness measurement is a different quantity, so its correlations need not agree. Full raw-value and penalty correlations and paired counts are in the [summary](raw/ranking/feature-ranking-summary.json).

The Milestone Hybrid evaluation process encountered access violations on three prestige+clicking and four all-feature candidates. The runner did not isolate simulation from fitness scoring, so the crash location was not known at the time (see the follow-up below). After the original batch crashed, remaining strategy runs were isolated in separate processes; crashes were recorded, not silently discarded. All 13 reference runs for each feature configuration completed their ForwardPass. The original process crash and recovery are reflected in the per-configuration result files.

## Conclusions

Opportunist is a very inexpensive screening strategy in this pool, but its all-feature ranking failed to retain two of the reference top three even in a top-eight shortlist. This does not support relying on it alone for multiple generations with all features enabled. The reference itself is heuristic, the family is highly related, and changing feature flags also changes play dynamics; further families, seeds and end-to-end search comparisons are needed. Follow-up: the crashes came from an out-of-bounds write when a click upgrade preceded a prestige reset in Milestone Hybrid's plan. This is fixed and all seven cases now complete; the results above were not regenerated.

## Evidence

[Plain pilot](raw/ranking/plain-ranking-pilot.json); [feature results 1–7 and summary](raw/ranking/); [runner and analysis scripts](raw/ranking/methods/). The runner has since been adapted for experimental policies and is not maintained production tooling; the original timing boundary and process-isolation recovery are described above. Feature-mask bits are milestones=1, prestige=2, clicking=4.
