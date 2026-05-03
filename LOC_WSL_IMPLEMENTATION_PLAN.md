# LOC WSL Implementation and Parity Plan

Date: 2026-05-01

This plan covers WSL/Linux implementation for LOC with feature parity, tests, and service race coverage. It is separate from the general remediation plan because WSL needs platform work across build, IPC, watcher, service lifecycle, and test harnesses.

All items are required for WSL parity.

## Target Contract

WSL LOC must provide the same user-visible behavior as Windows LOC for:

- Human LOC counting and search.
- Canonical `loc --agent:<cmd>` commands.
- `loc_service start|stop|status`.
- Project-local `.LOC` persistence.
- Live watcher service behavior.
- Direct mode fallback when the service is unavailable.
- Compact and JSON/NDJSON agent output.
- The service race executable and wrappers.

## Phase 1: Build System Parity

Required changes:

- Add `build.sh` for Linux/WSL.
- Add `Makefile` targets for:
  - `loc`
  - `loc_service`
  - all unit/integration tests
  - `loc_service_race_tester`
  - `clean`
  - `test`
  - `tsan`
- Compile with C++17.
- Link `../shared/platform.c`, `../shared/strbuilder.c`, and `../shared/common.c` where selected by the remediation plan.
- Add Linux artifact ignores for ELF binaries and object files.

Acceptance tests:

- `wsl bash -lc "cd /mnt/e/llama/loc && ./build.sh"` succeeds.
- `wsl bash -lc "cd /mnt/e/llama/loc && make test"` succeeds.
- Re-running the build without clean does not use stale objects after source changes.

## Phase 2: Portable Source Fixes

Required changes:

- Replace Windows-only `_wstat64` usage in `src/loc_scanner.cpp:342-347` with a portable file metadata adapter.
- Replace `_WIN32` scattered platform behavior with LOC platform wrappers where practical.
- Ensure path serialization uses forward slashes in persisted relative URIs on both platforms.
- Ensure file URI generation is correct for Linux paths and WSL-mounted Windows paths.
- Add Linux-safe process/PID checks for service status.

Acceptance tests:

- Scanner unit tests compile and pass under WSL.
- Paths under `/home`, `/tmp`, and `/mnt/c` round-trip through index, query, read, and scope.
- Windows paths in WSL-mounted repos produce stable project-relative URIs.

## Phase 3: Unix Domain Socket IPC

Required changes:

- Replace the Linux IPC stubs in `src/loc_ipc.cpp:230-257` with Unix domain socket implementations.
- Generate Linux endpoints as filesystem socket paths, not Windows named-pipe names.
- Prefer a short hashed socket path under `${XDG_RUNTIME_DIR:-/tmp}` to avoid Unix socket path length limits.
- Keep `.LOC/service/endpoint.txt` as the discoverable endpoint pointer.
- Enforce request size caps before allocation.
- Implement bounded read/write loops with timeouts.
- Remove stale socket files only after verifying the service is not alive.

Acceptance tests:

- IPC roundtrip test passes under WSL.
- Multiple sequential client connections pass.
- Oversized request is rejected.
- Stale socket is cleaned up safely.
- Service status distinguishes running, stopped, stale socket, and unresponsive.

## Phase 4: Linux Service Lifecycle

Required changes:

- Implement `loc_service start|stop|status` on WSL.
- Write PID lock and endpoint files under `.LOC/service`.
- Validate running state by PID plus IPC ping.
- Remove stale lock files.
- Make `stop` request graceful shutdown over Unix socket, then bounded fallback cleanup.
- Add `--json` status output with the same fields as Windows.

Acceptance tests:

- Start, status, stop, restart pass under WSL.
- Stale lock file does not block startup.
- Stop returns success only after service exits or reports a clear failure.
- Direct `loc --agent:*` falls back when the service is not running.

## Phase 5: Inotify Watcher

Required changes:

- Implement recursive inotify watcher for Linux/WSL.
- Add watches for new directories created under the root.
- Handle create, modify, delete, rename, move, and chmod events.
- Detect `IN_Q_OVERFLOW`.
- On overflow, publish `repairing` or `degraded` before rebuilding.
- Ignore `.LOC`, `.git`, `node_modules`, build outputs, and configured ignore rules.
- Debounce/coalesce events using the same semantics as Windows.

