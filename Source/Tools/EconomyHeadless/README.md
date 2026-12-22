# Economy headless RPC

`EconomyHeadless` reads one JSON-RPC 2.0 message per line from standard input and writes one response per line to standard output. Notifications have no response; diagnostics go to standard error. Keep the process running to retain the current session. End input to exit; unsaved edits are discarded.

Paths are UTF-8 strings. Open an existing economy by path or create a new unsaved economy. `economy.inspect` returns the current data and session status. Changes stay in memory until `economy.save` or `economy.save_as`. Opening, creating, or closing a session with unsaved edits requires `force: true`. `save_as` refuses an existing path unless `overwrite: true`; successful Save As changes the session's save target.

`economy.duplicate` accepts a source path and an optional destination path. If the source identifies the active session file, it copies the current session including unsaved edits; otherwise it copies the saved source file. The duplicate is saved without changing the session or its dirty state. With no destination, an unused `Copy`, `Copy (1)`, and so on is chosen; existing destinations are never overwritten. For a new unsaved session, use Save As before duplicating it.

All methods take named parameters. Optional parameters are marked `?`:

- `economy.new(name, force?)`, `economy.open(path, force?)`, `economy.close(force?)`, `economy.inspect()`, `economy.set_name(name)`, `economy.save()`, `economy.save_as(path, overwrite?)`, `economy.duplicate(source, destination?)`
- `generator.add(name)`, `generator.remove(generator)`, `generator.rename(generator, value)`, `generator.set_output(generator, value)`, `generator.set_income(generator, value)`, `generator.set_interval(generator, milliseconds)`, `generator.set_interval_curve(generator, value)`
- `cost.add(generator, resource, curve?)`, `cost.remove(generator, resource)`, `cost.rename(generator, resource, value)`, `cost.set_curve(generator, resource, value)`
- `curve_threshold.add(generator, curve, resource?, count, multiplier)`, `curve_threshold.set(generator, curve, resource?, index, count, multiplier)`, `curve_threshold.remove(generator, curve, resource?, index)`.
- Legacy operations: `threshold.add(generator, count, income_multiplier, speed_multiplier)`, `threshold.set(generator, index, count, income_multiplier, speed_multiplier)`, `threshold.remove(generator, index)`.

`curve` is `income`, `interval`, or `cost`; cost curves require `resource`. Threshold indices are zero-based. The interval curve multiplies the base payout interval. `economy.inspect` includes `income_curve`, `interval_curve`, and `cost_curves`, each with an expression and thresholds. Existing fields and legacy threshold methods remain available.

Example requests, each on one line:

```json
{"jsonrpc":"2.0","id":1,"method":"economy.new","params":{"name":"Example"}}
{"jsonrpc":"2.0","id":2,"method":"generator.add","params":{"name":"Farm"}}
{"jsonrpc":"2.0","id":3,"method":"generator.set_output","params":{"generator":"Farm","value":"food"}}
{"jsonrpc":"2.0","id":4,"method":"economy.save_as","params":{"path":"C:\\Economies\\example.txt"}}
```

## Scenarios and simulation

An economy's variations are independent snapshots at `root\<economy_id>\variations\<variation_id>\economy.txt`, with their own scenarios and runs beneath that directory. `economy.variations.list(root, economy_id)` returns `variations`, each with `variation_id`, `name`, and `error`; `scenario.create`, `simulation.run`, `fitness.evaluate`, and `generation.run` accept optional `variation_id` to select one instead of the original. Editing the original invalidates only its own scenarios, not its variations.

`scenario.create(root, economy_id, name, inputs)` creates a new saved scenario from `root\\economy_<economy_id>.txt`, returning `scenario_id` without replacing any existing scenario. Inputs require `goal` (`time_limit`, `resource_balance`, or `resource_income`), `targets` (resource-to-amount object), and `generators` (array in economy order, each with optional `count` and `payout_elapsed_seconds`, defaulting to zero). Optional fields are `balances`, `time_limit_seconds` (60), `max_actions` (1,000), `max_events` (100,000), `strategy` (`greedy`), `seed` (0), and `lookahead_depth` (1).

