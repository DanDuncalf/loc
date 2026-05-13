# LOC Detailed Specification (v1)

Last updated: 2026-04-30

## 1. Mission

LOC will evolve from a LOC counter/search utility into a live codebase access layer for agents. Its v1 purpose is to replace raw blob listing, blob finding, blob reading, and repeated grep/open loops with:

- project-local persistent index (`.LOC/`)
- always-on service mode for real-time index updates and low-latency repeated queries
- token-aware live file, range, and scope reads
- deterministic machine-readable outputs for automation

LOC complements NCD by indexing and serving code symbols, scopes, files, and live content rather than only directories.

### 1.0 Product Positioning

LOC is the agent's preferred interface to a local codebase:

- It finds blobs by path, glob, text, symbol, and scope.
- It reads blobs as full files, bounded line ranges, byte ranges, outlines, signatures, snippets, or deduped scopes.
- It keeps an indexed map of the project live while the service is running.
- It gives agents compact structured answers first, then lets them request exact live content only when needed.

The index is not a secondary hint beside a separate blob reader. LOC owns both discovery and content retrieval.

### 1.0.1 NCD Alignment

LOC is a companion product to NCD (`NewChangeDirectory`), which is already complete and optimized for humans. LOC should align with NCD's interaction style where the domains overlap:

- Human mode is the default.
- Agent mode is explicit and uses `--agent:<cmd>`.
- Shared agent command names should have matching meanings where possible:
  - `query`: search the index
  - `ls`: list live filesystem contents
  - `tree`: show indexed hierarchy
  - `check`: report readiness, existence, stats, or service status
  - `complete`: emit completion candidates
  - `help`: show agent command help
  - `quit`: request graceful service shutdown
- Common flags should be consistent:
  - `--json`
  - `--limit N`
  - `--depth N`
  - `--pattern <glob>`
  - `--service-status`
  - `--stats`

LOC-specific commands may add code concepts (`outline`, `read`, `scope`, `index`), but they should still follow NCD's terse `--agent:<cmd>` style. Top-level subcommands may exist as aliases, but the documented agent interface should use `--agent:<cmd>`.

### 1.1 Why Agents Want LOC

Agents repeatedly need answers to questions like:

- "Where is `FooBar` defined?"
- "Show me every file and scope touching `applyPatch`."
- "Give me the surrounding function for these 20 symbols so I can plan an edit."
- "Find candidate edit targets without paying full `grep` cost across the repo each turn."
- "List files matching this path/glob without walking the tree in the prompt loop."
- "Read only lines 80-140 or the exact function body for this scope ID."

LOC exists to answer those questions with lower latency, lower token cost, and more structure than raw text search or raw blob access.

Why LOC instead of other tools:

- Versus `grep` or `rg`:
  - LOC is pre-indexed, symbol-aware, and returns structured per-symbol/per-file/per-scope data.
  - LOC can batch many symbol lookups in one request without repeated filesystem scans.
- Versus raw blob tools:
  - LOC can locate the right blob and return only the needed content slice.
  - LOC reports hashes, ranges, scope IDs, truncation, and extraction confidence with every content result.
- Versus NCD:
  - NCD answers "where is the directory/path?"
  - LOC answers "where is the symbol and what code surrounds it?"
- Versus parser-only workflows:
  - parser-only analysis can be more precise, but startup and repeated scans are costlier
  - LOC provides a fast candidate set and lightweight surrounding code retrieval

### 1.2 Primary Agent Workflows

The first production release must explicitly support these workflows:

1. Navigation:
   - Agent has one or more exact names and needs files + locations immediately.
2. Edit planning:
   - Agent has a change target and needs surrounding function/class bodies before deciding how to patch.
3. Refactor blast-radius estimation:
   - Agent batches many names and wants occurrence counts and touched files before editing.
4. Code review support:
   - Agent checks where a new/changed symbol is declared, reused, or shadowed.
5. Blob replacement:
   - Agent lists files, searches text, reads ranges, reads scopes, and reads full files through LOC.
6. Token-budgeted content retrieval:
   - Agent asks for outline/signature/snippet/scope/full content with explicit limits and continuation cursors.

### 1.3 When Agents Should Use LOC

Use LOC when:

- the agent already knows one or more exact symbol names
- the agent wants structured file/line/scope output rather than raw matching lines
- the agent needs deduped surrounding code for many occurrences
- the same project will be queried repeatedly in one session
- the agent needs deterministic low-noise output suitable for downstream automation
- the agent needs to list, find, or read code blobs without paying for whole-file exploration
- the agent needs line, byte, hash, and truncation metadata with returned content

