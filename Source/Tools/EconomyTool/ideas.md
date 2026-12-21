# Economy Tool Ideas

The Growth curves tab compares constant, logarithmic, fractional-power, linear, polynomial, and exponential expressions without modifying an economy. Shuffle both targets an initial wait and minimum wait at a turnaround percentage of the purchase horizon, with waits decreasing before it and increasing afterward; it requires rising income and a faster-growing cost family. Initial curves use the same shuffle; manual edits do not preserve pacing targets.

Purchase pacing treats the left curve as total income/sec and the right as next-purchase cost at the number already owned, buying immediately from an empty balance. Baseline income is included in generation, and targets never impose a cooldown; horizons above 501 purchases are sampled.

Rough order for future experiments:

- Generate economies by varying generator curves and parameters.
- Define a pacing fitness function; screen candidates with a fast strategy before optimizing promising economies.
- Test a forward-biased hill climber against the full-pass search, comparing solution quality and runtime across many starting sequences with the same total time budget.
- Explore other optimizers, such as A* and particle swarm optimization.
- Build a Revolution Idle-inspired economy where generators produce earlier generators.
- Add clicker mechanics, with a configurable click rate for AI strategies.
- Add probabilities and random events.
- Add unlocks and upgrades.
- Add prestige mechanics.
- Explore human competitions and leaderboards using recorded purchase sequences.
