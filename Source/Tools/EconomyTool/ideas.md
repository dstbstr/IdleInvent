# Economy Tool Ideas

The Growth curves tab compares constant, logarithmic, fractional-power, linear, polynomial, and exponential expressions without modifying an economy. Shuffle both targets an initial wait and minimum wait at a turnaround percentage of the purchase horizon, with waits decreasing before it and increasing afterward; it requires rising income and a faster-growing cost family. Initial curves use the same shuffle; manual edits do not preserve pacing targets.

Purchase pacing treats the left curve as total income/sec and the right as next-purchase cost at the number already owned, buying immediately from an empty balance. Baseline income is included in generation, and targets never impose a cooldown; horizons above 501 purchases are sampled.

The Fitness tab saves named, economy-independent profiles of target ranges and weights for purchase waits, same-generator streaks, completion time, and automatically discovered optimization gain against a linked source/hill-climb run (the fastest linked result is used when several exist). Profiles can be edited without runs; scenarios still define objectives and resource targets. New optimizations preserve source traces; legacy human runs can be linked through their recorded session, but legacy AI runs without provenance are not guessed. Penalties are zero inside each range and reach 0.5 at the configured distance outside it; the table shows observed averages and extrema plus weighted contributions summing to fitness, with wait/streak penalties evaluated per interval/streak rather than from their means. The radar chart shows unweighted strengths (one minus penalty) for enabled metrics, not weighted contributions or an area-based score.

The Generation tab runs magnitude-only multi-start search against the selected scenario and a saved fitness profile, screening variations before equally budgeted purchase-sequence optimization and rescoring. Variations and purchase optimizers share one configurable CPU worker budget. Retained alternatives become playable variations under their parent economy, with independent snapshots, copied scenarios, and linked source/optimized runs; cancellation keeps completed candidates, while the original economy stays unchanged.

Purchase optimization offers full best-neighbor hill climbing and forward sweeps that accept the best edit at each original purchase position before continuing. Results can run one or a configurable number of forward passes (zero runs until convergence); generation applies its existing pass/time limits to either optimizer. Saved runs identify the method and preserve source provenance for fitness comparisons.

Rough order for future experiments:

- Extend economy variations to structured curve shape parameters.
- Refine pacing fitness targets using generated candidates and subjective playtests.
- Compare forward sweeps and best-neighbor search across more starting sequences with the same total time budget.
- Explore other optimizers, such as A* and particle swarm optimization.
- Build a Revolution Idle-inspired economy where generators produce earlier generators.
- Add clicker mechanics, with a configurable click rate for AI strategies.
- Add adjustable time speed during human runs for faster subjective playtesting.
- Add probabilities and random events.
- Add unlocks and upgrades.
- Add prestige mechanics.
- Explore human competitions and leaderboards using recorded purchase sequences.
