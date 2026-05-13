# LOC Multi-Phase Execution Plan

This plan is the execution roadmap for building LOC as a companion to NCD, with a high-speed live local index and a resident service for agent codebase access.

Primary architecture and API details live in `LOC_SPEC.md`. This file focuses on phase order, parallel lanes, ownership, handoffs, and stop/replan gates.

## Scope

- Build a `.LOC` project-local index with:
  - Symbol string pool (single uncompressed copy per unique symbol text)
  - Hash map lookup
  - Sorted doubly linked list traversal
  - File + occurrence metadata (count, line, character, byte offsets)
- Add LOC service for low-latency repeated queries and live code reads
- Add file watcher + real-time incremental reindex
- Replace raw blob access for agents with list/find/search/outline/read/range/scope commands
- Add production test coverage, including race-condition testing

## Success Criteria

- Feature-complete CLI and service per `LOC_SPEC.md`
- Cross-platform behavior on Windows and Linux
- Zero known data races in Linux ThreadSanitizer runs
- No corruption under forced crash/restart tests
- Query latency target met for hot in-memory path (as defined in spec)
- Agent-facing workflows, schemas, and fallback states implemented exactly as specified
- An agent can use LOC as its primary blob finding and blob reading interface
- LOC does not return known out-of-date indexed results as successful ready results
- An agent can decide when to trust, wait, repair, or reject LOC results without parsing prose

## Implementation Handoff for Kimi

Kimi should treat this file as the execution order, then use these files as the source of truth:

1. `LOC_SPEC.md`:
   - product contract, data model, readiness states, output schemas, service/watch behavior
2. `NCD_ALIGNMENT.md`:
   - CLI style contract inherited from `../NewChangeDirectory`
3. `AGENTS_FORTOOL.md`:
   - compact agent usage rules and token discipline
4. `README.md`:
   - human-facing positioning and examples
5. `../NewChangeDirectory/docs/agent_mode.md`:
   - completed NCD agent-mode reference used for style matching

If these documents conflict:

- `NCD_ALIGNMENT.md` wins for command naming, agent switch shape, shared flags, and human/agent split.
- `LOC_SPEC.md` wins for LOC internals, index/readiness semantics, live-read behavior, and schemas.
- `AGENTS_FORTOOL.md` wins for agent usage guidance and token-budget defaults.

Non-negotiable product decisions:

- Human mode is the default.
- Canonical agent mode is `loc --agent:<cmd>`, matching NCD.
- Top-level subcommands may exist only as aliases, not as the primary documented agent API.
- LOC v1 replaces blob listing/finding/reading for agents through list/search/outline/read/scope commands.
- LOC v1 is read/index oriented; do not add code mutation commands unless explicitly replanned.
- The resident service and watcher are part of the live-index contract, not just a speed feature.
- Known out-of-date indexed results must not be returned as successful `ready` results.
- Full-file and range reads must read current file contents and include hash/range/truncation metadata.
- Existing human LOC counting/search behavior should be preserved unless a change is required for NCD alignment.

Current implementation baseline:

- `loc.cpp` is the current single-file legacy implementation.
- It already supports human LOC counting and regex/glob search with context.
- It does not yet implement `.LOC`, `--agent:<cmd>`, live index persistence, service IPC, watcher repair states, or blob-equivalent read commands.
- Existing tests are lightweight and should be expanded before large rewrites.

First Kimi implementation target:

Build a narrow vertical slice before the full service/watch implementation:

1. Lock CLI parsing for `--agent:<cmd>` and human mode compatibility.
2. Add golden tests for NCD-style agent parsing and JSON output envelopes.
3. Implement project-local direct index build/load for a minimal symbol/file table.
4. Implement direct `--agent:query`, `--agent:ls`, `--agent:outline`, `--agent:read`, `--agent:scope`, `--agent:check`, and `--agent:help`.
5. Return readiness/hash/truncation metadata even before the resident service exists.
6. Then wrap the proven direct engine in `loc_service`.

## Parallel Work Topology

- Lane A: Core index structures and persistence
- Lane B: Query engine, CLI contract, and output sinks
- Lane C: Service runtime, IPC, watcher, and concurrency controls
- Lane D: Test harness, fuzzing, race tests, and benchmarks

Each lane can run in parallel when listed as parallel in phase details below.

