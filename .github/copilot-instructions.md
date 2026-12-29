# Copilot Instructions

Project-specific additions to the user's global agent instructions.

## Working Style

- Work in the existing workspace, normally on `main`; avoid worktrees and unnecessary branches, and prefer merges over rebases.
- When a task changes the app, close it if needed to relink. Launch it after visual changes, not after experiment or RPC-only work.
- Keep `Source\Tools\EconomyTool\ideas.md` current: add ideas raised outside the current task, and remove completed ones before committing.

## Build and Test

- CMake presets use Ninja, so configure and build from a `vcvars64` shell with Visual Studio's CMake; Clang builds also need its `VC\Tools\Llvm\x64\bin` on `PATH`.
- Build with `msvc-debug` and `clang-profile`, and stop if a build fails so stale binaries are never run.
- Favor `static_assert` for compile-time tests and a small set of high-value, nonredundant GTest cases. Select broader tests based on changed libraries and relevant downstream dependents.

## Experiments

- Run economy experiments through `EconomyHeadless` RPC, limiting searches to 30 seconds unless longer searches are the subject.
- Don't modify saved data in `%LOCALAPPDATA%\Durandal\EconomyTool` unless asked; experiment on temporary copies.
- `experiments` holds work that might reach the thesis, such as data behind a graph or table, especially from long runs; skip fine-tuning. Record hypothesis, method, conclusions, and links to available raw results.

## Design and Code Style

- In performance-critical code, generally prefer templates over virtual methods, and avoid excessive per-frame allocations.
- Use `std::optional` or `std::expected` for recoverable outcomes where appropriate; paired `TryFoo` and fail-fast `Foo` methods are acceptable.
- Retries in C++ code are expected to be rare.
- Reserve warning/error logs for crashes or genuinely anomalous conditions; keep info/debug logs temporary or logged exactly once.
- Prefer readable, simple coordinate arithmetic over defensive handling of impractically extreme INT_MIN/billion-cell cases unless real requirements justify it.
- Prefer unqualified `size_t` and a `T` prefix for template parameters, including non-type parameters such as `TWidth`; `T` means 'Template'. Generally avoid const for local variables; prefer const for parameters and member functions.

## Project Guidelines

- Sample apps should follow the same UI conventions as the other games: a Ui module with Screens, a landing page, and screen navigation rather than a single inline render function.
- For exploratory samples, unusual parameter combinations may produce unusual visuals as long as they do not crash.
- IdleInvent is primarily focused on mobile applications, so desktop window-resize handling is generally not a priority.