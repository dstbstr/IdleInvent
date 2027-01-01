# Economy experiments

These are research notes, not claims of globally optimal play or verified measures of fun. Each report records a hypothesis, method, results and conclusions, and links to available evidence. Earlier studies were reconstructed from contemporaneous results and notes; details not preserved are identified rather than guessed.

| Study | Subject |
|---|---|
| [Ten-minute Click Academy era transfer](academy-era-transfer.md) | Cookie two-metric pacing profile applied to a short five-tier PSO search |
| [Cookie Clicker buildings-only reference](cookie-buildings-baseline.md) | Native twenty-building curves over ten hours, diagnosing pacing fitness without upgrades or rescaling |
| [Simplified ten-hour PSO pilot](pso-ten-hour.md) | Magnitude-only swarm versus mutation with no milestones, with and without fixed prestige |
| [Strategy ranking by feature](strategy-ranking.md) | Cheap screening versus a stronger reference across eight configurations |
| [Repeatable Opportunist comparison](opportunist-recheck.md) | Parallel, matched reruns against frozen reference measurements |
| [Opportunist prestige threshold](prestige-threshold.md) | Experimental reset rule and ranking/runtime tradeoff |
| [Opportunist milestone credit](milestone-credit.md) | Milestone-proximity credit alone and combined with prestige |
| [Opportunist milestone bundles](milestone-bundles.md) | Approximate bundle payback and runtime versus frozen rankings |
| [Global and click milestone bundles](extended-bundle-comparison.md) | Matched unoptimized completion time and fitness with synthetic thresholds |
| [Optimizing extended bundle starts](extended-optimized-starts.md) | ForwardPass outcomes and compute cost for global and click bundle starts |
| [Deferred generation optimization](deferred-optimization.md) | Equal-budget generation comparison and common candidate reevaluation |
| [Bundle and prestige traces](bundle-trace-analysis.md) | Purchase sequences and fitness changes behind ranking differences |
| [Optimizing different starts](optimized-starts.md) | ForwardPass outcomes from prestige and milestone-bundle starting paths |
| [Hill Climbing from different starts](hill-climbing-starts.md) | Best-neighbor outcomes from the same starting paths |
| [Candidate diversity](candidate-diversity.md) | Playthrough distance between saved variations |
| [Late click share](late-click-share.md) | Keeping clicking relevant late in designed economies |
| [Finalist batch widths](finalist-throughput.md) | Generation throughput and fitness at 4, 8, 16 and 32 finalists |
| [Search scaling and long-run pacing](scaling.md) | What makes evaluations slow, and opening long designs with small numbers |
| [Comparing purchase optimizers](purchase-optimizers.md) | Hill climb, forward pass and grouped pass at equal time, and what made replays slow |
| [Closing the Opportunist gap](opportunist-gap.md) | Why optimized play beat the screening strategy, and fixing its prestige resets |
| [Curve evaluation](curve-evaluation.md) | Click caching, literal caching and scalar evaluation |
| [Search strategies](search-strategies.md) | Hybrid, optimizers, A*, milestones and prestige |
| [Pacing and playtests](pacing-playtests.md) | Fitness calibration and generated economy variants |

For new experiments, record the hypothesis; the data, settings, code revision and machine where relevant; the method and timing definitions; results, failures and limitations; and conclusions. Link raw results and inputs when available. Preserve failed runs and distinguish simulated time, wall time, process CPU time and accumulated task time. Do not copy participant identities, private notes, credentials or machine-specific data paths into the repository.

Files in `raw` are historical evidence rather than a maintained test suite. Some older experiments used saved local economies and temporary runners whose full inputs or implementations are no longer available. Selected feedback and request files are sanitized: participant identifiers, free-text feedback and local data-root paths were removed.