## Phase 0 - Spec Freeze and Test Fixtures

Status: Ready to execute

Goals:
- Lock command/API contract
- Lock on-disk format v1
- Lock agent workflow contract, live-index invariant, and trust/fallback model
- Lock NCD/LOC CLI alignment rules:
  - human mode by default
  - `--agent:<cmd>` for agent mode
  - shared command names and flags where meanings overlap
- Build reproducible benchmark and race-test corpora

Parallel work:
- Lane A: Finalize in-memory/on-disk schema constants
- Lane B: Finalize CLI grammar + compact/JSON/stream schema
- Lane C: Finalize IPC protocol, live watcher behavior contract, and repair/wait states
- Lane D: Build synthetic repos, replay traces, and agent workflow fixtures for tests

Exit criteria:
- `LOC_SPEC.md` approved
- `AGENTS_FORTOOL.md` approved as the compact agent-facing usage contract
- NCD alignment matrix approved against `../NewChangeDirectory/docs/agent_mode.md`
- Test corpus set committed:
  - mixed-language symbol corpus
  - high-churn file-change corpus
  - pathological-long-line corpus
- Golden agent workflow fixtures committed:
  - exact-symbol navigation
  - live-index repair/wait handling
  - blob replacement list/find/read handling
  - missing-index bootstrap
  - surrounding-code dedupe

## Phase 1 - Core Data Plane

Status: Pending

Goals:
- Implement pooled allocators, string pool, symbol table, and sorted list
- Implement deterministic serialization/deserialization for `.LOC/index-v1.bin`

Parallel work:
- Lane A (owner): arena/slab allocators + symbol graph
- Lane D: allocator stress tests + deterministic serialization tests

Dependencies:
- Requires Phase 0 completion

Exit criteria:
- Byte-for-byte stable roundtrip tests pass
- Memory accounting exported via diagnostics API
- Allocator fallback paths tested (capacity exhaustion -> controlled failure)

## Phase 2 - Scanner and Incremental Index Builder

Status: Pending

Goals:
- Build full scan and incremental scan
- Store file table + line-start index + content hash metadata
- Store per-file extraction mode and file-status metadata needed for agent trust decisions
- Implement live read metadata needed for blob-compatible file/range/scope access

Parallel work:
- Lane A: scanner pipeline + symbol extraction adapters
- Lane C: background work queue and cancellation primitives
- Lane D: parser correctness fixture tests (line/char/byte positions)

Dependencies:
- Requires Phase 1 completion

Exit criteria:
- Initial full scan succeeds on Windows + Linux
- Incremental scan updates changed files only
- Deleted/renamed files are reconciled correctly
- Live read metadata exposes file size, line starts, content hash, and truncation boundaries
- Manifest exposes normalized readiness states and per-language extraction summaries

## Phase 3 - Query Engine and CLI

Status: Pending

Goals:
- Implement lookup for a list of symbols
- Implement file listing, file finding, text search, outline, read file, read range, and read scope commands
- Implement optional context lines and surrounding-code dedupe
- Implement stdout/file/http output sinks
- Implement exact agent-visible compact/JSON/stream schema, warnings, truncation, readiness-policy behavior, and content hash reporting
- Implement canonical `--agent:<cmd>` command surface with top-level aliases only where useful for humans/backward compatibility

Parallel work:
- Lane B (owner): CLI parser + response formatting + sinks
- Lane A: lookup acceleration, dedupe sets, and scope reconstruction helpers
- Lane D: query-contract tests + golden output tests

Dependencies:
- Requires Phase 2 completion

Exit criteria:
- Contract tests pass for:
  - NCD-style `--agent:<cmd>` parsing
  - exact symbol results
  - multi-symbol query batching
  - file listing/finding
  - arbitrary text search
  - outline/signature mode
  - live file/range/scope reads
  - context-lines mode
  - surrounding-code dedupe mode
  - output sink behavior (stdout/file/http)
  - readiness policy behavior
  - token/byte truncation and continuation cursors
  - warning/error schema stability
  - agent workflow golden files

## Phase 4 - Service Runtime and IPC

Status: Pending

Goals:
- Implement resident service for live agent workflows
- Implement local IPC transport and request handling
- Support concurrent queries and live reads while indexing
- Preserve agent-visible health/readiness semantics across direct and service modes

