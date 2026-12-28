# Repeatable Opportunist ranking comparison

## Hypothesis

Running the 13 frozen variations independently and in parallel should preserve their scores and rankings, while allowing cheap comparison of future Opportunist changes against the old reference.

## Method

The [rerun script](rerun-ranking.py) runs each candidate in a separate process, with a configurable worker limit. It uses the original [candidate and feature-rule snapshots](raw/ranking/inputs/) and the historical scenario, fitness and seed in [the runner](raw/ranking/methods/ranking-pilot.cpp), which has been adapted to select experimental policies. It compares the new results to the saved Opportunist rows and to the frozen reference scores and attribute measurements; it does not rerun the expensive reference. Failures are retained as shortlist misses.

On Windows, from `Source`, build and run:

```powershell
cmake --build out\build\clang-profile --target EconomyRankingExperiment
python ..\experiments\rerun-ranking.py --executable out\build\clang-profile\Tools\EconomyTool\EconomyRankingExperiment.exe --workers 8 --output C:\Temp\new-ranking-results.json
```

The output file must not already exist. Use `--workers 1` for uncontended simulation timings or specify `--masks 0 7` for selected configurations; mask bits are milestones=1, prestige=2, clicking=4. Select `--policy prestige-threshold`, `milestone`, `milestone-prestige`, `bundle` or `bundle-prestige` for the experimental [reset](prestige-threshold.md), [milestone credit](milestone-credit.md) and [bundle](milestone-bundles.md) heuristics; the default is unchanged Opportunist. Each result includes runtime, candidate fitness and measurements, error status, rankings, baseline changes, executable and input hashes. Whole-run wall time includes process startup and scoring; summed simulation invocation times include preparation but exclude scoring, and overlap under parallel execution.

`--policy extended-bundle` and `extended-bundle-prestige` also consider click-upgrade and all-generator milestones. Global plans buy missing generators in reverse index order and estimate total cost along that order; click plans include costs through the next income or cost threshold. The frozen feature pool has neither global nor click thresholds, so it cannot measure the new plans' effectiveness.

## Results

On the original unchanged strategy, all 104 matched rows reproduced archived fitness, measurements, completion time and action count, both with one worker and eight. The archived eight-worker run took 0.693 s wall time; the single-worker run took 4.105 s. These include startup and are not a controlled performance study. The rerun does not compare action identities because historical reference and Opportunist traces were not saved.

The all-feature reference top three all used prestige resets, whereas Opportunist explicitly skips reset candidates. In this fixed pool, the reference top three used two or three resets; their baseline Opportunist rankings retained only one of them in its top eight. That suggests prestige-aware screening is a worthwhile next hypothesis, but it does not establish that the absence of resets alone caused the ranking difference.

## Conclusions

The archived reference can now support a fast ranking comparison without re-running reference solvers. Compare strategy timings with identical builds and machine conditions, preferably sequentially and across repeated runs; the historical single-run baseline and parallel wall times alone do not establish a speedup. If fitness calculations change, archived scores are no longer directly comparable and the reference must be recalculated; saved reference action sequences are unavailable.

## Evidence

Original [plain and feature results](raw/ranking/); [parallel rerun](raw/ranking/opportunist-recheck-parallel.json); [serial rerun](raw/ranking/opportunist-recheck-serial.json). The executable is built locally and is not included in the repository.
