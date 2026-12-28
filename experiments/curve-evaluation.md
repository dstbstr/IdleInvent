# Curve evaluation throughput

**Date:** before 2026-12-27; exact dates not retained. The final implementation is in `f3fe36c`. Windows, optimized Clang; fixed-work comparison rather than an end-to-end search benchmark.

## Hypothesis

Reusing parsed click curves and repeated values, caching converted numeric literals, and accepting scalar `x` directly could reduce evaluation overhead without changing simulation results or error behavior.

## Method

The fixed-work regression ran three Prestige Cycles simulations of the same three-tier single-resource prestige/click economy. Five alternating before/after samples were collected for click reuse and literal caching. The final scalar comparison was not interleaved with its baseline. Matching action traces and 1,794 rollouts were checked; results measure this workload, not the entire generation pipeline.

## Results

| Change | Baseline median | Changed median | Interpretation |
|---|---:|---:|---|
| Click curve/value reuse | 0.796197 s | 0.403337 s | 1.97x faster |
| Numeric literal caching | 0.406592 s | 0.394454 s | 1.03x faster |
| Scalar `x` path | 0.363044 s | 0.377231 s | No speedup established; samples not interleaved |

Click reuse recorded 184,740 requests, six curve parses, 5,166 evaluations and 179,574 cache hits across the three simulations. The first literal-cache implementation checked the full locale name on every evaluation and regressed; the retained implementation checks the decimal separator only when needed. These are elapsed test timings, not CPU samples.

## Conclusions

Click reuse was the clear win in this fixed workload; literal caching offered a smaller measured gain. Scalar evaluation avoided a map in the click path but did not demonstrate a speedup. Error timing, locale-sensitive conversion and identical action sequences remain essential invariants.

## Evidence

[Metrics and individual XML samples](raw/evaluation/). Original baseline binaries were temporary and are no longer available; timing precision is limited by the test runner.