Use LOC as the primary codebase access tool even when:

- the search target is arbitrary prose, comments, or regex text rather than symbols
- the agent does not know the exact spelling of the identifier
- the agent needs live file content, not only indexed metadata

In these cases, agents should use LOC's text search, file listing, outline, and live read commands rather than a separate blob reader.

Do not treat LOC's symbol metadata as semantic proof when:

- semantic resolution is required across overloads, imports, or type systems that v1 does not model
- extraction mode is `heuristic` or `none`
- the service reports `building`, `repairing`, `degraded`, or `corrupt`

Recommended agent pattern:

1. Use LOC to get candidate files, symbols, scopes, or text matches fast.
2. Inspect returned readiness, extraction, truncation, and hash metadata.
3. Use LOC live read commands for the exact content slice before editing.

### 1.4 Agent Trust Model

Agent-facing invariant:

- LOC must not return known out-of-date indexed results as successful ready results.
- While the service is running, the filesystem watcher updates the active index in real time.
- If watcher events overflow, queue lag appears, or a reconciliation scan detects drift, LOC enters `repairing` or `degraded` and either waits, repairs, or returns an explicit not-ready/error response.
- Live content reads are served from the current file contents and include content hash metadata.

LOC results are intentionally tiered by extraction and content source:

- `parser` extraction:
  - suitable as primary navigation data
- `heuristic` extraction:
  - suitable as candidate discovery data
- `exact_text` search:
  - suitable for text/prose/comment discovery, not semantic resolution
- `live_read` content:
  - authoritative file content at the time of read, bounded by returned hash and range metadata

Every machine-readable query response must include enough state for an agent to make that choice without guessing.

## 2. Product Requirements

### 2.1 Functional Requirements

- Create `.LOC` folder in each indexed project root.
- Scan source files and extract variable/function/class-like symbols.
- Run a resident service that watches filesystem changes and updates the active index in real time.
- Treat a known out-of-date index as a repair condition, not a valid successful query state.
- Store one uncompressed copy of each unique symbol string in a string pool.
- Maintain:
  - hash map lookup path for fast symbol -> postings
  - sorted doubly linked list for deterministic ordered traversal
- For each symbol occurrence, store:
  - file path/URI
  - occurrence count per file
  - line, character, and byte-offset positions
- Support query over list of symbols with optional:
  - surrounding lines (`before`, `after`)
  - surrounding code (`function`, `class`, or auto scope)
  - dedupe so one function/class is returned once even when symbol appears many times
- Support blob-equivalent codebase access:
  - list files by path prefix, glob, extension, language, and ignore policy
  - find files by name/path
  - search arbitrary text/regex in live indexed files
  - read full file content with byte/token caps
  - read line ranges and byte ranges
  - read scope bodies by `scope_id`
  - return outlines/signatures without full bodies
- Provide resident service with file watcher and concurrent query/read support.
- Report query readiness, extraction mode, content source, live hashes, partial/degraded state, and truncation in machine-readable output.
- Support explicit agent controls such as `build-if-missing`, `wait-for-ready`, `repair-if-needed`, and `require-ready`.
- Support Windows and Linux.

### 2.2 Non-Functional Requirements

- High throughput and low latency for warm in-memory query path.
- Minimal lock contention in query fast path.
- Crash-safe persistence (atomic replacement of index files).
- Strictly versioned wire and on-disk formats.
- Stable, script-friendly output defaulting to stdout.
- Predictable enough that an agent can consume LOC without parsing prose.
- Service-backed queries should normally observe a live index; non-ready states must be explicit and machine-readable.
- Content retrieval must support bounded output so agents can stay within token budgets.

## 3. Assumptions and Clarifications

- Microsecond response target applies to hot in-memory lookup path, not process startup or full text snippet extraction from disk.
- The first production version supports exact symbol matching; fuzzy/wildcard lookups are optional follow-on features.
- String identity is byte-exact UTF-8 symbol text after normalization policy (see section 6.2).
- URI representation uses file URIs in output for cross-platform consistency.
- The live index guarantee applies while the resident service is running and healthy. Direct one-shot CLI mode must validate or repair before returning ready indexed results.
- Watcher overflow, service startup reconciliation, and filesystem race windows are handled as `repairing` or `degraded` states, not as acceptable ready success states.

## 4. Architecture Overview

LOC has 3 execution modes:

1. Direct CLI mode:
   - command opens `.LOC` index, validates readiness, repairs if requested, then answers query/read commands.
2. Service-backed CLI mode:
   - command sends request to local LOC service and streams response.
