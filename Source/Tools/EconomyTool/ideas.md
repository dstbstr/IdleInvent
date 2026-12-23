# Economy Tool Ideas

The desktop tool restores its last economy, variation, scenario, and tab from `EconomyTool\ui_state.json` in the application data directory, updating the file when those selections change. Missing selections fall back to their nearest available parent; unfinished edits and active playthroughs are not restored.

The Growth curves tab compares component-built or hand-written expressions without modifying an economy. Custom equation mode starts from the generated expression; switching back restores component values, and component coefficients can be explicitly rounded to three decimal places. Shuffle both targets an initial wait and minimum wait at a turnaround percentage of the purchase horizon, with waits decreasing before it and increasing afterward; it requires rising income and a faster-growing cost family. Initial curves use the same shuffle; manual edits and rounding do not preserve pacing targets.

Purchase pacing treats the left curve as total income/sec and the right as next-purchase cost at the number already owned, buying immediately from an empty balance. Baseline income is included in generation, and targets never impose a cooldown; horizons above 501 purchases are sampled.

During human play, generator costs show the next purchase's change in total average income per resource, accounting for payout intervals, thresholds, and cross-generator effects rather than payout timing.

The Results objective plot hides the time-limit marker by default to keep long scenario limits from flattening short runs; its legend entry toggles visibility.

The Fitness tab saves named, economy-independent profiles of target ranges and weights for purchase waits, same-generator streaks, completion time, final idle wait, and automatically discovered optimization gain against a linked source/hill-climb run (the fastest linked result is used when several exist). Final wait can use seconds or a percentage of actual runtime; purchase waits include the opening wait but exclude this final tail, and legacy profiles leave final-wait scoring disabled. Waits and streaks can instead target expression curves at one-based purchase number (streaks use their first purchase), scored by RMS relative error with penalty distance in percent and target/actual plots. Profiles can be edited without runs; scenarios still define objectives and resource targets. New optimizations preserve source traces; legacy human runs can be linked through their recorded session, but legacy AI runs without provenance are not guessed. Penalties are zero inside each range and reach 0.5 at the configured distance outside it; the table shows observed averages and extrema plus weighted contributions summing to fitness, with wait/streak penalties evaluated per interval/streak rather than from their means. The radar chart shows unweighted strengths (one minus penalty) for enabled metrics, not weighted contributions or an area-based score.

The Generation tab runs multi-start search against the selected scenario and a saved fitness profile, screening variations before equally budgeted purchase-sequence optimization and rescoring. Named search presets save breadth, evaluation, budget, and mutation size behind an optional editor; the seed and independent Income, Costs, and Payout intervals selections remain per experiment. Selected income/cost curves vary in magnitude and optionally shape; interval mutation changes base intervals without compensating payout amounts, while interval curves and thresholds stay fixed. Finalists, mutation parents, and retained alternatives exclude identical purchase sequences with identical purchase/completion times and stop reasons, without fuzzy parameter filtering; unfilled parent slots explore fresh broad starts. Variations and purchase optimizers share one configurable CPU worker budget. By default one candidate is saved, named for its mutation scope and variation ID, with an independent snapshot, copied scenario, and linked source/optimized runs; cancellation keeps completed candidates, while the original economy stays unchanged.

Purchase optimization offers best-neighbor hill climbing and forward sweeps, with optional seeded restarts from 2-4 random edits to the best sequence after local convergence. Generation defaults to four restarts within shared pass/time limits; manual optimization defaults to none, and Results can limit forward passes (zero runs until convergence and restart exhaustion). Saved runs retain the best result, method, restart metadata, and source provenance for fitness comparisons.

Hybrid play compares stopping and up to three planned purchases followed by an Opportunist rollout, replanning after each purchase. It targets stronger play in single-resource balance scenarios rather than human-like behavior; compare planning depths and optimizer starting sequences under explicit compute budgets.

A* 2-choice searches earliest-affordable purchase paths using an optimistic separate-wallet economy, with fixed mixed payout intervals supported and 5-second / 100,000-node limits including Opportunist initialization. After an unrestricted first purchase, it searches last/next-tier purchases and retains the best found path without claiming global optimality.

The engine's `AStarExecution::Neighbors` defaults to last/next tier (2); previous/last/next tier (3) and unrestricted search (0) remain available for experiments. Restricted searches retain the unrestricted Opportunist incumbent and include the last purchase in state identity; their frontier bounds concern only the restricted search.

Rough order for future experiments:

- Explore bounded-player strategies with configurable planning horizons and waiting tolerances, validating their behavior against playtests.
- Add independently selectable threshold variations.
- Refine pacing fitness targets using generated candidates and subjective playtests.
- Compare forward sweeps and best-neighbor search across more starting sequences with the same total time budget.
- Refine A* bounds and state dominance, and explore particle swarm optimization.
- Build a Revolution Idle-inspired economy where generators produce earlier generators.
- Add clicker mechanics, with a configurable click rate for AI strategies.
- Add adjustable time speed during human runs for faster subjective playtesting.
- Add probabilities and random events.
- Add unlocks and upgrades.
- Add prestige mechanics.
- Explore human competitions and leaderboards using recorded purchase sequences.
