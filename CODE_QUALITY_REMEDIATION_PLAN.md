# LOC Code Quality Remediation Plan

Date: 2026-05-13

## Purpose

LOC currently builds and the tests pass, but the codebase has several areas that
will not hold up well under sustained open-source scrutiny: broad platform
branches, duplicated parsing/IO logic, monolithic command handlers, dormant
contract fields, and a few likely correctness gaps that existing tests do not
cover.

This plan identifies the issues and gives an execution order for addressing
them without mixing quality work with unrelated behavior changes.

## Quality Bar

- Keep `#ifdef _WIN32` and Linux-specific code inside narrow platform modules.
- Prefer reusable platform and filesystem helpers over ad hoc OS calls.
- Keep command handlers small enough to reason about locally.
- Centralize contract constants, JSON writing, path containment, ignore rules,
  and binary artifact readers.
- Avoid hidden global output state and global mutable mode.
- Preserve current human LOC counting/search behavior unless an explicit test
  says the behavior is intentionally changing.
- Add a regression test for every bug-shaped cleanup.

## Findings

### P0 - Potential Correctness Bugs

1. MCP wrappers appear out of sync with strict agent CLI grammar.
   - `mcp/loc_mcp_python/src/loc_mcp/server.py:94` prepends `--root=<root>`
     before `--agent:<cmd>`.
   - `mcp/loc_mcp_python/src/loc_mcp/server.py:360` and
     `mcp/loc_mcp_node/src/index.js:316` use `--flag=value` forms.
   - `src/loc_agent.cpp:2173` only parses flags after `--agent:<cmd>` and only
     supports separated flag values such as `--root <path>`.
   - `loc_complete` passes the partial as a positional argument in both MCP
     wrappers, but `ParseAgentRequest` rejects positional arguments.
   - Address by updating wrappers to emit canonical `--agent:<cmd> --root <path>
     --flag <value>` forms and adding MCP-to-CLI argument tests.

2. Linux IPC is still a stub while endpoint generation returns a Windows pipe.
   - `src/loc_ipc.cpp:230` defines Linux stub classes.
   - `src/loc_ipc.cpp:287` returns `\\.\pipe\...` unconditionally.
   - This conflicts with the WSL/Linux service contract and means service mode
     cannot be trusted on Linux even if the rest of the code compiles.
   - Address with a Unix-domain-socket implementation behind the same
     `IpcServer`/`IpcClient` interface, and move endpoint naming into platform
     helpers.

3. Scanner metadata uses a Windows-only stat path.
   - `src/loc_scanner.cpp:336` uses `struct __stat64` and `_wstat64` outside a
     platform adapter.
   - Address with `loc_platform::StatFile` or a standard `std::filesystem`
     metadata helper that returns size and mtime consistently on Windows and
     Linux.

4. Contract constants are split and inconsistent.
   - `include/loc/format_constants.h` defines magic/version constants such as
     `LOCF` and `LOCL`.
   - `src/loc_schema.h`, `src/loc_builder.cpp`, and `src/loc_persist.cpp` use
     separate numeric literals such as `0x46494C45` and `0x49434F4C`.
   - Address by making one header the source of truth for artifact names,
     versions, magic values, hard caps, and protocol strings.

5. Some documented agent fields are accepted but not implemented.
   - `src/loc_agent.cpp:2253` parses `--terms-file`, but `RunQuery` only uses
     `request.terms`.
   - `src/loc_cli_contract.h:78` keeps deprecated positional `args`.
   - `src/loc_cli_contract.h:100` has output sink fields that are not wired.
   - Address by either implementing the fields with tests or removing them from
     the active request model and docs.

6. Numeric parsing and truncation math can silently wrap.
   - `src/loc_agent.cpp:76` casts `strtoul` directly to `uint32_t`.
   - `src/loc_agent.cpp:1500` and `src/loc_agent.cpp:1727` compute
     `max_tokens * 4` in `uint32_t`.
   - Address with checked parsing, checked multiplication, and explicit errors
     for out-of-range values.

### P1 - Architecture and DRY Issues