3. Service daemon mode:
   - watches files, updates index incrementally in real time, serves queries and live reads concurrently.

Core components:

- Scanner: file enumeration, filtering, parsing, symbol extraction.
- Index Builder: string interning + pooled nodes + postings assembly.
- Query Engine: symbol/text/path lookup + formatting + optional context/scope extraction.
- Live Reader: bounded full-file, range, outline, and scope reads from current file contents.
- Persistence Layer: read/write `.LOC` format with atomic commits.
- Service Runtime: IPC, worker pools, background rebuild/watch pipeline.

### 4.1 Agent-Facing Execution Model

Agent interactions with LOC should follow one of 4 paths:

1. Query/read hot service snapshot:
   - preferred for repeated lookups in active repos
   - watcher keeps the index current with live filesystem edits
2. Query/read direct local snapshot:
   - valid for one-shot commands after readiness validation or repair
3. Query/read during repair:
   - LOC waits when policy allows, or returns a machine-readable not-ready response
4. Query/read blocked on missing/corrupt index:
   - LOC returns actionable machine-readable error and suggested remediation

Implementation requirement:

- LOC must never silently downgrade from "ready live structured index" to "best-effort grep-like scan" in the same command.
- LOC must never serve known out-of-date indexed results as successful ready results.
- If LOC cannot satisfy the indexed contract, it must say so explicitly in machine-readable output.
- Live read commands must read current file content and report content hash/range metadata.

## 5. `.LOC` Directory Layout

```
.LOC/
  manifest.json
  index-v1.bin
  files-v1.bin
  lineidx-v1.bin
  service/
    lock
    endpoint.txt
    metrics.json
  logs/
    loc-service.log
```

### 5.1 `manifest.json`

- schema version
- index build time
- index generation
- root fingerprint
- root URI
- extraction profile
- per-language extraction mode summary
- generator version
- checksum references for binary files
- last full scan time
- last incremental scan time
- index state (`ready|building|repairing|partial|degraded|corrupt`)
- watcher health state
- dirty path count estimate
- source file count
- skipped file count and reason counters

### 5.2 Live Readiness and Health State

The manifest and service status must expose a normalized readiness model:

- `missing`:
  - no usable `.LOC` snapshot exists
- `building`:
  - initial or replacement snapshot is in progress
- `ready`:
  - snapshot is internally consistent, watcher is healthy, and no drift is known
- `repairing`:
  - source tree drift was detected and LOC is reconciling before it can claim `ready`
- `partial`:
  - snapshot is readable but some files/languages were skipped or failed extraction
- `degraded`:
  - watcher overflow, queue lag, or another operational issue requires repair before LOC can claim complete coverage
- `corrupt`:
  - snapshot failed validation and should not be trusted

Implementation details:

- direct CLI reads `manifest.json` first and emits state in the first response object
- service keeps an in-memory health snapshot and publishes it on every `begin` message
- `doctor` and `service status` must report these same states verbatim
- any command returning indexed locations as authoritative must be in `ready` state or must first repair/wait according to policy
- content reads in non-ready states may still be served as `live_read` if they do not depend on out-of-date indexed coordinates; reads by `scope_id` require the scope index to be ready or repaired

## 6. Data Model

## 6.1 Core IDs

- `string_id` (`uint32`)
- `symbol_id` (`uint32`)
- `file_id` (`uint32`)
- `position_id` (`uint32`)
- `scope_id` (`uint32`)

Using 32-bit IDs reduces memory footprint and improves cache locality for typical project sizes.

### 6.2 String Pool

Constraints:

- each unique symbol text appears once in pool bytes
- pool is append-only during a build epoch
- pool entries are null-terminated for fast debug reads, length-tracked for binary safety

Record:

- `offset` (into pool)
- `length`
- `hash64` (precomputed)

Normalization:

- UTF-8 required in persisted index
- invalid UTF-8 source bytes are skipped from symbol extraction in v1
- case sensitivity is configurable per query; canonical storage keeps original bytes

### 6.3 Symbol Index Structures

#### 6.3.1 Hash Map

Mapping:

- key: `string_id`
- value: `symbol_id` or pointer/offset to symbol entry

Implementation target:

- open addressing (Robin Hood or Swiss-table style) for cache-efficient probe chains
- load factor target <= 0.80

#### 6.3.2 Sorted Doubly Linked List

Ordering:

- lexical by symbol bytes, then by `string_id` tie-breaker

Node fields:

- `prev_symbol_id`
- `next_symbol_id`

Use cases:

- deterministic export order
- prefix-range traversal
- debug and validation sweeps

