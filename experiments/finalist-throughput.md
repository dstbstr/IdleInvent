# Finalist batch width and throughput

**Date:** 2026-12-27. **Revision:** `f3fe36c` contains the instrumentation used. Windows, optimized Clang profile build, 32 logical processors; Auto selected 31 workers.

## Hypothesis

Wider finalist batches can keep more workers busy and complete more intelligent benchmarks within a fixed search deadline, potentially finding better candidates.

## Method

Four sequential searches used the centered Design settings, 1B goal, five-minute intended play time, 300-second search budget, seed 0, three retained candidates, target-match stopping disabled, and finalist widths 4, 8, 16 and 32. Fitness is higher-is-better. CPU percentages are process CPU seconds divided by elapsed wall seconds and 32 logical processors; stage worker-seconds are elapsed task durations, not CPU time.

Each finalist runs a single-threaded intelligent benchmark and a purchase optimizer. Wider batches also change how the shared worker budget is divided among optimizers. The batch barrier remains, and deadline-limited searches can follow different trajectories and truncate optimizers; these are not matched fixed-work comparisons.

## Results

| Finalists | Completed benchmarks | Per minute | Unfinished benchmarks | Mean CPU | Kept fitness (%) |
|---|---:|---:|---:|---:|---|
| 4 | 16 | 3.2 | 1 | 16.3% | 55.3, 55.2, 54.8 |
| 8 | 23 | 4.6 | 2 | 22.8% | 60.0, 56.4, 55.7 |
| 16 | 49 | 9.8 | 16 | 32.3% | 80.2, 75.6, 73.0 |
| 32 | 50 | 10.0 | 22 | 50.7% | 78.9, 78.5, 76.3 |

Counts include the serial baseline; non-baseline completed-finalist samples and retained-candidate timings are in the raw files. At 16, the best retained candidate took 68.9 s to finalize, while the other two took 35.9 and 34.4 s. At 32, the retained times were 54.6, 54.6 and 64.2 s; the first two had optimizations interrupted by the overall deadline.

## Conclusions

Throughput rose substantially through 16 finalists, then plateaued at 32 despite higher CPU usage. The 32 run found a slightly better worst retained score but a lower best score than 16. One run per width and a changing optimizer allocation prevent a general conclusion or causal attribution. Ranking only the earliest finishers could discard a valuable slow candidate.

## Earlier profiling baseline

An earlier 300-second desktop run reported 299.74 s of finalization wall time, 852.702 benchmark task-seconds and 50.315 optimizer task-seconds. A second instrumented run attributed 653.153 self-seconds of 698.574 benchmark task-seconds to Opportunist rollouts; those overlapping task durations are not CPU seconds. The observed machine CPU usage was mostly 3–12%, with occasional spikes. Desktop screenshots were not retained with this archive.

Subsequent Visual Studio CPU sampling attributed 4.84% self / 38.53% inclusive of process CPU samples to `Math::Eval`, 0.12% / 37.14% to `EvaluateClick`, and 6.55% / 13.07% to the affordability lambda. Inclusive sample shares overlap and are not wall-time shares; the trace itself was not preserved. These observations motivated the separate [curve evaluation](curve-evaluation.md) measurements.

## Evidence

[Raw results for all four searches](raw/throughput/), including per-finalist fitness and timing. The temporary experiment executable and source were removed; the original candidate economies and exact finalist identities were not retained in these result files.
