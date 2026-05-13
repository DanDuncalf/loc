# AGENTS.md - LOC Implementation Guide

This file is for agents working on the LOC codebase.

For agents using LOC as a tool, see `AGENTS_FORTOOL.md`.

## Product Contract

LOC is the code companion to NCD (`../NewChangeDirectory`).

- NCD is the directory oracle.
- LOC is the live codebase access layer.
- Human mode is the default.
- Agent mode is explicit: `loc --agent:<cmd>`.
- Follow `NCD_ALIGNMENT.md` for CLI shape and shared flags.
- Follow `LOC_SPEC.md` for index, service, watcher, readiness, and output contracts.
- Follow `AGENTS_FORTOOL.md` for how future agents should consume LOC.

Do not invent a second product surface. If a new command or flag does not fit the NCD/LOC family, stop and update the plan first.

## C++ Standard

- Use C++17.
- Prefer standard library facilities over custom infrastructure.
- Avoid adding third-party dependencies unless the plan explicitly calls for them.
- Keep platform-specific code isolated behind narrow adapters.
- Preserve existing human LOC counting/search behavior unless the plan says otherwise.

## Style

Use Google C++ naming for new code:

- Types: `UpperCamelCase`
- Functions: `UpperCamelCase`
- Variables: `snake_case`
- Data members: `snake_case_`
- Constants: `kUpperCamelCase`
- Enum values: `kUpperCamelCase`
- Files: `snake_case.cpp` / `snake_case.h` for new split files

When editing legacy code, prefer local consistency and small diffs. Do not mechanically rename large areas only for style.

Formatting:

- Use a consistent Google-derived format for new files.
- Keep lines readable; do not pack logic to save vertical space.
- Use braces for all control flow.
- Prefer early returns for invalid input and error cases.
- Keep functions small enough that their invariants are visible.

## RAII and Ownership

Use RAII everywhere.

- No owning raw pointers.
- No naked `new` or `delete`.
- Prefer values, `std::unique_ptr`, `std::vector`, `std::string`, and `std::filesystem::path`.
- Use `std::shared_ptr` only when shared lifetime is real and documented by the type boundary.
- Wrap OS handles, files, mapped memory, locks, sockets, and watcher resources in RAII types.
- Make ownership obvious in names and types.
- Destructors must not throw.

If cleanup must happen, it belongs in a destructor or a dedicated scope guard, not in comments or caller discipline.

## Error Handling

- Validate all CLI, IPC, file, and index inputs.
- Return explicit machine-readable errors in agent mode.
- Do not silently fall back from structured index behavior to grep-like behavior.
- Do not return known out-of-date indexed results as successful `ready` results.
- Include enough context in errors for an agent or human to repair the issue.
- Prefer typed result/status objects over bools when failure has multiple meanings.

Use exceptions sparingly. For hot paths and expected failures, prefer explicit status returns.

## Security and Hardening

Treat source trees, index files, and IPC requests as untrusted input.

- Bound file sizes, line lengths, symbol lengths, request sizes, and output sizes.
- Check integer conversions and offset arithmetic.
- Use `uint64_t` for byte offsets and sizes that may exceed 32 bits.
- Validate UTF-8 assumptions before indexing text as symbols.
- Reject or escape control characters in machine-readable output.
- Normalize paths before comparing them.
- Respect project ignore rules by default.
- Avoid following symlink loops.
- Do not expose the service beyond local machine IPC by default.
- Do not execute code from the indexed project.

Every read command must support truncation metadata. Agent-facing content reads should support `--max-tokens` or `--max-bytes`.

## Concurrency

Prefer immutable snapshots for query paths.

- Readers load an active snapshot and do not mutate it.
- Writers build replacement snapshots off-thread.
- Publish new snapshots atomically.
- Keep locks out of hot lookup paths where practical.
- Use atomics only with a clear memory-order story.
- Avoid global mutable state unless it is initialization-only or protected by a documented synchronization boundary.

Watcher overflow, startup reconciliation, or queue lag must move LOC into `repairing` or `degraded`. Do not pretend the index is ready.

## Persistence

Index persistence must be crash-safe.