### 6.4 Symbol Entry

Fields:

- `symbol_id`
- `string_id`
- `kind_mask` (function/variable/class/other bitset)
- `first_posting_id`
- `posting_count`

### 6.5 Posting and Position Records

Posting (symbol+file aggregate):

- `posting_id`
- `symbol_id`
- `file_id`
- `occurrence_count`
- `positions_begin`
- `positions_count`
- `scope_refs_begin`
- `scope_refs_count`

Position:

- `line` (`uint32`, 1-based)
- `character` (`uint32`, 1-based UTF-8 character index in line)
- `byte_offset` (`uint64`, file-absolute)

Scope reference (for surrounding-code):

- `scope_id`
- `first_line`
- `last_line`
- `scope_kind` (`function|class|module|block`)

### 6.6 File Table

Per file metadata:

- `file_id`
- `uri_offset` + `uri_length` (string pool or file-path pool)
- `size_bytes`
- `mtime_ns`
- `content_hash64`
- `language_id`
- `extraction_mode` (`parser|heuristic|none`)
- `file_status` (`indexed|skipped|parse_failed|binary|oversize`)
- `last_index_generation`
- `parse_error_count`

### 6.7 Line Index Table

For each `file_id`, store line start byte offsets to enable fast context extraction:

- `line_starts_begin`
- `line_count`

## 6.8 Memory Pooling

Required pooled allocators:

- string pool arena (large contiguous segments)
- symbol entry pool
- hash bucket array
- list node pool (or integrated in symbol entry)
- posting pool
- position pool
- scope pool

Allocator strategy:

- arena pages sized as powers of two (e.g., 64KB to 4MB tiers)
- no per-object `new/delete` on hot path
- free lists used only for mutable live service updates

## 7. Concurrency Model

## 7.1 Thread Roles

- Query threads (read-mostly)
- Index build threads (write-heavy)
- Watcher thread(s)
- Service control thread

### 7.2 Locking Strategy

- Readers use immutable snapshot pointer (`active_index`).
- Writers build a new snapshot off-thread.
- Commit swaps `active_index` atomically (RCU-style pointer swap).
- Old snapshots are reclaimed after grace period/refcount reaches zero.

Minimal lock goals:

- Query path lock-free after snapshot pointer load.
- Shared locks only for optional mutable metrics counters.
- Writer serialization only around commit and manifest update.

### 7.3 Race Safety Rules

- No mutable shared structures accessed by query threads.
- All write operations happen in new snapshot memory arena.
- Atomic publish order:
  - write snapshot files
  - fsync
  - atomically update manifest pointer/version
  - atomic in-memory pointer swap

## 8. Indexing Pipeline

1. Enumerate files (respect ignore rules).
2. Detect language profile.
3. Token/symbol extraction.
4. Build per-file symbol occurrences.
5. Merge per-thread batches into global build snapshot.
6. Sort + finalize structures.
7. Persist `.LOC` artifacts atomically.

Implementation details:

- each worker thread produces per-file symbol batches in thread-local arenas
- global merge stage interns unique strings into final build arenas
- finalization stage computes:
  - lexical ordering for linked-list traversal
  - posting compaction
  - scope dedupe hashes
  - manifest counters and health summaries
- persist stage writes new snapshot under temp names and atomically swaps manifest last

### 8.1 Symbol Extraction Strategy

v1 extraction tiers:

- Tier 1: fast heuristic tokenizer/regex-based extraction for broad language coverage.
- Tier 2: parser adapters for higher fidelity (optional, prioritized per language adoption).

For "surrounding code":

- derive scope boundaries via parser adapter where available
- fallback to brace/indent heuristics where parser unavailable

## 9. Query Semantics

Input:

- command type (`find_symbol`, `find_text`, `list_files`, `outline`, `read_file`, `read_range`, `read_scope`)
- list of symbols, patterns, paths, or scope IDs
- options: context-lines, surrounding-code mode, dedupe mode
- readiness policy
- truncation limits
- verification policy

Output (per symbol):

- found/not found
- per file match groups
- positions
- optional snippets
- optional deduped scopes
- extraction, readiness, content-source, hash, and truncation metadata sufficient for agent trust decisions

Dedupe behavior:

- if symbol appears 3 times in same function, return one function entry when `--surrounding-code` is active
- still report raw occurrence count in stats

Blob-compatible read behavior:

- `read_file` returns current file content subject to byte/token caps.
- `read_range` returns current file content for a line range or byte range.
- `read_scope` resolves a `scope_id` through the ready live index, then reads current file content for that scope range.
- every read response includes `content_hash`, `size_bytes`, `start_line`, `end_line`, `truncated`, and optional continuation cursor.
- default read mode for agents should be `outline` or bounded `scope`, not full file.

