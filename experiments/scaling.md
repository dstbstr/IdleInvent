# What makes a design search slow, and long-run pacing

**Date:** 29-30 December 2026. **Revisions:** first sweep, a development build between `c3b4f2a` and `7d1395e`; "before" pacing, `7d1395e`; second sweep and "after" pacing, `4ab0fa7`. **Machine:** Ryzen 9 9950X (16 cores, 32 threads), 126 GB RAM, Windows, `clang-profile` build.

## Hypothesis

Search time should grow with the number of generators and with every feature that adds decisions (clicking, prestige, milestones). Preferences that only change scoring (forced waiting, era consistency) should cost nothing. Separately, a design aiming for 1e60 should open with small numbers and let prestige do the growing, rather than open at 1e45.

## Method

**Sweep.** The baseline is a single-resource `most_balance` design: 20 generators, goal 1e60, 600 simulated minutes, clicking 25, prestige 50, milestones 75, waiting 25, consistency 50, one candidate. One factor changes at a time, with seeds 1-3. Each trial has one worker, a 60-second search, 120 seconds per optimizer start and at most 100,000 actions. Eight trials ran at once, so timings include contention. The second sweep adds 300-second searches for the slowest cases. Each trial is its own process and is saved as it finishes, so a crash loses one trial.

**Pacing.** The builds before and after the pacing change were compared on seeds 11-14, which were not used for tuning, with eight workers, a 60-second search and three trials at once.

*Seconds per evaluation* is worker time spent screening divided by completed screenings. *Opening* is the power of ten of the cheapest first purchase after rescaling the run to its goal. *Wait* is simulated time; *wall* is real time.

## Results: cost

All 76 trials of the second sweep finished without a crash or timeout. Values are means of three seeds, with the range in parentheses; opening lists each seed.

| Change from baseline | s per evaluation | Evaluations | Score | Wall (s) | Opening (10^x) | First sweep, s per evaluation |
|---|---:|---:|---:|---:|---|---:|
| None (20 generators) | 5.46 (2.94-9.97) | 14 | 0.49 | 306 | 4, -12, 42 | 1.88 |
| 10 generators | 1.29 (1.21-1.37) | 44 | 0.63 | 304 | -6, 15, 1 | 1.11 |
| 40 generators | 10.55 (9.83-11.94) | 6 | 0.57 | 309 | 41, 28, 34 | 6.96 |
| Clicking 0 | 0.83 (0.81-0.85) | 68 | 0.72 | 307 | 3, 1, 0 | invalid |
| Clicking 75 | 2.08 (1.12-3.98) | 38 | 0.54 | 308 | 6, 1, 16 | 2.46 |
| Prestige 0 | 0.75 (0.62-0.96) | 75 | 0.59 | 304 | 34, 22, 34 | 0.55 |
| Prestige 100 | 5.27 (1.76-11.96) | 22 | 0.51 | 305 | 22, 13, 45 | 2.13 |
| Milestones 0 | 1.94 (1.69-2.40) | 29 | 0.60 | 304 | 24, 28, 1 | 1.08 |
| Waiting 0 | 5.46 (2.94-9.97) | 14 | 0.49 | 306 | 4, -12, 42 | 1.84 |
| Waiting 100 | 5.46 (2.93-9.98) | 14 | 0.49 | 306 | 4, -12, 42 | 1.82 |
| Consistency 0 | 5.46 (2.94-9.98) | 14 | 0.49 | 306 | 4, -12, 42 | 1.86 |
| Consistency 100 | 4.98 (2.94-8.55) | 15 | 0.48 | 307 | 4, -12, 42 | 1.94 |
| 60 minutes | 5.53 (3.74-8.57) | 12 | 0.37 | 306 | -21, -56, -40 | 0.68 |
| 3,000 minutes | 18.20 (9.65-30.09) | 4 | 0.44 | 318 | 4, -17, -5 | 31.27 |
| Goal 1e30 | 2.94 (2.56-3.45) | 20 | 0.68 | 308 | 2, 20, 13 | 2.68 |
| Reach the balance instead | 1.79 (1.69-1.84) | 32 | 0.68 | 183 | not scored | 1.71 |
| 3 candidates | 4.98 (2.93-8.54) | 15 | 0.49 | 794 | 4, -12, 42 | 1.91 |
| 3 candidates, diversity 0 | 5.43 (2.92-9.90) | 14 | 0.49 | 795 | 4, -12, 42 | 1.90 |
| 3 candidates, diversity 0.5 | 5.01 (2.97-8.55) | 15 | 0.49 | 387 | 4, -12, 42 | 1.95 |
| 20 generators, 300 s search | 3.15 (2.52-3.86) | 95 | 0.74 | 549 | 3, 11, 2 | - |
| 40 generators, 300 s search | 10.15 (7.72-11.46) | 30 | 0.56 | 561 | 24, -5, -1 | - |
| 3,000 minutes, 300 s search | 11.35 (10.64-12.38) | 25 | 0.61 | 557 | 3, 3, 24 | - |

