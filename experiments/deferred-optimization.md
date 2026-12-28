# Deferred optimization during generation

**Date:** 2026-12-28. **Revision:** `f6d0f3f` with uncommitted experimental strategies. Windows, optimized Clang profile build, 32 logical processors, Auto 31 workers.

## Hypothesis

Extended Opportunist can guide economy generation cheaply enough to defer sequence optimization until the end, while retaining competitive candidates under a common stronger evaluation.

## Method

Compare the current Design pipeline with an isolated experimental copy of generation. Current screening uses production Opportunist; each generation's finalists use Prestige Cycles and one bounded BestNeighbor pass. The experimental search instead uses extended bundle Opportunist with its prestige heuristic for screening and parent/retained-candidate fitness, without per-generation benchmarks or optimization. It then runs one BestNeighbor pass on each retained candidate sequentially, dividing the remaining overall budget among them. No production default is changed.

Both use the built-in Click Academy Design, 1B goal, five-minute target, three retained candidates, four finalists, prestige/milestones/clicking/waiting/consistency all 50, target match disabled, and default mutation settings. This Design creates local and click milestones, **not global milestones**. For 60 seconds, test seeds 0 and 1 sequentially, alternating policy order. For 300 seconds, test seed 0 sequentially, current first. Experimental search reserves one third of the limit for final optimization; it may finish earlier. Current optimization has a 15-second per-finalist cap; experimental final passes divide the remaining time without that cap, although none exceeded 4.7 seconds. These are equal maximum wall budgets, not fixed-work or repeated performance measurements.

After each search, independently evaluate only its best retained candidate using Prestige Cycles followed by one BestNeighbor pass, with 60 seconds for the benchmark and 15 for optimization. This common evaluation is **outside** the search budget and optimizes simulated completion time, not fitness. Each reference completed and its optimized action trace was independently replayed.

## Results

| Budget, seed | Pipeline | Evaluated proposals | Search + final wall | Retained | Best own optimized fitness | Common-reference fitness |
|---|---|---:|---:|---:|---:|---:|
| 60 s, 0 | Current | 33 | 60.00 s | 0 | — | — |
| 60 s, 0 | Extended | 6,145 | 53.01 s | 3 | 0.8840 | 0.7727 |
| 60 s, 1 | Current | 33 | 60.02 s | 0 | — | — |
| 60 s, 1 | Extended | 7,073 | 47.28 s | 3 | 0.8708 | 0.7536 |
| 300 s, 0 | Current | 161 | 300.08 s | 3 | 0.5530 | 0.5530 |
| 300 s, 0 | Extended | 29,761 | 214.06 s | 3 | 0.8866 | 0.8005 |

Proposal counts include rejected proposals. For the 300-second runs, current used 300.02 seconds for search; extended used 200.01 seconds for search and about 13.9 seconds for final passes. Current recorded 787.72 benchmark task-seconds and 107.26 optimizer task-seconds, which overlap and are not wall time.

The extended 300-second winner finished in 314.335 simulated seconds before and 311.002 after its own pass; the common reference finished in 269.668 seconds. Its common-reference fitness fell from its own optimized 0.8866 to 0.8005. The current winner's common reference reproduced its original 118.001 seconds and 0.5530 fitness. The 300-second extended candidates had almost identical scores and completion summaries, so three retained entries should not be treated as three independent discoveries.

## Conclusions

In this limited test the deferred pipeline examined far more proposals, produced candidates within 60 seconds where current did not, and its best five-minute candidate also scored higher under the common stronger evaluator. This supports further testing, not a general superiority claim: the long comparison has one seed and one economy template, the short current runs have no candidates to compare, and the common evaluator was run only on each pipeline's first-ranked candidate. The extended path materially misestimated both fitness and achievable completion time for its winner; reference-based reranking, candidate diversity and a final evaluation budget need further investigation before switching defaults.

## Evidence

[Raw searches, retained economy snapshots, common-reference traces, settings and hashes](raw/pipeline/). Copy `Source\Tools\EconomyTool\src\Generation.cpp` to `generation-pipeline-experiment.cpp` and apply the [isolated patch](raw/pipeline/methods/generation-pipeline.patch) to that copy. The [search](raw/pipeline/methods/pipeline-search.cpp) and [reference](raw/pipeline/methods/pipeline-reference.cpp) runners were compiled with the patched copy and `EconomyAnalysis`. The production `Generation.cpp` and default pipeline were not changed.