### 9.1 Agent Request Model

Normalized request fields:

```json
{
  "version": "1",
  "request_id": "uuid",
  "command": "query",
  "payload": {
    "root": "file:///repo",
    "symbols": ["Foo", "Bar"],
    "case_sensitive": true,
    "context_before": 2,
    "context_after": 3,
    "surrounding_code": "function",
    "dedupe_surrounding": true,
    "readiness_policy": "wait_for_ready",
    "verify_live": "stat",
    "max_files_per_symbol": 100,
    "max_positions_per_file": 1000,
    "max_tokens": 1200
  }
}
```

Readiness policy values:

- `build_if_missing`:
  - create initial index if absent
- `wait_for_ready`:
  - wait for active build/repair to finish up to the configured timeout
- `repair_if_needed`:
  - perform synchronous reconciliation if drift or watcher overflow is detected
- `require_ready`:
  - fail if state is not `ready`

LOC does not define a success mode that serves known out-of-date indexed results for v1 agent workflows. A known out-of-date index is `repairing` or `degraded`, and the command must wait, repair, or fail explicitly.

Verification policy values:

- `none`
- `stat`:
  - compare current file metadata to indexed metadata before returning snippet/scope
- `file`:
  - reopen file and validate snippet offsets before returning snippet/scope

### 9.2 Agent Response Schema

Every NDJSON query stream must use these message types:

- `begin`
- `warning`
- `result`
- `end`
- `error`

`begin` object fields:

- `type`
- `request_id`
- `root`
- `index_generation`
- `index_state`
- `watcher_state`
- `readiness_policy`
- `service_mode` (`direct|service`)
- `source`
  - `snapshot_path`
  - `build_time`
  - `last_incremental_scan`
  - `language_summary`

`result` object fields:

- `type`
- `request_id`
- `symbol`
- `symbol_found`
- `symbol_kind_mask`
- `truncated`
- `files`

Per-file result fields:

- `uri`
- `file_id`
- `language`
- `extraction_mode`
- `file_status`
- `occurrence_count`
- `positions`
- `surrounding`
- `verification_state`
- `content_source` (`index_metadata|live_read`)
- `indexed_hash` (optional)
- `live_hash` (optional)

Per-position fields:

- `line`
- `character`
- `byte_offset`

Per-surrounding block fields:

- `scope_kind`
- `scope_name`
- `start_line`
- `end_line`
- `content`
- `deduped`
- `scope_hash`

`warning` object fields:

- `type`
- `request_id`
- `code`
- `message`
- `impact`

Required warning codes:

- `index_partial`
- `index_degraded`
- `index_repairing`
- `results_truncated`
- `verification_failed`

`end` object fields:

- `type`
- `request_id`
- `symbol_count`
- `result_count`
- `warning_count`
- `timing`
  - `lookup_us`
  - `format_us`
  - `total_us`

Implementation details:

- `begin` must be emitted before any expensive file-context reads so agents can bail out early
- `warning` messages are non-fatal and must appear before or alongside affected `result` messages
- `truncated` becomes `true` whenever any configured result cap is hit
- `content` is UTF-8 text with original line endings normalized to `\n` in machine-readable output

### 9.3 Agent Fallback Rules

Recommended automatic behavior:

- `missing` + `build_if_missing`:
  - build index, then continue query
- `missing` + no build flag:
  - return `index_missing`
- `repairing` + `wait_for_ready`:
  - wait for repair to finish, then continue query
- `repairing` + `repair_if_needed`:
  - run reconciliation synchronously when possible, then continue query
- `repairing` + `require_ready`:
  - fail with `index_not_ready`
- `partial` or `degraded`:
  - return warning/error according to command risk; never silently claim full coverage
- `corrupt`:
  - return error and suggested rebuild command

For high-risk edit agents:

1. query LOC with `repair_if_needed` or `wait_for_ready`
2. inspect `extraction_mode`
3. read the final target through LOC (`read_scope`, `read_range`, or `read_file`) before patching

### 9.4 Example NDJSON Query

