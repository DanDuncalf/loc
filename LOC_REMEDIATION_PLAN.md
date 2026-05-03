# LOC Code Review Remediation Plan

Date: 2026-05-01

This plan records the required remediation work from a review of LOC, `../NewChangeDirectory`, and `../shared`.

All items in this file are required. The intent is to bring LOC to the same engineering posture as NCD: explicit agent contracts, shared platform reuse where practical, isolated test harnesses, crash-safe persistence, and hard service concurrency tests.

## Review Baseline

Reviewed local sources:

- `loc.cpp`
- `loc_service.cpp`
- `src/*.cpp`
- `src/*.h`
- `tests/test_phase1.cpp` through `tests/test_phase5.cpp`
- `LOC_SPEC.md`, `NCD_ALIGNMENT.md`, `AGENTS_FORTOOL.md`, `PLAN.md`, `README.md`
- `../NewChangeDirectory/AGENTS.md`, `../NewChangeDirectory/README.md`, `../NewChangeDirectory/AGENT_TESTING_GUIDE.md`
- `../NewChangeDirectory/graphify-out/GRAPH_REPORT.md`
- `../NewChangeDirectory/test/service_race_tester.c`
- `../shared/common.*`, `../shared/platform.*`, `../shared/strbuilder.*`, `../shared/platform_detect.h`

Validation run from `E:\llama\loc`:

- `cmd /c build.bat`: PASS
- `tests\test_phase1.exe`: PASS, 23 passed, 0 failed
- `tests\test_phase2.exe`: PASS, 10 passed, 0 failed
- `tests\test_phase3.exe`: FAIL, 12 passed, 2 failed
- `tests\test_phase4.exe`: PASS
- `tests\test_phase5.exe`: PASS

The Phase 3 failures are part of this plan: `TestQuerySymbolJson` and `TestQuerySymbolCompact` depend on a prebuilt fixture index that Phase 2 cleanup removes. Phase 3 must be self-contained.

## NCD and Shared Alignment

NCD has several practices LOC should adopt directly:

- A project wrapper over `../shared/platform.h` for product-specific platform behavior.
- Shared `platform_crc64`, file replacement, path helpers, process helpers, and string copy helpers instead of local one-off versions.
- Shared `StringBuilder` JSON escaping behavior instead of handwritten partial JSON escaping.
- A unified, isolated test runner that owns environment setup, service cleanup, build detection, and test reporting.
- A dedicated service race executable with multiple worker threads, watchdog health checks, latency statistics, and machine-parseable summary.
- Windows and WSL wrappers for the same race executable.

LOC should remain C++17, but it should still compile and link `../shared/*.c` where those utilities reduce local code or hardening risk.

## Required Remediation Work

### 1. Fix Self-Contained Test Execution

Problem:

- `tests/test_phase3.cpp` assumes `tests/fixtures/corpus_mixed_lang/.LOC` exists before query execution, while `tests/test_phase2.cpp` removes it during cleanup.
- The current test suite can pass or fail depending on test order and leftover files.

Required changes:

- Add fixture setup helpers that build `.LOC` inside each test needing it.
- Ensure every test creates and removes its own temp tree or fixture `.LOC`.
- Move common temp-dir and fixture-index helpers into a shared test utility file.
- Add a single LOC test runner script that runs all phases in a clean order and returns non-zero on any failure.
- Add build rules for every test executable so tests are not dependent on stale checked-out binaries.

Acceptance tests:

- Run all phase tests twice in a row from a clean checkout.
- Reverse the phase order and verify no hidden dependency appears.
- Delete every `.LOC` fixture directory before running Phase 3 and verify Phase 3 still passes.

### 2. Aggregate Symbol Postings Per File

Problem:

- `src/loc_builder.cpp:77-99` creates one posting per symbol occurrence instead of one posting per `(symbol_id, file_id)` aggregate.
- This violates `LOC_SPEC.md` section 6.5 and causes duplicate file objects in query output.

Required changes:

- Group scanned symbols by `(symbol text, file_id)`.
- Store all positions for that symbol in that file in a single `Posting`.
- Set `occurrence_count == positions_count`.
- Keep output deterministic by sorting symbols, files, and positions before finalization.

Acceptance tests:

- A file with three calls or declarations for the same symbol produces one file result with three positions.
- Compact and JSON golden outputs show no duplicate file entries for a single symbol/file pair.