`simulation.run(root, economy_id, scenario_id, strategy?, seed?, lookahead_depth?)` synchronously runs the saved scenario and saves the result, returning `run_id`, `stop`, `elapsed_seconds`, and `purchase_count`. Only strategy settings can be overridden; the economy snapshot and scenario objective remain unchanged. Incomplete runs are saved with their actual stop reason and cannot receive a fitness score; resource-balance goals measure the final wallet balance, not lifetime production. Neither method modifies the open economy session.

`examples\New-TreeEconomy.ps1` uses RPC to save a new resource-tree economy and a verified greedy baseline without replacing existing saves; `-Layers 3`, `4`, or `5` selects 7, 15, or 31 generators (default 5), and `-Root`/`-Executable` override the save directory/headless executable. Each parent costs its children's resources, upper levels also compete for shared leaf resources, leaves can reinvest their own output, and one producer per leaf starts the scenario targeting 100 units of root resource `G01`.

## Growth and fitness

These methods use the same analysis code and saved profiles as the desktop tool and need no open economy session. They do not modify the active economy; apply generated expressions with the existing curve-editing methods.

- `growth.generate(curve)` returns curve parameters plus `expression`. Curve fields are `family`, `scale`, `offset`, `degree`, `base`, `power`, and `shift`; omitted fields use the desktop model defaults. Families are `constant`, `logarithmic`, `fractional_power`, `linear`, `polynomial`, and `exponential`.
- `growth.shuffle(pacing?, seed?, left_family?, right_family?)` returns `left`, `right`, and `seed`. Pacing fields/defaults are `horizon: 100`, `turnaround_percent: 27.5`, `initial_wait: 10`, `minimum_wait: 0.5`, and `baseline_income: 1`. Families default to polynomial income and exponential cost. Seed defaults to 0; identical inputs reproduce the same pair.
- `growth.sample(left, right, horizon?, baseline_income?)` returns `samples`, each with one-based `purchase` and wait `seconds`, using cost / (baseline income + total income). Defaults are 100 purchases and baseline income 1; horizons above 501 are sampled at at most 501 points, including endpoints.
- `fitness.defaults()` returns targets; `fitness.profiles.list(path)` returns a `profiles` object keyed by name; `fitness.profiles.save(path, name, targets, overwrite?)` adds a profile, requiring `overwrite: true` to replace an existing name. Paths identify the same profile JSON store used by the desktop tool; a missing file lists no profiles, but malformed files are never silently replaced.
- `fitness.evaluate(root, economy_id, scenario_id, run_id, targets?, profiles_path?, profile?)` scores a saved desktop run. `root` is the economies directory; IDs identify `root\<economy_id>\<scenario_id>\runs\run_<run_id>.json`. Supply inline `targets`, or both `profiles_path` and `profile`, or neither for defaults. The fastest completed linked optimization (or its source) is found automatically, exactly as in the UI; unavailable optimization gain is omitted and its weight excluded without changing the saved profile.

Targets contain all four keys: `purchase_wait`, `streak_length`, `completion_time`, and `optimization_gain`. Each has `minimum`, `maximum`, `weight`, and `penalty_distance`. Fitness returns `score`, `metrics`, objective facts, `purchase_count`, nullable `comparison_run_id`, and `unreadable_runs` with errors for other saved runs that could not be loaded. Metrics contain `average`, `minimum`, `maximum`, `penalty`, `weight_fraction`, and `contribution`; singleton extrema are null, and contributions sum to the score. Incomplete or invalid selected runs return an error, never a score.

