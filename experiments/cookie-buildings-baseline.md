# Cookie Clicker buildings-only reference

## Purpose and sources

Use an established game's base building curves to diagnose our fitness preferences, not to reproduce Cookie Clicker or claim that its stripped-down economy is independently validated as fun.

Sources retrieved 2026-12-31:

- [Buildings](https://cookieclicker.wiki.gg/wiki/Buildings): twenty buildings, base cookies per second, and undiscounted prices increasing by 15% per owned building.
- [Ascension guide](https://cookieclicker.wiki.gg/wiki/Ascension_guide): recommends 365 prestige levels and 48.627 quintillion lifetime cookies for the first ascension. This is a recommended milestone, not the minimum eligibility for ascension.

## Method

One deterministic ten-hour Extended Opportunist run through EconomyHeadless RPC, using native money units, zero starting buildings/balance, twenty buildings, one-second payouts, and fixed clicking of one cookie per click at three clicks per second. No upgrades, synergies, milestones, prestige, golden cookies, discounts or parameter search. Costs use `base * 1.15 ^ owned` without the original game's upward integer rounding. The simulator's fixed click rate and discrete payouts also differ from the original game.

Fitness uses the current ten-hour Most Balance design targets with Post-opening and Final-third click-share scoring disabled: Final wait 10%-25% (weight 3), longest forced wait 20-30 seconds (2), maximum wait 0-180 seconds (3), purchase rate 1-10 per minute (3), progression phases 45%-155% of equal duration (1.5), opening click share 35%-100% (1), and opening cost 1-1,000 (6). Penalty distances match Design Economy. The otherwise ignored timed target is set to the observed final balance solely to prevent the OpeningCost metric from virtually rescaling this reference. No actual money rescaling or purchase optimization occurs.

Based on `ab84b37` plus the uncommitted PSO/fitness-label changes; `clang-profile`. Simulation RPC wall time was approximately 0.27 seconds. Experiment data stayed outside the user's saved economy directory.

## Results

| Measurement | Result |
|---|---:|
| Simulated duration | 10 hours |
| Buildings bought | 186 |
| Highest building reached | Wizard Tower, tier 8 of 20 |
| Final balance | 3.280 billion cookies |
| Final building production | 260,061.2 cookies/second |
| Lifetime cookies, balance plus purchase spending | Approximately 5.158 billion |
| Last purchase | 6.497 hours |
| Final saving stretch | 3.503 hours (35.03% of runtime) |
| Longest inter-purchase gap | 50.42 minutes |
| Fitness | 0.6852 |

Counts: Cursor 32, Grandma 35, Farm 33, Mine 28, Factory 24, Bank 19, Temple 12, Wizard Tower 3; all later buildings zero. The next tier, Shipment, has a base price of 5.1 billion, greater than the final wallet. Lifetime cookies remain about 9.4 billion times below the guide's recommended first-ascension total.

| Fitness component | Measurement | Penalty |
|---|---:|---:|
| Opening cost | 15 cookies | 0 |
| Opening click share | 100% | 0 |
| Longest forced wait | 5 seconds | 0.0204 |
| Final saving stretch | 35.03% | 0.4007 |
| Progression consistency | Twelve unreached tiers; highly unequal reached phases | 0.4577 |
| Purchase rate | 0.477 per minute before the last purchase | 0.5768 |
| Maximum wait, after final-saving exemption | 60.18 minutes | 0.8265 |

The maximum-wait fitness measurement is not the raw longest interval: for a balance-maximizing run, it exempts the permitted 25% final saving stretch. The 3.503-hour tail minus that 2.5-hour exemption leaves 60.18 minutes, exceeding the 50.42-minute inter-purchase gap. Forced wait means nothing is affordable, not inactivity; many long gaps are strategic because cheap buildings remain affordable but do not pay back before the horizon.

## Implications

The prediction that all twenty tiers would not be reached is supported. Scoring equal progression across all available tiers penalizes this reference partly for tiers that appear designed for a much longer horizon. The one-purchase-per-minute minimum and three-minute maximum wait are also demanding for these bare curves.

Native opening prices score well, unlike our calibrated `1e60` experiments. Overall fitness remains well below one because of our pacing preferences. This is evidence to reconsider those preferences, not proof that every penalty is wrong: real Cookie Clicker includes progression-changing mechanics absent here, and the simulated player maximizes balance rather than enjoyment.

## Exploratory race to recommended first ascension

The relevant goal is **48.627 quintillion lifetime cookies**, including cookies already spent, not the current wallet. An Extended Opportunist resource-balance proxy through RPC stopped at its five-million-event limit after 57.864 simulated days, with a 7.641 quadrillion wallet. It did not complete; this is not an ascension-time result.

To obtain a tractable first estimate without changing the application, a separate continuous-production approximation used the same twenty curves and three clicks per second. At each purchase it selects the lowest `wait until affordable + price / added income`, stopping to save when that purchase would delay reaching the goal compared with stopping immediately. Lifetime cookies accumulate independently of spending. This is a local wait-plus-payback heuristic, not the Extended Opportunist implementation or an optimal route; omitting one-second payout quantization is another difference.

| Goal | Time | Purchases | Highest tier |
|---|---:|---:|---|
| Lifetime cookies reach 48.627 quintillion | 358.98 days (8,615.56 hours) | 943 | Fractal Engine, 16 of 20 |
| Wallet reaches 48.627 quintillion | 456.12 days | 850 | Fractal Engine, 16 of 20 |

The lifetime-goal route finishes with a 5.319 quintillion wallet, 3.777 trillion cookies/second, and 21 Fractal Engines; its last purchase is at day 342.68. The two goals produce different routes, so the time difference is not just a fixed savings adjustment. Cookie conservation (`lifetime = wallet + geometric purchase spending`) and the exact ending target were checked numerically.

Treat roughly one year as a buildings-only heuristic estimate, not a prediction for actual Cookie Clicker or a minimum completion time. Real upgrades and other omitted mechanics dramatically change production. Inputs, saved RPC evidence and approximation results are retained in session artifacts as `cookie-baseline-results.json`, `cookie-prestige-results.json`, and `cookie-lifetime-results.json`.

## Era pacing in the lifetime-goal approximation

Define an era as the interval from unlocking a new highest building to unlocking the next highest building. Count all purchases during it, including lower-tier purchases and the initial unlock, but not the next era's unlock. The opening lasts 33.33 seconds; Grandma is bought first, so there is no Cursor era. The final Fractal Engine era ends at the lifetime goal, not another unlock, and is excluded from the era-growth fit.

| Era | Duration (hours) | Ratio to previous | Purchases/hour | Longest gap (% of era) |
|---|---:|---:|---:|---:|
| Grandma | 0.071 | — | 140.92 | 45.8 |
| Farm | 0.147 | 2.07 | 108.77 | 29.1 |
| Mine | 0.252 | 1.71 | 87.30 | 28.7 |
| Factory | 0.471 | 1.87 | 59.44 | 28.9 |
| Bank | 1.079 | 2.29 | 38.01 | 29.2 |
| Temple | 2.927 | 2.71 | 19.13 | 28.7 |
| Wizard Tower | 8.168 | 2.79 | 7.35 | 27.8 |
| Shipment | 20.079 | 2.46 | 2.99 | 31.6 |
| Alchemy Lab | 46.300 | 2.31 | 1.32 | 33.4 |
| Portal | 109.105 | 2.36 | 0.60 | 29.8 |
| Time Machine | 212.864 | 1.95 | 0.27 | 31.8 |
| Antimatter Condenser | 407.696 | 1.92 | 0.15 | 31.7 |
| Prism | 751.034 | 1.84 | 0.08 | 32.3 |
| Chancemaker | 1,304.015 | 1.74 | 0.05 | 31.2 |
| Fractal Engine (terminal) | 5,751.343 | — | 0.05 | 6.8 |

A least-squares fit of log duration against building index across completed eras gives a **2.22x duration multiplier per tier**, with log-space R-squared 0.995. Individual multipliers vary from 1.71x to 2.79x: doubling is a useful first approximation, not a universal rule.

Activity is clustered rather than evenly spaced. Using a one-minute gap to separate purchase sessions, Wizard Tower through Chancemaker have 21-27 sessions per era, with approximately 2.3-2.9 purchases per session. Median raw purchase gaps remain seconds because buying cheap lower tiers produces quick follow-up purchases; the median therefore hides the multi-hour or multi-day gaps between bursts. This fixed one-minute session definition is descriptive, not a proposed fitness threshold.

From Bank through Chancemaker, there are **8-10 gaps longer than 5% of the era**, together occupying approximately **88%-94% of its duration**. The longest gap is the final saving stretch before the next unlock and occupies about 28%-33% of the era. Thus the major waits grow mainly in absolute length with era duration, rather than continually multiplying in number.

The more specific hypothesis of strongest activity immediately after unlocking is not supported by this heuristic: completed eras contain 158 purchases in their first quarters versus 265 in their second and 261 in their third, and none in their final quarters. For example Wizard Tower's quarters contain 16/29/15/0 purchases. Activity often intensifies in the middle, then stops for the next-tier saving stretch. These are purchase-free intervals despite continued automatic clicking, not measurements of player absence or nothing being affordable.

This suggests testing growing era-duration targets and era-relative major-gap targets separately from within-burst purchase frequency. Do not transplant this particular route's 30% saving tail or fitted multiplier directly into fitness without testing other economies and player policies. Raw actions and derived metrics are in session artifacts `cookie-lifetime-results.json` and `cookie-eras-results.json`.

## Two-metric fitness calibration

Implemented an opt-in explicit-era mode and expected-era maximum-wait unit in the application scorer, RPC and saved profiles. Existing profiles and Design Economy defaults remain unchanged. This calibration gives equal weight to the two metrics and disables every other metric:

- Progression: Grandma through Chancemaker (`first_tier: 1`, `era_count: 14`), growth 2.1, duration range 75%-125% of expected, penalty distance 50 percentage points.
- Maximum wait: range 0%-45% of expected era duration, penalty distance 25 percentage points.

Expected durations normalize over the observed selected era span, excluding the opening and terminal push. First-ever unlocks span all prestige cycles; missing ending-tier unlocks receive full progression penalty. The maximum gap includes waiting for the next unlock and resets count as activity; opening and terminal waits are excluded from this metric. Thus this is a pacing fit, not a complete game-quality or completion-speed objective.

The continuous approximation's action trace was imported into an explicitly labelled analysis scenario and scored through `fitness.evaluate`. It was not rerun or validated as a discrete simulator route; sparse resource samples are for file compatibility, and only the two action-based metrics are used.

| Growth | Fitness | Era penalty | Largest gap (% of expected era) |
|---|---:|---:|---:|
| 1.0 | 0.2878 | 0.5640 | 199.13 |
| 1.5 | 0.8051 | 0.3898 | 42.53 |
| 2.0 | 0.9119 | 0.1762 | 37.75 |
| 2.1 | **0.9530** | **0.0940** | **42.21** |
| 2.22 | 0.6945 | 0.1581 | 65.70 |
| 2.3 | 0.4933 | 0.3214 | 101.20 |
| 2.5 | 0.2392 | 0.6170 | 281.85 |

The log-linear duration fit's 2.22 is not the best normalized geometric target: normalizing the full span gives the largest eras substantial leverage. Growth 2.1 is a promising calibration, not a proven optimum; the 45% wait ceiling was selected after seeing this reference, so 0.953 is an in-sample fit rather than independent validation.

Uniformly scaling the same trace to ten hours gives 0.9530 and to five minutes gives 0.9538. Small differences come from millisecond timestamp rounding, especially early eras compressed below a millisecond. This checks the metric's scale behavior, not whether a rescaled playable economy preserves that route. Actual shorter-game simulations and Click Academy transfer remain untested.

The reproducible profile and scoring sweep are retained in session artifacts `cookie-era-profiles.json` and `cookie-era-fitness-results.json`. Source tests cover prestige rebuilding, missing/skipped tiers, decreasing growth, uniform scaling and profile persistence on Clang and MSVC.