Parallel work:
- Lane C (owner): service lifecycle, worker pools, IPC server
- Lane B: `loc_service start|stop|status` wrapper and `loc --agent:*` service client behavior
- Lane D: service integration tests and reconnect tests

Dependencies:
- Requires Phases 2 and 3 completion

Exit criteria:
- Service handles concurrent requests and background updates
- Protocol versioning and error surfaces validated
- Service can be disabled without impacting validated/repairing CLI direct mode
- Direct and service query modes emit equivalent agent-visible contract fields for the same snapshot

## Phase 5 - File Watcher and Live Reindex

Status: Pending

Goals:
- Add platform watchers:
  - Linux inotify
  - Windows ReadDirectoryChangesW/ExW
- Implement event coalescing and overflow recovery with targeted rescans
- Ensure watcher keeps the index live under normal edits
- Ensure watcher degradation is surfaced as explicit repair/degraded state, not hidden behavior

Parallel work:
- Lane C (owner): watcher adapters + debounce/coalesce + overflow detection
- Lane A: partial reindex merge logic
- Lane D: churn/overflow simulation tests

Dependencies:
- Requires Phase 4 completion

Exit criteria:
- No missed updates under normal churn tests
- Overflow paths trigger deterministic partial/full resync behavior
- Watcher backpressure metrics are visible via diagnostics command
- Query begin/warning messages reflect repairing/partial/degraded states correctly during churn scenarios
- Known out-of-date indexed results are never returned as successful `ready` results

## Phase 6 - Hardening, Race Tests, and Performance

Status: Pending

Goals:
- Validate race safety and throughput/latency
- Tune lock scope and memory layout for hot path
- Validate real agent workflows under mixed query and reindex load

Parallel work:
- Lane D (owner): race, fuzz, soak, and benchmark suites
- Lane A: cache locality tuning and allocator optimizations
- Lane C: lock contention reduction and RCU/snapshot swaps
- Lane B: contract drift checks for compact, JSON, and streamed output stability

Dependencies:
- Requires Phase 5 completion

Exit criteria:
- Linux ThreadSanitizer suite clean
- Windows stress tests clean (long soak + fault injection)
- Latency SLOs and throughput targets in `LOC_SPEC.md` met
- Agent batch-query latency targets met for 1, 10, 100, and 1000 symbol requests
- No contract drift in golden agent-response fixtures

## Phase 7 - Release Readiness

Status: Pending

Goals:
- Final docs, migration notes, and operational playbook
- Rollout strategy for users currently using `loc` only as LOC counter/search
- Agent integration guide published with direct-mode, service-mode, and fallback recipes

Parallel work:
- Lane B: user docs + CLI examples
- Lane C: service ops guide + troubleshooting
- Lane D: release verification matrix

Dependencies:
- Requires Phase 6 completion

Exit criteria:
- Full regression suite green
- Release checklist complete
- Version tagged and artifacts validated on Windows + Linux
- Agent cookbook examples validated against shipped binaries

## Stop and Replan Protocol

Immediately pause implementation and create a replan delta if any of the following occurs:

- Latency misses target by >25% after Phase 6 first tuning pass
- A fundamental API conflict is discovered between CLI direct mode and service mode
- On-disk format cannot support required query outputs without breaking compatibility
- A race condition is reproducible but not diagnosable within 1 day

Replan steps:

1. Capture failing scenario, logs, and minimal reproducer.
2. Write root-cause hypothesis and alternatives.
3. Propose at least two viable design pivots.
4. Estimate migration cost and risk.
5. Approve pivot before continuing.

## Work Order Recommendation

Recommended implementation order:

1. Phase 0 contract freeze and golden fixtures.
2. Minimal vertical slice:
   - `--agent:<cmd>` parsing
   - compact/JSON output envelopes
   - direct `.LOC` index build/load
   - direct `query`, `ls`, `outline`, `read`, `scope`, `check`, `help`
3. Phase 1 core structures hardened behind the vertical slice.
4. Phase 2 full scanner and file/extraction metadata.
5. Phase 3 complete direct CLI contract.
6. Phase 4 `loc_service` wrapper around the proven direct engine.
7. Phase 5 watcher + live incremental updates.
8. Phase 6 hardening.
