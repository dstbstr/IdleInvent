# Ten-minute Click Academy: Cookie era-profile transfer

## Hypothesis and method

Test whether the two-metric Cookie calibration can find a short Click Academy economy with growing first-ever eras and bounded era-relative waits. This is a transfer experiment, not a complete quality score.

Use the five-tier Click Academy template, a ten-minute Most Balance objective scaled near one million clicks, clicking available at three clicks/second, and no prestige or milestones. Equal weights: era duration 75%-125% of expected, penalty distance 50 percentage points, growth 2.1; maximum gap 0%-45% of expected era duration, penalty distance 25 percentage points. All other fitness weights are zero. Four completed eras start at Students (zero-based tier 0); the opening and final States era are excluded.

One seed, magnitude-only PSO, 32 particles, up to 100 generations, symmetric factor-100 bounds, eight workers, 30-second search cap, one-second finalist optimizer budget and no optimizer restarts. Curve families, intervals and thresholds stay fixed. Existing opening/payback validity constraints remain active. The request's design target match was null, but effective generation settings still stopped on Target match after 16 generations; it did not complete 100 generations. No need to spend the remaining budget once both range metrics have zero penalty.

Executed via EconomyHeadless RPC, `clang-profile`, on `ab84b37` plus the uncommitted PSO and explicit-era scorer changes. Inputs, results and saved runs are retained outside application saved data in session artifacts `academy-era-search-results.json`, `academy-era-fitness.json`, and `academy-era-search`.

## Results

Wall time was 0.207 seconds. Search screened 513 proposals, rejecting 264; the last rejection concerned first-click-upgrade payback. Original design screening fitness was 0.8649. The saved optimized winner scores **1.0000**, with both weighted penalties zero.

| Era | Unlock time | Actual duration | Expected duration | Maximum gap (% of expected) |
|---|---:|---:|---:|---:|
| Students | 1.667 s | 8.333 s | 8.964 s | 26.03% |
| Classrooms | 10 s | 18 s | 18.824 s | 23.02% |
| Schools | 28 s | 48 s | 39.531 s | 40.47% |
| Universities | 76 s | 76 s | 83.014 s | 36.14% |
| States (terminal, unscored) | 152 s | 448 s | Not targeted | Not targeted |

The completed-era duration ratios are 2.16x, 2.67x and 1.58x. All four durations lie within the allowed 75%-125% bands; perfect fitness means inside those ranges, not exactly 2.1x each transition.

Final balance is 999,975.6 clicks, final total income 3,587.92 clicks/second. There are 125 generator purchases and nine click upgrades. Final ownership: 34 Students, 29 Classrooms, 25 Schools, 19 Universities, 18 States. The last purchase occurs at 322 seconds (5:22), followed by 278 seconds (4:38) saving, or 46.3% of the entire run. Final-third click income share is only 0.085%, but is deliberately unscored.

Purchases per minute are **51 / 17 / 8 / 18 / 36 / 4 / 0 / 0 / 0 / 0**, so activity is uneven rather than smoothly decaying. The maximum completed-era absolute gap is 30 seconds. Source and optimized routes end with balances 993,647.7 and 999,975.6 respectively; the optimizer improves the final wallet, not a separate quality objective.

## Interpretation

The calibrated pacing profile transfers easily to a short economy. However, it does not ensure progression occupies the full runtime: all tiers unlock in 2:32, only 25.3% of ten minutes, because targets normalize to the observed selected era span. The remaining 7:28 is an unscored terminal era, including the 4:38 saving tail.

This is expected behavior under the chosen definition, not proof of an enjoyable ten-minute game. If longer progression is desired, separately target when the final tier first unlocks or how much runtime the completed eras occupy, and/or bound terminal saving. Preserve the two era metrics while investigating those additions rather than treating 1.000 as a complete success. No weight or scorer changes were made during this experiment.

## Adding progression timing