```json
{"jsonrpc":"2.0","id":10,"method":"growth.shuffle","params":{"seed":42,"pacing":{"horizon":100,"initial_wait":10,"minimum_wait":0.5}}}
{"jsonrpc":"2.0","id":11,"method":"fitness.defaults"}
{"jsonrpc":"2.0","id":12,"method":"fitness.evaluate","params":{"root":"C:\\Economies","economy_id":1,"scenario_id":1,"run_id":1}}
```

## Economy generation

`generation.run(root, economy_id, scenario_id, settings?, targets?, profiles_path?, profile?)` synchronously searches magnitude variations of a saved scenario, using inline targets, a named saved profile, or defaults exactly as `fitness.evaluate` does. It returns `baseline_score`, `stop`, `workers` (effective CPU budget), `passes`, `evaluated`, `optimizer_evaluations`, `optimizer_completed_passes` (both include the original and all finalized candidates), `rejected`, `last_rejection`, and ranked `candidates`, each containing the parent `economy_id`, new `variation_id`, `scenario_id`, `source_run_id`, `optimized_run_id`, `score`, `magnitudes`, and `save_error`; check every `save_error` before treating a candidate as fully saved.

Settings/defaults: `seed: 0`, `starts: 4`, `variations: 8` per start/pass, `keep: 5`, `finalists: 4` across all starts/pass, `mutation_percent: 10`, `vary_income: false` (otherwise cost and income), `distinct: true`, `strategy: "greedy"`, `lookahead_depth: 1`, `max_passes: 50`, `stalled_passes: 10`, `search_seconds: 60`, `optimizer_passes: 5`, `optimizer_seconds: 15` per finalist, and `optimizer: "hill_climb"` (or `"forward_pass"`). Counts must be positive; each time budget must be positive and at most 86,400 seconds. `workers: 0` (default) automatically uses available logical processors minus one, with a minimum of one; positive values are capped to available processors, and `workers: 1` is sequential. Screening variations run concurrently; finalists split the same budget with their purchase-sequence optimizers, rather than multiplying independent thread pools.

The hill-climb optimizer accepts one globally best deletion, replacement, or insertion per pass; the forward optimizer accepts the best edit at each original purchase position before continuing, skips newly inserted purchases, and tests the tail once. Both reuse prefix checkpoints and share the same scoring, pass/time limits, and worker budget; a forward sweep checks linearly many positions but replays suffixes, so total simulation work need not be linear. Optimized runs retain the selected method and requested pass limit; older saved runs load as hill climb with no recorded pass limit.

The first pass seeds all magnitude dimensions over three times the log mutation range; later passes mutate one multiplier around each start's best result, preserving curve shapes, thresholds, payout intervals, and resource/cost links. Screening excludes optimization gain; final scoring includes it for resource objectives using linked runs, and the original gets the same optimizer budget for comparison. Similar retained candidates differ by less than a factor of 1.02 in every magnitude; disable `distinct` to reject exact duplicates only. Magnitudes are ordered by generator, optional income first, then costs in resource-name order. Proposals and tied results are reduced in seeded order regardless of worker completion order. A seed reproduces a pass-limited search across worker counts when wall-clock limits do not bind; per-finalist wall-clock limits can yield different optimization quality as workers change. Time limits are cooperative, and saving occurs after search. Candidates may score below the original and are saved as new variations under the source's parent economy without changing existing snapshots, scenarios, or runs. Generation from a variation creates siblings, not nested variations.

```json
{"jsonrpc":"2.0","id":20,"method":"generation.run","params":{"root":"C:\\Economies","economy_id":4,"scenario_id":1,"profiles_path":"C:\\fitness_profiles.json","profile":"Ten Minute Sprint","settings":{"seed":42,"keep":3,"max_passes":5,"search_seconds":10}}}
```

Requests and responses use JSON-RPC 2.0; errors contain a code and message. Use IDs for operations whose success must be observed. Notification errors cannot be returned by JSON-RPC.
