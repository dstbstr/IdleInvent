# Global and click milestone bundles

**Date:** 2026-12-28. **Revision:** `f6d0f3f` with uncommitted extended-bundle changes. Windows, optimized Clang profile build, 32 logical processors.

## Hypothesis

Allowing Opportunist to consider global and click milestone bundles can improve simulated completion time, with measurable effects on experience fitness.

## Method

Use the 13 frozen variations and initial state from the [ranking study](strategy-ranking.md), adding synthetic threshold rules to copies of economy 9's feature rules. For global cases, each generator receives all-generator income multipliers at counts 5, 10 and 25. For click cases, click income receives multipliers at upgrade counts 5, 10 and 25. Each multiplier is 2.569665481567383, taken from economy 9's local thresholds; this is a controlled fixture, not a representative sample of global or click mechanics. Existing local generator milestones remain enabled. Test global only, click only and both, with and without prestige.

For each case, compare existing local bundles against extended bundles, with the same prestige heuristic enabled on both sides when applicable. Run each candidate as a separate process, sequentially with alternating policy order. Measure the unoptimized playthrough's completion time and the existing weighted fitness score; larger fitness is better, while shorter simulated time is faster. No reference optimizer or ranking-quality conclusion is included. Each candidate is paired with itself; median differences are calculated from the 13 paired differences, not differences of medians. Negative duration means faster.

The global plan estimates the total cost of all missing purchases in reverse-generator order and the full income change at the threshold. Click plans include all upgrade costs through the next income or cost threshold. As with local bundles, these are payback approximations, not simulated lookahead.

## Results

| Synthetic thresholds | Prestige | Completion delta, median (s) | Faster / same / slower | Fitness delta, median | Higher / same / lower |
|---|---|---:|---:|---:|---:|
| Global | No | 0 | 0 / 13 / 0 | 0 | 0 / 13 / 0 |
| Global | Yes | 0 | 0 / 13 / 0 | 0 | 1 / 12 / 0 |
| Click | No | 0 | 6 / 7 / 0 | 0 | 4 / 7 / 2 |
| Click | Yes | 0 | 6 / 2 / 5 | +0.00133 | 11 / 0 / 2 |
| Both | No | -1.333 | 9 / 4 / 0 | +0.00214 | 8 / 4 / 1 |
| Both | Yes | -6.666 | 7 / 3 / 3 | +0.00194 | 10 / 0 / 3 |

For click-only without prestige, the largest completion improvement was 25 seconds. With prestige, click-only changes ranged from 29.331 seconds faster to 0.668 seconds slower. With both threshold types and prestige, changes ranged from 28.665 seconds faster to 0.334 seconds slower. Global-only with prestige changed the score of one candidate by +0.000962 without changing completion time; global thresholds were reached by all candidates in both global-only configurations, but this does not prove a global bundle was selected.

Single-worker summed simulation invocation times for 13 candidates ranged from 0.072–0.393 seconds per policy/configuration. These single samples include preparation but exclude fitness scoring, trace serialization and process startup; they are not a controlled performance benchmark.

## Conclusions

Click bundle support changed several trajectories and often improved completion time in this family, with mixed fitness effects. Global-only support made almost no observable difference here despite the global milestones being reached. The added rules substantially change the economies, so previous frozen reference scores are not valid comparisons. The related candidate family, synthetic thresholds and unoptimized paths limit generalization; the experiment does not establish whether either policy finds optimal paths or whether results persist after optimization.

## Evidence

[Raw paired results, action traces, fixture rules and hashes](raw/ranking/extended-bundles-comparison.json); [comparison runner](compare-extended-bundles.py). Run with `--executable <path> --output <new-json>`.
