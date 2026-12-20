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

Requests and responses use JSON-RPC 2.0; errors contain a code and message. Use IDs for operations whose success must be observed. Notification errors cannot be returned by JSON-RPC.