- Write new artifacts to temporary files.
- Flush as required by the platform.
- Atomically publish the new manifest/snapshot.
- Keep the previous valid snapshot usable if a write fails.
- Version all on-disk formats.
- Validate checksums and schema versions before loading.

Never make an incompatible on-disk change without updating `LOC_SPEC.md` and tests.

## Agent CLI Contract

Canonical agent mode uses NCD style with strict flag-based grammar:

```text
loc --agent:query --term <term> --root <path> [--kind auto|symbol|text|file|function|variable|class] [--json]
loc --agent:ls --root <path> [--path <path>] [--depth N] [--pattern <glob>] [--json]
loc --agent:tree --root <path> [--path <path>] [--depth N] [--json]
loc --agent:outline --root <path> --file <file> [--json]
loc --agent:read --root <path> --file <file> [--lines A:B|--bytes A:B] [--json]
loc --agent:scope --root <path> --scope-id <scope-id> [--json]
loc --agent:check --root <path> [--index-age|--stats|--service-status] [--json]
loc --agent:complete --partial <partial> --root <path> [--limit N] [--json]
loc --agent:help
```

Top-level aliases may exist, but tests and docs should treat `--agent:<cmd>` as canonical.

Agent mode must be:

- non-interactive
- deterministic
- compact by default
- JSON-capable with `--json`
- explicit about readiness, truncation, hashes, and extraction mode

## Testing Expectations

Add or update tests with every behavior change.

Minimum coverage for new features:

- CLI parsing tests
- golden output tests for compact and JSON agent output
- malformed input tests
- truncation tests
- path normalization tests
- Windows and Linux path cases
- index roundtrip tests
- crash/recovery tests for persistence
- concurrency tests for service/watch behavior

Before finalizing a change, run the most relevant available tests. If a test cannot be run, state why.

## Implementation Discipline

- Keep changes small and reviewable.
- Do not rewrite working code just to make it prettier.
- Do not mix behavior changes with large formatting churn.
- Do not introduce hidden global modes.
- Do not add an abstraction until there are at least two real call sites or a clear boundary.
- Prefer boring code over clever code.
- Comments should explain invariants, ownership, format constraints, or non-obvious platform behavior.

When blocked, update the plan with the blocker, options, and recommended next step rather than guessing.


## Build System (`build_system.py`)

The project has a unified Python-based build system that works on both
Windows and WSL/Linux.

### Quick Start

```bash
# Windows (detected automatically)
python build_system.py build

# WSL/Linux (detected automatically)
python build_system.py build

# Full cycle: build → test → package
python build_system.py
```

### Commands

| Command | Description |
|---------|-------------|
| `build`   | Compile LOC binaries (loc, loc_service) and test executables |
| `test`    | Build + run all test phases (phase1 through phase6) |
| `package` | Build + test + create release archive with MCP servers |
| `install` | Package and install to a target directory |
| `clean`   | Remove build artifacts |
| `uninstall` | Remove installed files |
| `all`     | Full cycle: clean → build → test → package (default) |

### Cross-Platform Flags

| Flag | Description |
|------|-------------|
| `--wsl`     | Force WSL/Linux build |
| `--windows` | Force Windows build |
| `--prefix DIR` | Install prefix (e.g., `~/Tools/loc` or `/usr/local`) |
| `--skip-tests` | Skip test execution |
| `--skip-mcp`   | Skip MCP server packaging |
| `--mcp-only`   | Only build/install MCP server components |
| `--debug`    | Build with debug flags |
| `--tsan`     | Build with ThreadSanitizer (WSL/Linux only) |
| `--json`     | Output build results as JSON |
| `--verbose`  | Verbose build output |

### Platform Notes

- **Windows**: Uses MSVC via `build.bat` (existing). Detects Visual Studio
  installation automatically via `vswhere.exe`.
- **WSL/Linux**: Uses GCC/Clang via `Makefile` (new). Requires
  `build-essential` (apt) or equivalent.

### MCP Server Packaging

When `--skip-mcp` is not set, the build system also packages:

- `mcp/loc_mcp_python/` → pip-installable Python MCP server (`loc-mcp`)
- `mcp/loc_mcp_node/` → npm-installable Node.js MCP server (`loc-mcp`)

Both servers wrap LOC's `--agent:*` commands as MCP tools for AI agents.
See `mcp/README.md` for details.