- **Generators and prestige matter most.** Going from 10 to 40 generators costs about eight times as much per evaluation. Evaluations were about 7 times cheaper without prestige and about 3 times cheaper without milestones. The baseline itself varies more than threefold between seeds, and each setting searches different economies, so these ratios are rough and do not isolate a feature's own cost.
- **Clicking costs about as much as one more generator.** The sweep's 7-fold gap between clicking 0 and 25 came from comparing different economies. In a follow-up, three 20-generator, 10-hour economies were simulated with their click rule and again with it replaced by a copy of the first generator that pays every second and has no milestones. Simulator time was 2.37, 3.17 and 3.10 s with clicking against 2.04, 2.97 and 2.83 s with the extra generator (best of five). Paying clicks in batches between other events then gave 2.19, 3.05 and 3.13 s, a small gain in two of the three, without changing results.
- **Scoring preferences are free.** Waiting and consistency gave essentially the same cost and the same playthroughs. In a search this short they only rescored the same candidates.
- **Play time costs less than proportionally:** five times the play time cost about three times as much per evaluation.
- **The optimizer dominates wall time and never finished.** None of its starts completed within 120 seconds, in any configuration. With one candidate it took 240 of about 306 seconds. Keeping three candidates cost up to 720 seconds, though diversity 0.5 found fewer distinct finalists to optimize.
- **Search time buys quality.** With 20 generators, 300 seconds instead of 60 raised the mean score from 0.49 to 0.74.

## Results: long-run pacing

The old templates grew by a fixed amount, and the finished run was rescaled to hit 1e60, so 5-tier designs started at 1e45 or more. Designs with 10 or 20 tiers ranged from about 1e-5 to 1e54. The change has three parts:

1. Growth the goal needs beyond what a run reaches on its own is spread across tier costs, and prestige supplies about 90% of the matching income.
2. A new fitness metric, opening cost, prefers a first purchase between 1 and 1,000.
3. With more than five tiers, neighboring tiers vary together. Previously most variations of a large economy were rejected because tiers swapped places.

Fresh seeds, before and after (longest wait before the last cycle comes from the separate timeline runs):

| Design | Opening before (10^x) | Opening after (10^x) | Score before | Score after |
|---|---|---|---|---|
| 5 tiers, 1e60, 10 h | 46, 50, 50, 50 | -2, 8, -5, -4 | 0.67-0.85 | 0.64-0.70 |
| 10 tiers, 1e60, 10 h | 41, -5, 10, -5 | 2, 3, 3, -2 | 0.66-0.75 | 0.55-0.81 |
| 20 tiers, 1e60, 10 h | -2, 54, -5, -4 | 2, 3, 3, 9 | 0.72-0.77 | 0.65-0.81 |
| Chain, 1e60, 10 h | 45, 42, 43, 44 | 0, -2, -5, 1 | 0.76-0.86 | 0.56-0.77 |
| 5 tiers, 1e60, 1 h | 50, 50, 49, 49 | 2, 3, 3, 3 | 0.87-0.89 | 0.74-0.80 |
| 20 tiers, 1e60, 1 h | -3, 54, 39, -4 | -6, 27, 3, -1 | 0.70-0.82 | 0.58-0.81 |

