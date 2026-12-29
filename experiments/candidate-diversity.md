# Candidate diversity measurement

## Hypothesis

A distance computed from simulated playthroughs can tell similar candidates from different ones cheaply, and will show that a search's kept candidates are alike.

## Method

Each playthrough is summarized as purchase pacing, purchase mix by game third, duration, income growth and longest waits. Each component is a 0-1 distance; the total is their unweighted mean. Duration saturates at a 2x difference.

Saved variation sets (economies 4 and 8-17) were measured twice: replayed with Extended Opportunist, and using each variation's fastest saved AI run. All variations in a set use one scenario's inputs for the replay. Greedy versus Extended Opportunist, and human versus saved AI, on the same economy give reference scales.

The search did not use the measure when this was run; selection now does (`minimum_diversity`, default 0.1), and the measure lives in `EconomyTool/Diversity.h`.

Runner: [diversity.cpp](raw/diversity/methods/diversity.cpp) (target `EconomyDiversityExperiment`; arguments: economies directory, output file). Clang profile build. Results: [results.json](raw/diversity/results.json).

## Results

Mean pairwise total distance:

| Set | Candidates | Replayed | Saved best |
| --- | --- | --- | --- |
| 4 | 40 | 0.386 | 0.394 |
| 8 | 24 | 0.265 | 0.264 |
| 9, 10, 13, 15, 16, 17 | 2-3 each | 0.005-0.036 | 0.006-0.062 |
| 11, 12, 14 | 2-3 each | 0.092-0.148 | 0.164-0.272 |

Same economy, different player: human versus AI 0.161 (54 runs); Greedy versus Extended Opportunist 0.316 (62 economies).

A summary took about 32 microseconds and a pair about 0.04 microseconds.

## Conclusions

- The measure is cheap enough to use inside the search.
- Most small candidate sets are near-clones, well below the difference between two players on one economy.
- Sets 4 and 8 accumulated over many settings, so their spread is not evidence about one search.
- The weights and any culling threshold are unvalidated against how different the games feel.

## Selection with minimum distance 0.1

Saved economies 4 and 8, seeds 1 and 2, on a copy of the data: 5 starts, 20 variations, 15 passes (1501 proposals), keep and finalists 5, one optimizer pass.

| Economy, seed | Kept (0 / 0.1) | Scores at 0 | Scores at 0.1 | Mean distance (0 / 0.1) |
| --- | --- | --- | --- | --- |
| 4, 1 | 4 / 3 | 0.942-0.942 | 0.931-0.940 | 0.007 / 0.135 |
| 4, 2 | 5 / 3 | 0.931-0.935 | 0.931-0.937 | 0.006 / 0.148 |
| 8, 1 | 5 / 3 | 0.982-0.985 | 0.964-0.984 | 0.007 / 0.108 |
| 8, 2 | 4 / 4 | 0.981-0.983 | 0.957-0.984 | 0.011 / 0.125 |

The best score changed by -0.002 to +0.002, and lower-ranked candidates scored up to 0.025 less. Wall time did not increase. This is a small, short-run sample, and it does not show whether the candidates feel different to play.