Added the opt-in `final_tier_unlock` metric: first-ever terminal-tier unlock as a percentage of actual runtime, with a full penalty for missing unlocks. Starting ownership counts as zero; prestige never restarts the clock. Defaults leave its weight zero for backwards compatibility.

Repeat the same one-seed search with equal weights for all three metrics and a final-tier unlock target of 70%-85% of runtime, penalty distance 25 percentage points. The new winner again scores **1.000**, stopping on Target match after 15 generations in 0.154 seconds. Under this same three-metric profile, the previous winner scores **0.7863**.

| Tier | First unlock | Completed-era duration |
|---|---:|---:|
| Students | 0:06 | 28 s |
| Classrooms | 0:34 | 66 s |
| Schools | 1:40 | 142 s |
| Universities | 4:02 | 212 s |
| States | **7:34** | Terminal |

States unlock at 75.67% of runtime, inside the requested band. Completed-era expected durations are 26.713/56.097/117.803/247.387 seconds; actual durations are 104.8%/117.7%/120.5%/85.7% of those targets. The largest era-relative gap is 42.44%, below the unchanged 45% ceiling.

There are 70 purchases, with the last at 8:18; final saving is 1:42 (17% of runtime), down from 4:38. Purchases by minute are 18/11/18/5/6/9/1/1/1/0. Final balance is approximately 1,000,283 clicks and total income 9,725.06 clicks/second. The score is still range compliance, not a complete quality measurement; late clicking, burst cadence and terminal saving remain unscored.

Saved inputs, winner and full fitness are retained in session artifacts `academy-unlock-search-results.json` and `academy-unlock-search`. Focused fitness, profile-persistence and RPC tests passed on Clang and MSVC; no application saved data was modified.

## Five-minute race with prestige and milestones

Follow-up: reach a one-million wallet rather than maximize a fixed time box, with five-minute preferred completion (285-315 seconds), prestige emphasis 50 and milestone emphasis 75. Use mutation search to vary prestige, milestone and curve parameters through existing settings. Keep the explicit-era targets and terminal unlock range; add completion timing and, after observing no resets, a reset-count target of 1-3. Each search uses seed 1 and a 30-second cap, with one-second finalist optimization.

| Attempt | Completion | Resets | Fitness | Limitation |
|---|---:|---:|---:|---|
| Four equal-weight metrics, 100 passes | 287.334 s | 0 | 0.8541 | Enabled prestige unused |
| Add reset-count weight 1, 100 passes | 40.334 s | 1 | 0.5278 | Much too fast; terminal tier unreached |
| Completion weight 5, reset weight 1, up to 1,000 passes | 288.744 s | 0 | 0.9119 | Still bypasses prestige |
| Completion and reset weights 5 each, other three weights 1 | 276.888 s | 1 | 0.8113 | Era fit poor; terminal tier unreached |

The last two searches reached the wall cap after 226 passes. Scores across these differently weighted profiles are not directly comparable. The final candidate reaches a 1,010,229 wallet in **4:37**, resets at **2:05**, and makes its last purchase at **3:58**. It is a candidate for a bonus-enabled playtest, not a complete fit to all targets: progression penalty is 0.7043, the terminal tier is never unlocked (full penalty), and the largest gap is 53.81% of expected era duration versus a 45% ceiling.

Milestone rules are present: per-generator income multipliers of 2.525 and all-generator multipliers of 2 at counts 5, 10, 25, 50 and 100. Merely enabling prestige does not make the fastest route use it. Explicit reset-count weighting helps, but satisfying both resetting and all-tier pacing is harder than the no-bonus transfer. No code/default/profile changes were made for these searches and no new playlist entries were added. Inputs and results for all attempts remain in session artifacts `academy-prestige-search-results.json`, `academy-prestige-required-search-results.json`, `academy-prestige-timed-search-results.json`, and `academy-prestige-balanced-search-results.json`.
