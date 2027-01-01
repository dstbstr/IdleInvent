# Economy Tool Ideas

Open experiments and features:

- Explore continuous prestige points, configurable prestige benefits, and single-run versus lifetime-earned eligibility.
- Extend time-boxed and income objectives (supported by Extended Opportunist and Design Economy) to plain Opportunist, Hybrid and Prestige Cycles.
- Compare progression-phase balance and maximum-wait fitness against subjective playtests.
- Compare first-ever era growth and era-relative waits across game lengths and prestige policies; revisit burst-aware purchase pacing and overnight idle play separately.
- Explore bounded-player strategies with configurable waiting tolerances, validating their behavior against playtests.
- Score each candidate with several strategies representing different play styles, and show and target the ranges (play time, longest wait, prestige count) instead of a single path. Today screening scores (Opportunist) and final scores (after the speed-only optimizer) can differ widely.
- Compare forward sweeps and best-neighbor search across more starting sequences with the same total time budget.
- Extend the magnitude-only particle swarm pilot to continuous prestige/interval parameters; compare stalled/crowded-particle restarts and better handling of rejected designs before scaling to long games.
- Revisit A* bounds and state dominance for compatible economies.
- Build a Revolution Idle-inspired economy where generators produce earlier generators.
- Make the AI click rate configurable (currently three per second).
- Add adjustable time speed during human runs for faster subjective playtesting.
- Add probabilities and random events.
- Add optional hard constraints to Design Economy, separate from fitness preferences, such as later generators paying no faster than earlier ones.
- Add unlocks and non-click upgrades, including upgrades that speed up the shared income tick.
- Explore human competitions and leaderboards using recorded purchase sequences.
- Try tournament or other population searches alongside particle swarm optimization.
- Add economy templates, including multiple resources with a complexity control.
- Vary milestone positions and density, and measure their influence.
- Simplify the desktop tabs and hide advanced features.
- Measure candidate diversity/variance by fitness function components (e.g., spread of each metric), not only playthrough distance.
