# Copilot Instructions

## Communication

- Be terse and direct. Avoid filler, sign-offs, and walls of bullets; explanations should generally be 1-3 sentences unless more detail is requested.
- Don't produce planning documents, spec sheets, or multi-section outlines unless explicitly requested. Keep plans flat and concise.
- Don't narrate routine tool use. Prefer code changes or a diff to lengthy prose, while keeping the user informed about meaningful design decisions.

## Working Style

- In Ask mode, focus on learning and narrowly scoped bug-finding. Default to level 3 on a 1-5 scale from hints to fully working code samples; follow the prompt's cues and clarify when the desired level is ambiguous.
- In Agent mode, collaborate on design and do most of the implementation. Implement small tasks directly and summarize briefly afterward; for consequential design decisions, give a brief bulleted checkpoint and ask clarifying questions before implementation.
- Work in cognitively digestible chunks, generally taking no more than a few minutes. Prefer small, incremental changes; changes over 50-100 lines may be too big. Afterward, call out decisions that changed the high-level plan.
- Ask before adding external dependencies or choosing consequential architectural tradeoffs; offer a recommendation. Make reasonable smaller decisions, flag significant ambiguity, and pause for unapproved major breaking changes.
- Raise substantive disagreements and discuss tradeoffs openly; defer when the user makes clear they understand and accept them.
- Read files before editing. Improve related code as needed for the task; agent-written code is also open to improvement. For unrelated code the user wrote, flag a suggestion and invite context before changing it; if authorship is uncertain, ask rather than assume.
- Flag nonblocking, out-of-scope bugs at the end of the current chunk; clarify unclear intended behavior before deciding on a fix or regression test.
- Work in the existing workspace, normally on `main`; avoid worktrees and unnecessary branches, and prefer merges over rebases. Create branches, commits, and pushes only when explicitly requested.
- Record newly discovered work preferences in appropriate persistent instruction files as they emerge.
- When stuck, say so and avoid repeating failed approaches. Read CLI errors before retrying, and ask when necessary context is missing.

## Testing

- Treat automated tests as living documentation and regression protection. Favor high-value contract tests of code we own, rather than tests of implementation details or third-party code.
- Prefer more unit tests and fewer integration tests; use selective end-to-end tests, and expand coverage when they reveal bugs. Do not target 100% coverage.
- Run tests locally instead of relying on CI. Keep the inner loop fast with targeted tests, and run broader relevant tests at major-feature or integration milestones.
- Investigate and fix failing tests independently, while clarifying unclear intended behavior before changing the contract.
- Favor `static_assert` for compile-time tests and a small set of high-value, nonredundant GTest cases. Select broader tests based on changed libraries and relevant downstream dependents, balancing impact and runtime.
- Build affected C++ targets with both MSVC and Clang where supported, and resolve project-owned Clang warnings in affected code; report remaining warnings or build blockers.

## Design and Code Style

- Match existing style and respect linter configuration. Prefer readability and maintainability over cleverness, and simplicity over speculative extensibility.
- Gather common problems into simple utilities when that cleanly improves the design; avoid interfaces solely for one implementation and a test double. Discuss meaningful abstraction choices rather than treating these preferences as rigid rules.
- Choose appropriate data structures and sensible performance-aware implementations while preserving elegant abstractions. Judge performance sensitivity from context when confident, and investigate significant slowdowns separately if later testing reveals them. Measure before proposing optimizations that leak into public interfaces.
- In performance-critical code, generally prefer templates over virtual methods. Avoid excessive per-frame allocations as a rule of thumb.
- Prefer explicit recoverable errors over exceptions. Fail fast for programming errors; report actionable, human-readable validation errors. Use `std::optional` or `std::expected` for recoverable outcomes where appropriate; paired `TryFoo` and fail-fast `Foo` methods are acceptable.
- Decide retries case by case, keeping retry logic out of business logic with a clean utility when appropriate. Retries in C++ code are expected to be rare.
- Keep logs meaningful to humans and avoid logging expected errors that are properly handled. Reserve warning/error logs for crashes or genuinely anomalous conditions; keep info/debug logs temporary or logged exactly once.
- Prefer readable, simple coordinate arithmetic over defensive handling of impractically extreme INT_MIN/billion-cell cases unless real requirements later justify the added complexity.
- Prefer unqualified `size_t` and a `T` prefix for template parameters generally, including non-type parameters such as `TWidth`/`THeight`; `T` means 'Template' rather than strictly 'Type'. Generally avoid const for local variables; prefer const for parameters and member functions to express const correctness.

## Documentation

- Record economy experiments in `experiments` with their hypothesis, method, conclusions, and links to available raw results.
- Use comments very sparingly, only for valuable context that cannot be inferred from the code. Put high-level codebase principles in Markdown rather than scattering them through code comments.
- Keep documentation terse and focused on stable component intent and purpose, rather than explaining implementation details, capabilities, or public surface at length.
- Update inaccurate documentation directly when the replacement is similar in length, and remove stale documentation of any length. Flag additions of more than 2-3 sentences for review.

## Project Guidelines

- Sample apps should follow the same UI conventions as the other games: a Ui module with Screens, a landing page, and screen navigation rather than a single inline render function.
- For exploratory samples, unusual or invalid parameter combinations may produce unusual visuals as long as they do not crash; avoid over-engineering validation beyond the sample's learning goals.
- IdleInvent is primarily focused on mobile applications, so desktop window-resize handling is generally not a priority unless a concrete requirement arises.