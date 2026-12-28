# Bundle and prestige trace comparison

**Date:** 2026-12-27. **Revision:** based on `f3fe36c` with uncommitted experimental changes. Windows, optimized Clang profile build.

## Hypothesis

The worse ranking agreement when combining bundles with prestige may reflect changes in purchase and reset choices, fitness measurements, or both.

## Method

Rerun all 13 frozen candidates in each prestige-containing milestone configuration (masks 3 and 7) with prestige threshold alone and with bundles plus prestige. Capture action indexes and simulated timestamps, and each fitness measurement's weighted contribution. Compare to the archived reference scores and to the earlier bundle experiment. Reference action sequences were not saved, so these traces cannot establish which purchase or reset choices were optimal or why a particular decision was made. Traces record actions, not the policy's bundle-selection decisions.

Fitness settings are those of the [ranking study](strategy-ranking.md): purchase-wait, same-generator streak and completion-time weights are 2, 1 and 1; forced and strategic wait weights are 1 each. Streak penalties are calculated per streak against the range 1–5, not simply from the displayed mean. Completion times below the target range of 300–1800 seconds are penalized; faster is not necessarily a higher fitness score.

## Results

Across all 13 candidates in each configuration, combined runs finished faster but scored lower than prestige-only runs. The decline in the same-generator streak contribution accounted for 93–98% of the total score decline for milestones + prestige, and 84–96% for all features. Completion-time and purchase-wait contributions also fell; forced- and strategic-wait contributions were unchanged in these matched runs. Both policies reset seven times in every case. The combined policy's first reset occurred earlier for 1, at the same time for 11, and later for 1 of the milestone + prestige candidates; with all features it was earlier for 8, the same for 1, and later for 4.

| Configuration and candidate | Reference rank | Prestige rank → combined rank | Simulated completion | Mean same-generator streak | Streak score contribution |
|---|---:|---:|---:|---:|---:|
| Milestones + prestige, variation 9 | 6 | 6 → 13 | 229 → 210 s | 2.20 → 7.40 | 0.16062 → 0.11328 |
| Milestones + prestige, variation 10 | 13 | 13 → 6 | 221 → 217 s | 2.36 → 4.80 | 0.15956 → 0.14149 |
| All features, variation 11 | 1 | 1 → 12 | 121.668 → 97.334 s | 1.96 → 4.90 | 0.16291 → 0.13513 |
| All features, variation 0 | 7 | 11 → 2 | 127.334 → 110 s | 2.01 → 4.23 | 0.16082 → 0.14350 |
| All features, variation 2 | 3 | 9 → 3 | 161.335 → 140 s | 2.23 → 4.53 | 0.15779 → 0.13968 |

For all-feature variation 11, prestige-only bought four click upgrades before its first generator purchase; the combined policy bought two click upgrades then eleven consecutive Students, with its first reset at 19 seconds rather than 26.334. The combined policy took 796 actions versus 672. The action trace is consistent with bundle-like purchasing but does not show whether each run of purchases was a committed bundle.

## Conclusions

The dominant observed score change is the fitness penalty for longer same-generator streaks, not an observed increase in reset count or slower completion. It is not proof that the combined strategy overvalues bundles or that the reset policy is correct: selection decisions and reference action sequences were not recorded. Absolute score declines also do not themselves prove why a particular ordering changed; the sizes of those declines differ by candidate. The fixed pool and fitness weights limit generalization.

## Evidence

[Prestige-only traces](raw/ranking/bundle-traces-prestige-threshold.json), [combined traces](raw/ranking/bundle-traces-bundle-prestige.json), [original bundle comparison](milestone-bundles.md), and [frozen references](raw/ranking/). Set `EXPERIMENT_TRACE=1` when using the [rerun instructions](opportunist-recheck.md) to record action indexes, seconds and per-attribute score contributions; trace serialization occurs outside the reported simulation-invocation timing.