```json
{"type":"begin","request_id":"r1","root":"file:///repo","index_generation":42,"index_state":"ready","watcher_state":"healthy","readiness_policy":"wait_for_ready","service_mode":"service","source":{"snapshot_path":"file:///repo/.LOC/index-v1.bin","build_time":"2026-04-30T17:02:11Z","last_incremental_scan":"2026-04-30T17:10:03Z","language_summary":{"cpp":"parser","py":"heuristic"}}}
{"type":"result","request_id":"r1","symbol":"ApplyPatch","symbol_found":true,"symbol_kind_mask":["function"],"truncated":false,"files":[{"uri":"file:///repo/src/patch.cpp","file_id":17,"language":"cpp","extraction_mode":"parser","file_status":"indexed","occurrence_count":3,"positions":[{"line":88,"character":6,"byte_offset":2011}],"surrounding":[{"scope_id":"scope:17:80:124","scope_kind":"function","scope_name":"ApplyPatch","start_line":80,"end_line":124,"content":"std::string ApplyPatch(...) {\\n...\\n}","deduped":true,"scope_hash":"9c2d","content_source":"live_read","live_hash":"sha256:..."}],"verification_state":"stat_ok"}]}
{"type":"end","request_id":"r1","symbol_count":1,"result_count":1,"warning_count":0,"timing":{"lookup_us":37,"format_us":22,"total_us":88}}
```

## 10. CLI API

## 10.1 Commands

LOC has two CLI personalities:

- human mode: default, readable, concise, and allowed to be interactive
- agent mode: explicit `--agent:<cmd>`, stable output, no prompts, no TUI

### 10.1.1 Human Mode

Human mode adopts the rearchitected CLI: the first positional argument is always a locate term; counting is explicit via `--count`, `--summary`, or `--tree`.

```text
loc <term> [path] [locate-options]
loc <term> --path <path> [locate-options]

loc --count [path] [count-options]
loc --summary [path] [count-options]
loc --tree [path] [count-options]

loc -r [root]                         Rebuild/repair the project index
loc -c                                Edit LOC configuration
loc -v | --version                    Print version
loc -? | --help                       Show human help
```

Human locate options:

```text
--path <path>
--files
--context [N]
--before N, -bN
--after N, -aN
--scope function|class|block
--block-levels N
--kind auto|symbol|text|file|function|variable|class
--role all|definition|assignment|read
--glob
--case-sensitive
--no-lines
--no-marker
--no-comments
```

Count options:

```text
--count [path]
--summary [path]
--tree [path]
--depth N, -dN
```

Human options should use NCD-style short forms where the meaning overlaps:

- `-i`, `--hidden`: include hidden files/directories
- `-a`, `--all`: include all normally filtered files
- `-z`, `--fuzzy`: fuzzy matching where supported
- `-d`, `--depth`: depth limit

### 10.1.2 Agent Mode

Agent mode should be the primary documented machine interface, aligned with NCD's `--agent:<cmd>` convention. All agent commands use strict flag-based grammar — no positional roots, terms, paths, or files.

```text
loc --agent:query --term <term> --root <path> [query-options]
loc --agent:query --term <term> --term <term> --root <path> [query-options]
loc --agent:query --terms-file <file> --root <path> [query-options]
loc --agent:ls --root <path> [--path <path>] [ls-options]
loc --agent:tree --root <path> [--path <path>] [tree-options]
loc --agent:outline --root <path> --file <file> [outline-options]
loc --agent:read --root <path> --file <file> [read-options]
loc --agent:scope --root <path> --scope-id <scope-id> [read-options]
loc --agent:check --root <path> [check-options]
loc --agent:complete --partial <text> --root <path> [complete-options]
loc --agent:index --root <path> [index-options]
loc --agent:quit [--json]
loc --agent:help
```

Agent rules:

- No command accepts an optional positional root.
- No command infers root from a search term or path argument.
- `--root` is required for all project-scoped agent commands except `help` and `quit`.
- `--path` is project-relative.
- `--file` is project-relative.
- Path normalization must reject `..` escapes outside `--root`.
- Multiple query terms are represented by repeated `--term` flags or a `--terms-file`.

Query options:

```text
--kind auto|function|variable|class|text
--role all|definition|assignment|read
--case-sensitive
--context-before N
--context-after N
--limit N
--max-tokens N
--max-bytes N
--max-files-per-symbol N
--max-positions-per-file N
--json
```

Ls/tree options:

```text
--depth N
--pattern <glob>
--dirs-only
--files-only
--flat
--json
```

Read options:

```text
--lines A:B
--bytes A:B
--max-tokens N
--max-bytes N
--json
```

Check options:

```text
--index-age
--stats
--service-status
--json
```

Complete options:

```text
--kind symbol|file|scope|auto
--limit N
--json
```

Index options:

```text
--full|--incremental
--wait
--json
```

Examples:

