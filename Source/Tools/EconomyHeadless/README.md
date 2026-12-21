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

Requests and responses use JSON-RPC 2.0; errors contain a code and message. Use IDs for operations whose success must be observed. Notification errors cannot be returned by JSON-RPC.