### 3. Fix File ID Consistency

Problem:

- `src/loc_builder.cpp:77-99` assigns file IDs only to indexed files.
- `src/loc_builder.cpp:173-193` writes file table entries for every scanned file.
- Binary or parse-failed files can shift IDs so query results map to the wrong path.

Required changes:

- Assign file IDs once, before indexing, and store the assigned ID in the scanned file model.
- Persist the same file IDs in `files-v1.bin`, `index-v1.bin`, and `lineidx-v1.bin`.
- Include skipped files only when the persisted format explicitly supports their status without shifting indexed IDs.

Acceptance tests:

- Put a binary `.cpp` before an indexed `.cpp` lexically; querying a symbol in the indexed file must return the indexed file path.
- Add parse-failed and oversize fixtures and verify file IDs remain stable.

### 4. Make Persistence Crash-Safe

Problem:

- `src/loc_persist.cpp:10-103`, `src/loc_builder.cpp:142-273`, and `src/loc_manifest.cpp:142-195` write final artifacts in place.
- A crash can leave corrupted current artifacts and no guaranteed previous valid snapshot.
- Manifest checksum fields are written as zero in `src/loc_builder.cpp:276-343`.

Required changes:

- Write every artifact to a temp file in `.LOC`.
- Flush file contents and containing directory where the platform supports it.
- Atomically replace final files only after successful write and checksum validation.
- Write the manifest last.
- Use `../shared/platform_crc64` for artifact checksums.
- Store and validate index, files, and line index checksums from the manifest.
- Keep the previous valid snapshot usable when any write fails.

Acceptance tests:

- Crash/fault injection before manifest replace leaves previous snapshot usable.
- Crash/fault injection after one binary artifact replace but before manifest replace leaves previous manifest active.
- Corrupt checksum causes explicit `index_corrupt` or `repair_required`, not `ready`.

### 5. Harden Binary Readers Against Malformed Input

Problem:

- `src/loc_persist.cpp:129-166` multiplies untrusted counts by record sizes without overflow checks.
- A malicious index file can force bad allocation sizes or inconsistent reads.

Required changes:

- Add checked multiplication and addition for every on-disk count and byte-size calculation.
- Reject files whose section sizes exceed file length or configured limits.
- Validate ID ranges, posting ranges, position ranges, string offsets, and line-index ranges before rebuilding runtime structures.
- Return typed load status values rather than `false` when the failure reason matters.

Acceptance tests:

- Oversized count fields are rejected without allocation blowup.
- Truncated section data is rejected.
- Out-of-range `string_id`, `file_id`, and `positions_begin` are rejected.
- Corrupt files produce machine-readable errors in agent mode.

### 6. Replace Partial JSON Handling

Problem:

- `src/loc_manifest.cpp:96-105` escapes only quotes and backslashes for general strings.
- `src/loc_service_runtime.cpp:36-147` parses JSON with regex helpers that do not implement JSON escaping, nesting, size caps, or typed errors.
- `src/loc_agent.cpp` has a second JSON escape path at lines 1491-1514.

Required changes:

- Centralize JSON writing in one LOC wrapper around `../shared/strbuilder`.
- Escape all control characters consistently.
- Add a small, bounded request parser for LOC service envelopes, or add a reviewed local JSON parser module with strict size and depth limits.
- Reject malformed request bodies with an explicit error envelope.
- Add maximum request and response chunk sizes.

Acceptance tests:

- Strings containing quotes, backslashes, newlines, tabs, and control bytes produce valid JSON.
- Escaped request strings round-trip through service mode.
- Oversized or malformed JSON requests are rejected deterministically.

### 7. Enforce Readiness and Freshness Contracts

Problem:

- `src/loc_agent.cpp:546-548` emits `"index_state":"ready"` after loading the binary index without validating manifest state, checksums, watcher health, or source drift.
- Text search in `src/loc_agent.cpp:554-688` silently scans the live filesystem instead of honoring indexed readiness behavior.
- `src/loc_agent.cpp:1177-1232` ignores several check flags and does not report service readiness fully.

Required changes:

