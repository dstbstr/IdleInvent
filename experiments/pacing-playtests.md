# Pacing fitness and generated variants

**Date:** historical studies before 2026-12-27; exact dates and some original run inputs were not retained.

## Hypothesis

Experience-oriented fitness metrics may correlate with a player's preferred pacing better than a completion-time objective alone. Milestones, cost/income variation and prestige may change that experience.

## Method

A preliminary calibration compared six fitness profiles with six playthrough assessments of five distinct variations, averaging two runs of variation 8/1 before the primary Spearman calculation. Human scores used earliest-affordable purchase replays rather than actual individual input timestamps; AI scores used saved Opportunist runs. Later generation studies tested acceleration and maximum-wait fitness, independent income/cost variation, milestones, phase balance, and prestige. These were exploratory generated and selected examples, not controlled participant studies.

## Results

| Fitness profile | Correlation with reported fun: human replay | Opportunist |
|---|---:|---:|
| U Pacing Quartic | 0.70 | -0.30 |
| U Pacing Quadratic | 0.40 | -0.30 |
| Smooth Log10 | -0.10 | -0.10 |
| Ten Minute Sprint Smooth | -0.10 | -0.20 |
| Ten Minute Sprint | -0.20 | -0.20 |
| Smooth Log3 | -0.30 | -0.10 |

Cost-only acceleration-focused generated variations reached approximately 0.803–0.827 under the new acceleration/maximum-wait profile, compared with 0.560 for the original. Four later income+cost variations had optimized completion times of 251, 189, 219 and 296 seconds; their human times were 309.713, 208.088, 229.922 and 323.009 seconds. More purchases can be intentional: a faster AI route is not necessarily more enjoyable.

Strong generated threshold bonuses produced substantial snowballing in initial variants 8/13 and 8/14. A later phase-balance metric exposed long opening phases in those examples. Prestige scenario changes and late-tier income tuning showed that reset timing and rebuilding can materially alter pacing; solver comparisons are recorded in [search strategies](search-strategies.md).

## Conclusions

The fitness-vs-fun correlations are descriptive only: one participant, five distinct selected variations and reconstructed purchase timing cannot validate a predictor of enjoyment. Fitness should be treated as a configurable proxy, not a ground-truth fun score. Generated results demonstrate useful cases for future controlled studies rather than representative coverage.

## Evidence

[Sanitized feedback/fitness comparison and generation results](raw/playtesting/). Participant identifiers and free-text notes were removed from the feedback copy; local data-root paths were redacted from generation requests. Original saved playthroughs and ratings are not part of this archive. Economy IDs refer to the historical local store; full original scenarios and runner code were not all preserved.