1. Agent command execution is too monolithic.
   - `src/loc_agent.cpp` is about 90 KB and contains parsing, filesystem
     walking, index loading, JSON output, service serialization, and command
     execution.
   - `RunQuery` spans several responsibilities: readiness, build-if-missing,
     live text scan, indexed symbol lookup, filtering, output formatting, and
     truncation.
   - Address by splitting into request parsing, query/read services, shared
     response writers, and command adapters.

2. Service mode does not use the service snapshot as the hot query path.
   - `src/loc_service_runtime.cpp` builds and publishes `LoadedIndex`.
   - `HandleRequest` then calls `ExecuteAgentRequest(req, out)`, which routes
     through direct-mode command handlers and reloads filesystem artifacts.
   - Address by making service handlers consume `LoadedIndex` directly and
     reserving direct-mode loaders for direct CLI execution.

3. Output redirection blocks concurrency and is fragile.
   - `src/loc_agent.cpp:2369` redirects global `std::cout` under a static mutex.
   - That serializes service requests and risks broken output if future command
     handlers introduce concurrent writes.
   - Address by passing an explicit `std::ostream&` or response writer through
     every command implementation.

4. File table reading is duplicated.
   - `src/loc_agent.cpp:331` and `src/loc_service_runtime.cpp:51` each implement
     a files table reader.
   - Address by moving this to `loc_persist` or a new `loc_file_table` module
     with one hardened reader and tests for malformed files.

5. Path containment and ignore rules are duplicated.
   - `src/loc_agent.cpp:633` has path containment logic.
   - `src/loc_agent.cpp:679`, `src/loc_scanner.cpp:406`, and
     `src/loc_watcher.cpp:28` each define skip logic.
   - Address with a `ProjectPaths`/`IgnorePolicy` helper shared by scanner,
     agent `ls/tree/query`, watcher, and tests.

6. Language tables and symbol heuristics are duplicated.
   - `loc.cpp` owns human-mode extension/comment/function patterns.
   - `src/loc_scanner.cpp` owns a separate language id and symbol extraction
     table.
   - `src/loc_agent.cpp` and `loc.cpp` each own role classification heuristics.
   - Address by centralizing language metadata and exposing small APIs for human
     counting, scanner extraction, role filtering, and docs.

7. Platform-specific implementations are too large in mixed files.
   - `src/loc_watcher.cpp` has one Windows implementation and one Linux
     implementation in the same translation unit.
   - `src/loc_ipc.cpp` mixes Windows named pipes and Linux stubs in one file.
   - Address by using small factories in common code and moving platform bodies
     to `*_win.cpp` and `*_posix.cpp` files, or by expanding `loc_platform` to
     wrap the OS-specific primitives.

### P2 - Performance and Scalability Opportunities

1. Index building uses ordered maps and repeated string copies.
   - `src/loc_builder.cpp:98` uses `std::map<OccurrenceKey, vector<Position>>`
     keyed by symbol text plus file id.
   - This is deterministic but O(N log N) with many allocations.
   - Address with a hash aggregation keyed by interned symbol/file ids, then
     sort compact result vectors once for deterministic persistence.

2. Text search reads whole files without the same cap semantics as agent reads.
   - `src/loc_agent.cpp:929` walks the filesystem and `ReadFileToString` reads
     entire files.
   - Address with a streaming line scanner or a capped read helper that reports
     truncation/failure consistently.

3. `ls` and `tree` duplicate traversal logic.
   - `src/loc_agent.cpp:1261` and `src/loc_agent.cpp:1931` are nearly parallel
     implementations.
   - Address with a shared project walker that emits typed entries and lets each
     command format them differently.

4. Runtime constants are scattered.
   - `loc.cpp` uses `MAX_FILE_SIZE = 100 MB`.
   - `include/loc/format_constants.h` uses `kMaxIndexedFileBytes = 64 MiB`.
   - `src/loc_agent.cpp` uses local 100 MB read caps.
   - Address by routing all limits through the canonical constants header and
     exposing command-specific names when limits intentionally differ.

### P3 - Dead or Dormant Code

- `src/loc_agent.cpp:2124` defines `RunStub`, but dispatch no longer uses it.
- `src/loc_agent.cpp:625` defines `NormalizePathForComparison`, but no call
  sites remain.