- Load and validate `manifest.json` before every indexed direct-mode query.
- Treat missing, corrupt, repairing, degraded, and stale indexes exactly as `LOC_SPEC.md` defines.
- Implement `wait_for_ready`, `require_ready`, `repair_if_needed`, and `build_if_missing` with deterministic timeouts and errors.
- Make text/file searches either use the index contract or explicitly label themselves as `live_read`/`live_scan` without claiming indexed `ready` status.
- Implement `--agent:check --index-age`, `--stats`, and `--service-status` fully.

Acceptance tests:

- A manifest marked `degraded` does not produce a successful `ready` result.
- A changed source file after indexing triggers repair/wait/error according to policy.
- `--agent:check --json` reports the same readiness vocabulary as `LOC_SPEC.md`.

### 8. Complete Canonical Agent Commands

Problem:

- `src/loc_agent.cpp:1478-1482` leaves `tree`, `complete`, and `quit` as stubs.
- `src/loc_agent.cpp:889-992` and `src/loc_agent.cpp:1050-1175` return partial read metadata and hash only the returned slice instead of reporting full live content hash, range, and size.
- Query options such as `--limit`, `--max-files-per-symbol`, `--max-positions-per-file`, context, surrounding code, and dedupe are parsed but not consistently enforced.

Required changes:

- Implement `tree`, `complete`, and `quit`.
- Complete `query`, `ls`, `outline`, `read`, `scope`, `check`, and `index` to match `NCD_ALIGNMENT.md` and `LOC_SPEC.md`.
- Include request IDs, readiness policy, service mode, truncation metadata, content source, file size, returned range, and content hash fields in JSON responses.
- Enforce all parsed caps and set `truncated:true` when any cap is hit.

Acceptance tests:

- Golden tests for compact and JSON output for every canonical command.
- Malformed input tests for every command.
- Truncation tests for query, read, and scope.

### 9. Protect File Reads and Traversal

Problem:

- `src/loc_agent.cpp:85-98`, `src/loc_agent.cpp:554-648`, and `src/loc_agent.cpp:889-992` can read entire files into memory without a pre-read maximum.
- `src/loc_agent.cpp:800-805`, `src/loc_agent.cpp:900-902`, and `src/loc_agent.cpp:1091-1094` join root and user paths without containing the result under the project root.
- Recursive iterators do not consistently avoid symlink loops or project ignore rules.

Required changes:

- Add read-size caps before allocation.
- Normalize paths before comparison.
- Reject project-relative read paths that escape the root unless an explicit documented absolute-path mode is added.
- Use ignore rules consistently for scanner, text query, `ls`, and `tree`.
- Avoid following symlink loops.

Acceptance tests:

- `--agent:read ..\outside.txt` from a project root is rejected.
- Oversized file reads return truncation metadata or an explicit cap error.
- Symlink loop fixtures complete without hanging.

### 10. Replace Stale-Lock Service Detection

Problem:

- `src/loc_service_runtime.cpp:510-540` treats a Linux lock file as proof the service is running.
- Windows lock validation is PID-only and does not verify endpoint responsiveness.
- `src/loc_agent.cpp:1619-1633` returns success from service mode even if the service returns an error envelope.

Required changes:

- Validate service status by connecting to the endpoint and issuing a bounded ping/status request.
- Remove stale locks and stale endpoints safely.
- Return the service response exit status to the CLI caller.
- Add service-status JSON fields compatible with direct and service modes.

Acceptance tests:

- Stale lock with no process is cleaned up and direct mode still works.
- Service error response returns non-zero CLI exit code.
- Service status command distinguishes not running, running, stale lock, version mismatch, and unresponsive.

### 11. Make the Service Concurrent by Design

Problem:

- `src/loc_service_runtime.cpp:452-482` accepts and handles one connection at a time.
- Request handling redirects global `std::cout` at `src/loc_service_runtime.cpp:468-474`, which cannot survive worker-thread concurrency.
- `src/loc_service_runtime.cpp:427-447` performs full rebuilds from the watcher callback without publishing immutable snapshots.

Required changes:

- Add a bounded worker pool for service requests.
- Replace global stream redirection with response writers passed through command execution.
- Maintain an immutable active snapshot pointer for queries.
- Build replacement snapshots off-thread and publish atomically.
- Keep old snapshots alive until active readers release them.

Acceptance tests:

- Concurrent service requests return valid, non-interleaved responses.
- Query flood during rebuild never reads partially written artifacts.
- Worker pool exhaustion returns a bounded busy/error response instead of hanging.

### 12. Align Watcher Behavior With the Live Index Contract

