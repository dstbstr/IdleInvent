# Comparing purchase optimizers, and why they were slow

**Date:** 30 December 2026. **Revision:** development build on top of `1fe94c9`. **Machine:** Ryzen 9 9950X (16 cores, 32 threads), Windows, `clang-profile` build.

## Hypothesis

Long games have too many purchases to test every single change. Grouping purchases made at the same moment should shrink the search, and working from start to end should find the most valuable changes first. Separately, the optimizers should gain more from extra threads than they did.

## Optimizers

- **Hill climb** tests every single change, then keeps the best one.
- **Forward pass** moves from start to end and keeps the best change at each purchase.
- **Grouped pass** moves from start to end over moments. It adds, removes or shifts items between neighboring moments, and repeats a change that helped in larger steps.

## Method

Each optimizer started from the same saved, unoptimized Extended Opportunist run, with 16 workers and the same amount of real time. Restarts were unlimited, so none stopped early. Each combination ran once.

| Cases | Game | Generators | Aim | Real time |
|---|---|---:|---|---:|
| short 1-4 | 5 minutes | default | reach 1e9 soonest | 5 s |
| mid 1-3 | 60 minutes | 10 | highest balance, about 1e20 | 20 s |
| long 1-3 | 10 hours | 20 | highest balance, about 1e60 | 60 s |

The number in each case name is its seed. Raw results: [purchase-optimizers.json](raw/purchase-optimizers.json).

## Results: quality

Short games show seconds to reach the goal (lower is better). The others show the final balance (higher is better). Bold marks the best.

| Case | Start | Hill climb | Forward pass | Grouped pass |
|---|---:|---:|---:|---:|
| short 1 | - | 192.7 | 191.9 | **190.4** |
| short 2 | - | 216.3 | 213.8 | **186.8** |
| short 3 | - | 321.0 | 306.8 | **297.4** |
| short 4 | - | 242.6 | **213.3** | 216.7 |
| mid 1 | 1.00e20 | 1.04e20 | 1.64e20 | **1.88e20** |
| mid 2 | 8.69e19 | 1.20e20 | 3.01e20 | **3.14e20** |
| mid 3 | 1.00e20 | 5.90e20 | 1.93e20 | **9.57e20** |
| long 1 | 1.00e60 | 1.85e64 | 2.17e68 | **7.43e102** |
| long 2 | 1.00e60 | 1.07e60 | 1.66e60 | **2.75e60** |
| long 3 | 1.00e60 | 1.08e60 | 1.22e60 | **2.99e60** |

Grouped pass was best in 9 of 10 cases. It completed no full pass in long 2 and long 3, so those searches were still unfinished.

## Results: speed

Replays gave identical results before and after for hill climb and forward pass on short 1 and short 2, with 1 and 8 workers.

| Measurement | Before | After |
|---|---:|---:|
| short 1 hill climb, two passes, 1 worker | 19.3 s | 0.71 s |
| short 1 hill climb, two passes, 8 workers | 3.98 s | 0.11 s |
| long 1 hill climb, 1 worker | 29 replays/s | 341 replays/s |
| long 1 hill climb, 31 workers | 200 replays/s | 2,386 replays/s |
| long 1 forward pass, 31 workers | 76 replays/s | 1,305 replays/s |

What was slow:

- Replays worked out wait times and options for purchases they were never going to make.
- Every purchase recalculated the income, speed and cost of every generator. These values are now remembered per count and milestone.
- Balances were looked up by name for every payout.
- Every purchase copied a cancellation token, which made all threads update one shared counter.
- After each accepted change, one thread rebuilt all chart samples while the others waited. They are now recorded once per pass.

Thread scaling on long games is still only about 7x with 31 workers. Before the last two speedups, 31 separate one-worker processes managed about 3,100 replays/s in total, against about 1,500 for one process with 31 threads. Pinning 16 threads to their own cores raised throughput from 1,105 to 1,539 replays/s, so core placement explains part of the gap. A per-thread memory allocator made no clear difference. The rest is unexplained.

## Results: Design Economy scores

Design Economy scores each finalist on its optimized run. It allows one optimizer pass, which for hill climb means a single change. Each optimizer ran the same full searches with equal time budgets, 16 workers and early stopping effectively off.

| Searches | Hill climb, mean score | Grouped pass, mean score |
|---|---:|---:|
| short, seeds 1-6 | 0.932 | 0.910 |
| mid, seeds 1-3 | 0.826 | 0.785 |
| long, seeds 1-3 | 0.786 | 0.759 |

Scores were lower with grouped pass in all 12 searches. In the short ones its winning runs finished 3-10% sooner, further below the five-minute target. A likely reading is that hill climb scores were flattering because the optimized play was weaker. In the mid searches grouped pass finished within the time budget and hill climb did not. Neither finished in the long ones. Raw results: [purchase-optimizer-designs.json](raw/purchase-optimizer-designs.json).

## Limitations

- Ten cases, one run each. All start from one strategy.
- Builds and tests ran on the same machine during part of long 2 and long 3, so those searches got less work done than they could have.
- The optimizers aim for speed or balance, not fitness.
- The first long case grew by 43 orders of magnitude. The unoptimized run can be far from good play, so a goal set from it may be far too low.

## Conclusion

Grouped pass is the best choice of the three for these cases, at every length tested, and is now the default. Scores from earlier hill climb searches are not directly comparable with new ones.