```text
loc --agent:query --term ApplyPatch --root . --kind symbol --json
loc --agent:query --term ApplyPatch --term RunBatch --root . --json
loc --agent:ls --root . --path src --depth 2 --pattern "*.cpp" --json
loc --agent:read --root . --file src/app.cpp --lines 80:140 --json
loc --agent:check --root . --stats --service-status --json
```

Top-level subcommands such as `loc query`, `loc read`, or `loc outline` may exist as compatibility aliases, but docs and tests should treat `--agent:<cmd>` as the canonical agent API.

### 10.1.3 Service Commands

Service wrappers should mirror NCD's separate service entry point:

```text
loc_service start [root] [-init] [--watch] [--threads N] [--endpoint <uri>]
loc_service stop [--endpoint <uri>]
loc_service status [--endpoint <uri>] [--json]
```

The main `loc` command may auto-connect to the service when available, as NCD does, while still supporting validated direct mode when the service is unavailable.

### 10.2 Output Defaults

- human default: readable text to `stdout`
- agent default: compact non-interactive text to `stdout`, matching NCD's agent style
- `--json`: structured machine output
- service protocol: streamed JSON/NDJSON envelopes internally
- non-zero exit for protocol, parse, or internal errors

### 10.3 Error Envelope

All machine-readable failures include:

- `type: "error"`
- `code`
- `message`
- `request_id` (if available)
- `details` (optional)

Standard query error codes:

- `index_missing`
- `index_not_ready`
- `index_corrupt`
- `repair_required`
- `repair_timeout`
- `protocol_version_mismatch`
- `verification_failed_hard`
- `invalid_symbol_request`
- `invalid_read_request`

## 11. Service Protocol

Transport:

- local IPC (recommended):
  - Linux: Unix domain socket
  - Windows: named pipe
- same request/response schema across both OSes

Request envelope:

```json
{"version":"1","request_id":"uuid","command":"query|read|outline|list_files|find_text","payload":{...}}
```

Response envelope (streamed NDJSON):

```json
{"type":"begin","request_id":"uuid","meta":{...}}
{"type":"result","request_id":"uuid","symbol":"Foo","files":[...]}
{"type":"end","request_id":"uuid","stats":{...}}
```

Versioning:

- protocol major mismatch -> explicit `version_mismatch` error

Implementation details:

- one request per connection is acceptable for v1 and keeps the server simpler
- service worker reads request, snapshots `active_index`, executes lookup/read, streams response, then releases snapshot
- read requests that access file content must open current files on disk and include live hash/range metadata
- named-pipe/Unix-socket handlers must enforce request size caps before allocation
- response writing must be chunked so large surrounding-code payloads do not require a single contiguous output buffer

## 12. Output Sink Options

`--out stdout`:

- immediate stream to caller

`--out file:<path>`:

- atomic write: temp file + rename

`--out http:<url>`:

- POST structured JSON or streamed JSON payload
- configurable timeout/retry/backoff
- optional auth headers via environment variables

Recommendation:

- keep stdout as default for agent interoperability
- use file/http sinks only when requested for workflow integration

Implementation details:

- `stdout` is the reference behavior; other sinks must preserve object ordering
- `file:` writes exactly what `stdout` would have emitted
- `http:` posts either one JSON document or the streamed JSON envelope used by the service protocol
- HTTP sink failures must never be silently converted into stdout success

## 13. File Watcher Design

The watcher is part of the product contract, not an optional optimization. In service mode, LOC keeps the active index synchronized with live filesystem edits so agents can treat LOC as the current codebase access layer.

Live-index requirements:

- normal create/update/delete/rename events are applied incrementally
- changed paths are debounced, parsed, merged, and published through an atomic snapshot swap
- queries continue against the previous ready snapshot only until the changed path is known to affect the result; affected queries wait, repair, or return not-ready according to policy
- LOC does not claim `ready` after an overflow or missed-event signal until reconciliation completes
- full-file and range reads always read current file contents, even while symbol repair is in progress

## 13.1 Linux

- inotify recursive watch set
- detect `IN_Q_OVERFLOW`
- on overflow: enter `repairing` or `degraded`, schedule targeted rescan, escalate to full rescan if confidence is lost, and do not serve affected indexed results as `ready`

### 13.2 Windows

- ReadDirectoryChangesW/ReadDirectoryChangesExW with overlapped I/O
- when event buffer indicates overflow/insufficient details, enter `repairing` or `degraded` and rescan affected subtree

### 13.3 Coalescing and Debounce

- coalesce bursts by file path
- settle window (default 100-300ms) before rebuild
- preserve causality for rename/move sequences

## 13.4 Service Restart Reconciliation