Scores are not directly comparable: the after build also scores the opening cost and weights prestige differently.

**Longest waits got worse.** This is the main cost of the change:

| Design | Longest wait before the last cycle, before (s) | After (s) |
|---|---|---|
| 5 tiers, 10 h | 586, 572, 1,251, 592 | 2,918, 3,808, 15,181, 3,729 |
| 20 tiers, 10 h | 2,599, 854, 1,176, 780 | 13,289, 1,772, 4,358, 1,754 |
| 5 tiers, 1 h | 57, 63, 53, 44 | 973, 1,113, 1,524, 1,294 |

In 5-tier, 10-hour designs each reset now adds about six powers of ten instead of about two, so a cycle buys everything affordable in a burst and then waits for the reset. More tiers gives more to buy in between, and the best 20-tier run (seed 12) has 11 cycles of 28-107 minutes with new tiers unlocking throughout. A one-hour game aiming for 1e60 is the worst case, with a single wait of 16-25 minutes. The last cycle is a deliberate stretch of saving up and is excluded here.

Some runs still collapse: in the 5-tier seed 13 run, four early cycles last under two minutes each, and in the 20-tier seed 11 run late cycles shrink to 11 seconds.

## What did not work

- **Stretching costs and income equally.** Openings were small, but every reset also sped up the next, so cycles fell from hours to seconds while still scoring 0.73.
- **More resets.** Allowing four or eight times as many capped out near ten and collapsed.
- **A wider range of prestige bonuses.** Any mismatch with the requirement compounds over every reset.
- **Extrapolating growth past 20 tiers.** The fitted estimate was far too high at 40 and 80 tiers, so it is now capped at its 20-tier value.

## Limitations

- **The two sweeps are not a speed comparison.** The designs changed: runs that start small and use every tier make many more purchases. The 60-minute case, for instance, went from 0.68 to 5.53 seconds per evaluation. First-sweep scores also use older scoring.
- The first sweep's clicking 0 results are invalid. A since-fixed bug left those runs unable to play. In the second sweep they made 9,632-11,305 actions.
- The `sim:` trials (one evaluation per size, up to 160 generators) are kept in the raw data but unused: in the second sweep every one was either rejected or bought nothing.
- Search effort strongly affects the opening. With one worker for 60 seconds, 20-tier designs opened anywhere from 1e-12 to 1e42.
- Designs without prestige still open above 1e20, since nothing else can supply the growth. Designs with 40 generators still often open too high. Small goals over long play can open far below 1.
- Three or four seeds per configuration is too few for confidence intervals. No one has playtested the new long designs.

## Conclusions

Generator count and prestige set most of the cost of an evaluation, and scoring preferences are free. The clearest speed-up left is the optimizer, which used most of the wall time without finishing. Long designs now usually open with small numbers, but at the cost of longer mid-game waits. Reducing those, perhaps with smaller and more frequent resets or more tiers, is the next pacing problem.

## Evidence

- Sweeps: [first](raw/scaling/sweep-before.jsonl), [second](raw/scaling/sweep-after.jsonl), [runner](raw/scaling/sweep.py)
- Pacing on fresh seeds: [before](raw/scaling/pacing-before.jsonl), [after](raw/scaling/pacing-after.jsonl), [runner](raw/scaling/pacing.py)
- Every prestige cycle: [before](raw/scaling/cycles-before.txt), [after](raw/scaling/cycles-after.txt), [runner](raw/scaling/cycles.py) and its [helper](raw/scaling/timeline.py)