Acceptance tests:

- Editing an indexed file updates query results.
- Creating a new file adds new symbols.
- Renaming a file removes old paths and adds new paths.
- Deleting a file removes its symbols or postings.
- Creating a directory and file inside it is observed.
- Overflow simulation transitions through non-ready state and repairs.

## Phase 6: Agent Command Feature Parity

Required changes:

- Verify every canonical command under WSL:
  - `query`
  - `ls`
  - `tree`
  - `outline`
  - `read`
  - `scope`
  - `index`
  - `check`
  - `complete`
  - `help`
  - `quit`
- Ensure direct and service modes return equivalent contract fields for the same snapshot.
- Ensure compact text and JSON output match Windows golden intent, allowing only path separator and URI differences where documented.

Acceptance tests:

- One golden compact and JSON test per command under WSL.
- Direct-vs-service parity tests for `query`, `read`, `scope`, `ls`, `tree`, and `check`.
- Malformed input tests for every command.
- Truncation tests for `query`, `read`, and `scope`.

## Phase 7: WSL Test Harness

Required changes:

- Add `tests/runner.py` support for WSL detection and execution.
- Add `tests/Wsl/` shell wrappers:
  - `test_agent_commands.sh`
  - `test_service.sh`
  - `test_watcher.sh`
  - `test_persistence_recovery.sh`
  - `test_service_race.sh`
- Use isolated temp roots and `XDG_RUNTIME_DIR`/temp service endpoints.
- Stop any LOC service owned by the test root before and after each suite.
- Write `test.results` with Windows and WSL sections.

Acceptance tests:

- `python tests/runner.py --wsl` runs all WSL suites.
- `python tests/runner.py` runs Windows and WSL when WSL is available.
- Interrupted test cleanup leaves no stale LOC services for test roots.

## Phase 8: Cross-Platform Race Tester

Required changes:

- Add `tests/loc_service_race_tester.cpp`.
- Use portable threading and process helpers.
- Exercise both agent CLI and direct IPC workers.
- Include a synchronized start barrier.
- Include a watchdog thread that repeatedly checks service liveness.
- Include file churn while query/read requests are active.
- Track generation monotonicity and response validity.
- Emit a machine-parseable JSON summary.

Required worker mix:

- Worker 1: `query` existing and missing symbols with JSON.
- Worker 2: `read` and `scope` bounded ranges.
- Worker 3: `ls`, `tree`, and `outline`.
- Worker 4: `check --service-status --stats --json`.
- Worker 5: direct IPC query/read/check storm.
- Worker 6: create/edit/rename/delete files to force watcher rebuilds.
- Worker 7: restart-resistance checks that verify the service remains alive.
- Worker 8: malformed but bounded request cases that must return errors without crashing.

Acceptance tests:

- Windows wrapper: `tests\Win\test_service_race.bat`.
- WSL wrapper: `tests/Wsl/test_service_race.sh`.
- Default run: 30 seconds, 8 workers.
- Short CI smoke run: 5 seconds, 4 workers.
- Exit code 0 only when there are no crashes, hangs, malformed responses, generation regressions, or unexpected operation failures.

## Phase 9: Thread Sanitizer and Long-Run Tests

Required changes:

- Add `make tsan` target under WSL.
- Compile service, IPC, watcher, index publish path, and race tester with ThreadSanitizer.
- Add a long-run race profile for local validation.
- Record latency percentiles and operation counts in `test.results`.

Acceptance tests:

- `wsl bash -lc "cd /mnt/e/llama/loc && make tsan"` builds.
- TSAN race test completes without data-race reports.
- Long-run service race test completes for at least 5 minutes locally.

## Phase 10: Documentation and Release Gate

Required changes:

- Update `README.md` with WSL build, service, and test commands.
- Update `AGENTS_FORTOOL.md` with WSL notes only where they affect agent usage.
- Update `LOC_SPEC.md` if endpoint or watcher behavior differs from the current contract.
- Document known path normalization differences between Windows and WSL.

Release gate:

- Windows full test suite passes.
- WSL full test suite passes.
- Windows service race tester passes.
- WSL service race tester passes.
- WSL TSAN race test passes.
- No canonical agent command remains a stub on either platform.