- after service restart, perform reconciliation scan against manifest baseline
- detect drift and repair before serving "ready" status

## 14. Performance Targets and Metrics

## 14.1 Latency SLOs (hot path)

- In-process query engine (1 symbol, warm cache, no context):
  - p50 <= 50 microseconds
  - p95 <= 200 microseconds
- Service round-trip local IPC (same query):
  - p50 <= 250 microseconds
  - p95 <= 1.5 milliseconds

### 14.2 Throughput Targets

- >= 50k symbol lookups/sec/core in synthetic benchmark
- linear scale to at least 8 query threads before contention plateau

### 14.3 Instrumentation

- per-request timers
- queue depth
- snapshot generation id
- watcher lag
- rebuild durations
- memory pool usage and fragmentation indicators

## 15. Test Plan

## 15.1 Unit Tests

- string interning uniqueness and determinism
- hash/list consistency invariants
- posting/position encoding/decoding
- URI and offset conversions

### 15.2 Integration Tests

- end-to-end `index -> query` direct mode
- service lifecycle start/stop/status/query
- watcher-triggered incremental updates
- live file/range/scope reads with hash metadata
- output sinks (`stdout`, file, HTTP mock endpoint)
- agent workflow tests:
  - navigation
  - edit-planning
  - live-index repair/wait behavior
  - blob replacement through list/find/read commands
  - missing-index bootstrap

### 15.3 Race and Concurrency Tests

- concurrent query flood during repeated snapshot swaps
- simultaneous file churn + query load
- randomized cancellation timing
- lock-order assertion tests

Tooling:

- Linux: ThreadSanitizer builds for race detection
- Windows: long-run stress + fault injection + memory sanitizers available in toolchain

### 15.4 Fault Injection and Recovery

- crash during persist before manifest swap
- crash after manifest swap
- partial/corrupt index files
- watcher overflow storms

Expected behavior:

- previous valid snapshot remains usable
- service auto-recovers via rebuild when corruption detected

### 15.5 Benchmark Tests

- cold start vs warm service latency
- large repo scan time
- incremental update latency by change size
- query percentile reporting under mixed workloads
- agent batch-query latency with 1, 10, 100, and 1000 symbol inputs

## 16. Security and Robustness

- Treat indexed source as untrusted input.
- Bound memory growth (max symbols/file size/line length guards).
- Validate all external input (CLI, IPC, HTTP sink config).
- Avoid code execution in parsers; parser adapters must run in-process safe mode only.
- Do not expose service beyond localhost by default.

## 17. Compatibility and Versioning

- On-disk format versioned by major/minor in manifest.
- Protocol version in every service message.
- Backward-compatible additions allowed only as optional fields.
- Breaking changes require migration path:
  - auto rebuild
  - or dual-read transitional loader

## 18. Best Practices Incorporated from Existing Tools

- Structured line-oriented machine output (NDJSON style) with explicit message types.
- Protocol/version fields in streamed output to avoid schema ambiguity.
- restart/overflow detection patterns for file-watch streams.
- Separate fast immutable search snapshots from background indexing.
- Explicit support for URI + line/character coordinates for tool interoperability.

### 18.1 External Pattern Notes

- `ripgrep` JSON lines pattern:
  - message envelope with `type` + `data`
  - incremental streaming results rather than one giant payload
  - binary-safe text/bytes handling
- `Universal Ctags` JSON output:
  - one JSON object per line
  - explicit format version pseudo-tag pattern
  - scope-aware symbol fields (`scope`, `scopeKind`)
- `Sourcegraph Zoekt` indexing/search:
  - immutable shard-like indexed data and query-time pruning
  - UTF-8 indexing with offset mapping guidance
  - practical performance target framing for large corpora
- `Watchman` watcher model:
  - settle/defer flow to avoid thrashing during churn
  - restart and overflow/recrawl semantics
- `LSP` interoperability conventions:
  - URI-centric location data
  - line/character location contract for tools
  - JSON-RPC style protocol versioning discipline

## 19. Open Decisions Requiring Confirmation

1. Symbol scope of v1:
   - Only functions + variables + classes
   - Or include imports/macros/types/enums from day one?
2. Parser fidelity:
   - Heuristic extraction first (faster delivery)
   - Or parser-first for fewer false positives?
3. Service transport:
   - Raw OS IPC implementation
   - Or adopt a thin messaging library abstraction
4. HTTP sink behavior:
   - fire-and-forget best-effort
   - or delivery-guaranteed with retries + local spool queue
5. Microsecond target acceptance:
   - measured for lookup engine only
   - or includes full response rendering with context blocks?