Problem:

- `src/loc_watcher.cpp:317-320` has no Linux watcher implementation.
- Windows overflow handling at `src/loc_watcher.cpp:258-291` triggers a rebuild but does not publish `repairing` or `degraded` status.
- Watcher rebuilds do not use incremental updates or readiness-state transitions.

Required changes:

- Implement watcher state transitions: healthy, repairing, degraded.
- On overflow, publish non-ready state before repair starts.
- Add incremental scan paths or explicitly record full rebuild behavior until incrementals exist.
- Publish a new manifest/snapshot atomically after repair.

Acceptance tests:

- Normal edit is visible in query results after settle.
- Overflow simulation produces `repairing` or `degraded`, then `ready` after repair.
- Queries during repair obey readiness policy.

### 13. Reuse `../shared` Where It Reduces Risk

Required changes:

- Add a LOC platform wrapper analogous to NCD's `src/platform.h` and `src/platform_ncd.c`.
- Use `../shared/platform_detect.h` for platform macros.
- Link `../shared/platform.c` for CRC64, file replacement, path helpers, process helpers, sleep, and platform operations where applicable.
- Use `../shared/strbuilder.c` for JSON string escaping or mirror its behavior in a single C++ wrapper with tests.
- Use `../shared/common.c` overflow helpers where C integration is practical, or add equivalent C++ checked arithmetic helpers with identical tests.

Acceptance tests:

- Windows build links shared objects.
- WSL build links shared objects.
- JSON escaping tests match `sb_append_json_str`.
- CRC64 test vectors are shared between LOC and NCD.

### 14. Add Unified Build and Test Harness

Problem:

- `build.bat` builds binaries only.
- Tests are compiled manually or exist as local artifacts.
- There is no LOC equivalent to NCD's isolated runner/report model.

Required changes:

- Add Windows test build rules.
- Add a Python runner that builds stale/missing binaries, isolates temp directories, runs all suites, and writes `test.results`.
- Include service cleanup and stale endpoint cleanup before and after service tests.
- Add a check that fails when any test is skipped.

Acceptance tests:

- `python tests/runner.py` builds and runs all Windows tests.
- `python tests/runner.py --repair` cleans stale service/test state.
- `test.results` reports per-suite pass/fail counts.

### 15. Add Service Race Executable

Problem:

- LOC has no equivalent to NCD's `test/service_race_tester.c`.
- Current service tests use short sleeps and low concurrency.

Required changes:

- Add `tests/loc_service_race_tester.cpp`.
- Support options: `--duration`, `--threads`, `--no-service`, `--agent-only`, `--ipc-only`, `--verbose`, `--help`.
- Launch multiple worker types:
  - agent query/read/outline/ls/check loops
  - direct IPC query/read/check loops
  - file churn loop that edits, creates, renames, and deletes indexed files
  - service status/stop-resistance loop that does not stop the service unless testing graceful shutdown
  - watchdog loop that pings the service and detects hangs/crashes
- Print a machine-parseable JSON summary with operations, failures, busy responses, connect failures, latency buckets, and service health.

Acceptance tests:

- Windows wrapper runs the race tester for at least 30 seconds.
- WSL wrapper runs the same tester for at least 30 seconds.
- Race tester fails on malformed responses, service crash, service hang, or generation regression.

### 16. Keep Legacy Human Mode Stable While Reducing Smell

Problem:

- `loc.cpp` still owns large global state and legacy search/count behavior.
- CLI docs still advertise old `--agent` clean-output mode while canonical agent mode is `--agent:<cmd>`.

Required changes:

- Preserve existing human counting and search behavior.
- Update help text to make `--agent:<cmd>` canonical and old `--agent` legacy/compatibility only.
- Move legacy globals behind a small context object when touching search/count paths.
- Add regression tests for legacy counting and search before refactoring.

Acceptance tests:

- Existing human examples from `README.md` still work.
- Old clean-output `--agent` search mode is either documented as compatibility or removed through an explicit plan update.

## Completion Gate

This remediation plan is complete only when:

- All items above are implemented.
- Windows and WSL unified test runs pass with zero failures and zero skips.
- The new service race tester passes on both platforms.
- Direct and service agent outputs match golden contract fixtures.
- Persistence crash/recovery tests prove previous snapshots remain usable.
- No known LOC command returns stale indexed results as successful `ready` results.