- `src/loc_builder.cpp:217` has `BuildIncremental` as a stub.
- `src/loc_service_runtime.cpp:298` computes `payload_raw` but does not use it.
- `tests/runner.py:209` has a WSL placeholder that reports nothing actionable.

Address by removing dead helpers, converting intentional future hooks into
tracked plan items, and adding tests before deleting any compatibility surface.

## Remediation Phases

### Phase 0 - Guardrails Before Refactor

- Add tests that pin the current green behavior for human count/search,
  agent `query/read/ls/tree/check`, and MCP argument generation.
- Add a static quality check script that fails on:
  - `--flag=value` forms in MCP wrappers for strict CLI commands
  - new `#ifdef _WIN32` outside approved platform files
  - duplicate artifact magic literals outside the canonical constants header
  - unimplemented stubs in production code
- Do not refactor until this phase passes.

### Phase 1 - Platform and Contract Consolidation

- Expand `src/loc_platform.*` to cover:
  - process id/current process id
  - process liveness check
  - file stat metadata
  - endpoint path/name construction
  - UTF-8/UTF-16 conversions where Windows needs them
- Move IPC implementations into narrow platform files.
- Move watcher OS primitives behind small platform-specific implementations.
- Replace magic/version/file-name literals with canonical constants.
- Acceptance: high-level service, scanner, agent, and builder files contain no
  large OS-specific blocks.

### Phase 2 - Agent Execution and Service Snapshot Cleanup

- Introduce a response writer interface that replaces direct `std::cout` usage
  inside agent command handlers.
- Remove `std::cout` redirection from service mode.
- Split `RunQuery` into:
  - readiness resolution
  - indexed symbol lookup
  - live text scan
  - result truncation
  - output formatting
- Make service mode query the in-memory `LoadedIndex` snapshot directly.
- Acceptance: concurrent service requests do not serialize on output and do not
  reload the on-disk index per request.

### Phase 3 - Shared Filesystem, Ignore, and Language Modules

- Add a shared project walker used by scanner, agent `ls/tree`, and text search.
- Add one path containment helper that handles normalization, symlink policy,
  and relative `..` escapes predictably.
- Centralize language extension, comment style, symbol extraction, and role
  classification tables.
- Replace duplicated `LoadFilesTable` readers with one validated API.
- Acceptance: scanner, watcher, agent reads, and human search use the same
  ignore/path rules unless a caller explicitly opts out.

### Phase 4 - MCP Wrapper Repair

- Update Python and Node MCP wrappers to call strict CLI grammar exactly.
- Parse NDJSON responses correctly instead of assuming a single JSON object.
- Make `loc_index` call `--agent:index`, not `--agent:check`.
- Add wrapper tests that run against a fixture `loc` executable or a captured
  argument spy.
- Acceptance: every MCP tool emits the same command shape documented in
  `AGENTS_FORTOOL.md`.

### Phase 5 - Performance Tightening

- Replace map-based build aggregation with hash aggregation plus final sorting.
- Stream text search and large reads where possible.
- Add benchmark tests for:
  - indexing a large synthetic corpus
  - text search over many files
  - service warm query latency
  - direct vs service query latency
- Acceptance: no performance-sensitive path is accidentally O(N log N) where
  O(N) plus deterministic final sort is available.

### Phase 6 - Human `loc.cpp` Decomposition

- Move human CLI parsing, count/report, search, language metadata, and output
  into separate files.
- Replace global mutable state with a small execution context.
- Keep `loc.cpp` as an entrypoint and dispatch layer only.
- Acceptance: human behavior tests remain green and no new module exceeds a
  reviewable size without a clear reason.

## Completion Gate

This quality plan is complete when:

- All production stubs are removed or explicitly unsupported with tests.
- Canonical constants have one source of truth.
- Platform-specific code is confined to small adapters or platform-specific
  translation units.
- Service mode uses the active snapshot and does not redirect global output.
- MCP wrappers pass strict CLI contract tests.
- Windows tests pass.
- Linux/WSL build and service smoke tests pass or are explicitly blocked by a
  documented external dependency.
- New code review checks prevent reintroducing broad `#ifdef` blocks, duplicate
  magic literals, and dead production helpers.
