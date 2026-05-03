# LOC CLI Rearchitecture Plan

Date: 2026-05-02

This plan redesigns LOC's command-line interface around its current product
identity: LOC is a code locator first. Line counting remains supported, but it
is an explicit report mode rather than the default interpretation of a bare
path.

LOC has not been released, so this plan intentionally does not preserve the old
ambiguous human CLI. Existing capabilities should be preserved where useful, but
their access grammar may change.

## Decisions Already Accepted

- `loc` itself is the human verb. `loc foo` should mean "locate `foo`".
- A bare first positional argument is always a locate term, never a path to
  count.
- Line counting is a bonus/report feature accessed explicitly with `--count`,
  `--summary`, or `--tree`.
- Human mode can stay terse.
- Agent mode must be strict and deterministic, even if that makes it more
  verbose than human mode.
- Agent mode remains explicit with the NCD-style `--agent:<cmd>` command family.
- Human multi-term query syntax is not required. Batch/multi-term lookup belongs
  in agent mode.

## Goals

- Remove all ambiguity between locating code and counting lines of code.
- Keep the nice human command:

  ```text
  loc ApplyPatch
  ```

- Preserve existing LOC counting, summary, tree, text search, regex/glob search,
  context, whole-function, and block-surrounding capabilities through the new
  interface.
- Add requested human-facing result controls:
  - file-only output
  - surrounding-code output
  - kind filtering
  - definition / assignment / read filtering
- Make agent commands strict enough that an agent never has to infer whether a
  positional argument is a term, root, path, range, or output option.
- Keep NCD alignment where it matters:
  - human mode by default
  - explicit `--agent:<cmd>` for agent mode
  - shared agent command names where meanings overlap
  - shared flag names like `--json`, `--limit`, `--depth`, `--pattern`,
    `--stats`, and `--service-status`

## Non-Goals

- Do not add code mutation commands.
- Do not invent a second product surface outside LOC/NCD alignment.
- Do not preserve old ambiguous forms such as `loc src` meaning "count src" when
  `src` exists.
- Do not claim semantic certainty for `--role` results unless extraction mode
  supports it. Heuristic role classification must be labeled as heuristic.

## Interface Changes

This section lists CLI access changes for capabilities LOC already has or is
already specified to have.

### Human Locate Mode

Canonical grammar:

```text
loc <term> [path] [locate-options]
loc <term> --path <path> [locate-options]
```

Rules:

- The first positional argument is always the locate term.
- If a second positional argument is present, it is the search root/path.
- `--path <path>` is the explicit form of the second positional path.
- If both a second positional path and `--path` are supplied, return a usage
  error.
- If the path does not exist or is not readable, return a usage error.
- To search for a term containing spaces, the user quotes it:

  ```text
  loc "foo bar"
  ```

- Default path is the current directory.
- Default output is matching lines with file path, line number, and match marker.

Examples:

```text
loc ApplyPatch
loc ApplyPatch src
loc ApplyPatch --path src
loc "TODO|FIXME" src
loc "Get*Data" --glob
```

### Human Count and Report Modes

Canonical grammar:

```text
loc --count [path] [count-options]
loc --summary [path] [count-options]
loc --tree [path] [count-options]
loc --count [path] --summary
loc --count [path] --tree
```

Rules:

- `--count` explicitly runs the line-counting report.
- `--summary` implies count mode and prints the extension summary report.
- `--tree` implies count mode and prints the directory tree report.
- `--summary` and `--tree` may be combined.
- Path defaults to the current directory.
- Count/report mode never treats a positional path as a locate term.

Examples:

```text
loc --count
loc --count src
loc --summary src
loc --tree .
loc --count . --summary --tree
```

### Renamed Existing Search Controls

Current capabilities should move to explicit, regular option names:

| Existing behavior | New canonical form |
| --- | --- |
| Regex search term | `loc <term>` |
| Glob search term | `loc <term> --glob` |
| Case-sensitive search | `loc <term> --case-sensitive` |
| Lines before | `loc <term> --before N` or `-bN` |
| Lines after | `loc <term> --after N` or `-aN` |
| Whole containing function | `loc <term> --scope function` |
| Surrounding block | `loc <term> --scope block --block-levels N` |
| Hide line numbers | `loc <term> --no-lines` |
| Hide match marker | `loc <term> --no-marker` |
| Disable comment inclusion | `loc <term> --no-comments` |
| Directory depth limit | `loc --count <path> --depth N` or `-dN` |

Because LOC has not been released, old ad hoc human forms such as `function`,
`blockN`, `/tree`, `/summary`, and `--depth2` do not need to remain canonical.
The implementation may keep temporary aliases during development, but docs and
tests should use the canonical forms above.

### Strict Agent Contract

Agent mode must avoid optional positional meanings. The command identifies the
operation; flags identify all paths, roots, terms, ranges, and output choices.

Canonical agent grammar:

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
- `--root` is required for all project-scoped agent commands except `help` and
  `quit`.
- `--path` is project-relative unless explicitly documented otherwise.
- `--file` is project-relative unless explicitly documented otherwise.
- Path normalization must reject `..` escapes outside `--root`.
- Multiple query terms are represented by repeated `--term` flags or a
  `--terms-file`, not by ambiguous positionals.
- JSON output uses the same readiness, truncation, hash, extraction, and
  confidence vocabulary as `LOC_SPEC.md`.
- Compact output may exist, but agent JSON tests are the contract source of
  truth.

Examples:

```text
loc --agent:query --term ApplyPatch --root . --kind symbol --json
loc --agent:query --term ApplyPatch --term RunBatch --root . --json
loc --agent:ls --root . --path src --depth 2 --pattern "*.cpp" --json
loc --agent:read --root . --file src/app.cpp --lines 80:140 --json
loc --agent:check --root . --stats --service-status --json
```

## New Features

This section lists behavior that is not merely a CLI access change.

### File-Only Locate Output

Add:

```text
loc <term> --files
```

Behavior:

- Print each matching file once.
- Do not print matching lines or surrounding code.
- Preserve deterministic ordering.
- Include enough summary text for humans to know match count and truncation
  state if truncation occurs.

Agent equivalent:

```text
loc --agent:query --term <term> --root <path> --output files --json
```

If `--output files` is not desirable, use `--files` consistently in both human
and agent mode.

### Surrounding-Code Alias

Add:

```text
loc <term> --context
loc <term> --context N
```

Behavior:

- `--context` with no value uses a small default, recommended `2`.
- `--context N` is equivalent to `--before N --after N`.
- `--before` and `--after` remain available for asymmetric context.

This is mostly a convenience wrapper over existing before/after behavior, but it
needs tests because it changes parsing.

### Kind Filtering

Add:

```text
loc <term> --kind auto|function|variable|class|text
```

Behavior:

- `auto` is the default.
- `text` means textual regex/glob search.
- `function`, `variable`, and `class` prefer symbol-aware results when the index
  or extractor can provide them.
- When only heuristic extraction is available, human output must not imply full
  semantic certainty.
- Agent JSON must expose extraction mode and confidence/quality metadata.

### Role Filtering

Add:

```text
loc <term> --role all|definition|assignment|read
```

Behavior:

- `all` is the default.
- `definition` returns declarations/definitions where LOC can classify them.
- `assignment` returns writes/assignments where LOC can classify them.
- `read` returns non-write usages where LOC can classify them.
- Role classification must report whether it is parser-backed or heuristic.
- In heuristic mode, false positives and false negatives are expected; the UI
  should describe results as "classified as" rather than "proven".

Agent JSON additions:

```json
{
  "role": "definition|assignment|read|unknown",
  "role_confidence": "parser|heuristic|unknown"
}
```

The exact field names may be adjusted to match existing schema style, but the
contract must expose both classification and trust level.

## Final Human Help Shape

The implementation should update `loc --help` around this structure:

```text
loc - Locate code in the current project

Usage:
  loc <term> [path] [options]
  loc <term> --path <path> [options]

  loc --count [path] [count-options]
  loc --summary [path] [count-options]
  loc --tree [path] [count-options]

  loc --agent:<cmd> [options...]
  loc -? | --help
  loc -v | --version
```

Human locate options:

```text
--path <path>
--files
--lines
--context [N]
--before N, -bN
--after N, -aN
--scope function|class|block
--block-levels N
--kind auto|function|variable|class|text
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

Agent help must show only strict flag-based forms, not positional root
shortcuts.

## Multi-Agent Implementation Phases

The phases below are designed for parallel implementation. Each worker should
own the files it edits and avoid touching another worker's write set.

### Phase 1 - Contract and Parser Tests

Type: interface change

Owner suggestion: CLI/test worker

Likely files:

- `loc.cpp`
- `src/loc_agent.cpp`
- `src/loc_agent.h`
- `tests/test_phase3.cpp`
- new or existing parser-focused tests
- `README.md`
- `LOC_SPEC.md`
- `NCD_ALIGNMENT.md`
- `AGENTS_FORTOOL.md`

Tasks:

1. Define human parser structs for locate mode and count/report mode.
2. Define strict agent request structs using explicit `--root`, `--term`,
   `--path`, `--file`, `--scope-id`, and `--partial` fields.
3. Add parser tests before changing execution behavior.
4. Add negative parser tests:
   - `loc src` parses as locate term `src`, not count path.
   - `loc foo bad/path` errors when `bad/path` is intended as path and does not
     exist.
   - `loc --agent:query ApplyPatch .` is rejected.
   - `loc --agent:query --term ApplyPatch` is rejected without `--root`.
   - `loc --agent:read --root . src/app.cpp` is rejected without `--file`.
5. Update help text tests for strict agent forms.

Exit criteria:

- Parser tests pass.
- Help text no longer documents ambiguous human or agent grammar.

### Phase 2 - Human Locate and Count Dispatch

Type: interface change

Owner suggestion: human CLI worker

Likely files:

- `loc.cpp`
- human CLI tests/golden outputs

Tasks:

1. Replace filesystem-probing first positional logic.
2. Route `loc <term>` into locate/search mode.
3. Route `loc --count`, `loc --summary`, and `loc --tree` into count/report
   mode.
4. Preserve existing counting calculations and report formatting unless tests
   require minor label changes.
5. Preserve existing regex/glob/case-sensitive search behavior through the new
   parser.
6. Replace old whole-function and block access with `--scope` and
   `--block-levels`.
7. Keep `-bN`, `-aN`, `--no-lines`, `--no-marker`, and `--no-comments`.

Exit criteria:

- `loc ApplyPatch` searches current directory.
- `loc ApplyPatch src` searches under `src`.
- `loc --count src` counts lines under `src`.
- `loc --summary src` emits summary.
- `loc --tree src` emits tree.
- Existing count totals and search matches are unchanged for equivalent inputs.

### Phase 3 - Strict Agent CLI Migration

Type: interface change

Owner suggestion: agent CLI worker

Likely files:

- `src/loc_agent.cpp`
- `src/loc_agent.h`
- `src/loc_cli_contract.h` if present/current
- agent parser tests
- golden agent output fixtures

Tasks:

1. Replace positional root parsing with explicit `--root`.
2. Replace positional query term parsing with repeated `--term` and optional
   `--terms-file`.
3. Replace positional file/scope/partial parsing with `--file`, `--scope-id`,
   and `--partial`.
4. Add `--path` to `ls` and `tree`.
5. Ensure every project-scoped command validates `--root`.
6. Normalize and contain `--path` and `--file` under `--root`.
7. Update `--agent:help`.
8. Update all tests and golden fixture request strings to strict grammar.

Exit criteria:

- Old positional agent forms fail with usage errors.
- Strict agent forms execute.
- JSON outputs preserve existing readiness/truncation/hash fields.

### Phase 4 - File-Only and Context Convenience

Type: new feature plus parser convenience

Owner suggestion: locate output worker

Likely files:

- `loc.cpp`
- `src/loc_agent.cpp`
- output/golden tests

Tasks:

1. Add human `--files`.
2. Add human `--lines` if an explicit "matching lines" mode is useful beside
   `--files`.
3. Add human `--context` and `--context N`.
4. Map `--context N` to existing before/after extraction.
5. Add deterministic file-only output tests.
6. Add truncation/count metadata if output caps exist.
7. Decide whether agent mode uses `--files` or `--output files`; update schema
   and tests accordingly.

Exit criteria:

- `loc ApplyPatch --files` prints matching files once.
- `loc ApplyPatch --context 3` matches `-b3 -a3` behavior.
- Human and agent tests cover file-only results.

### Phase 5 - Kind Filtering

Type: new feature

Owner suggestion: symbol/query worker

Likely files:

- `loc.cpp`
- `src/loc_agent.cpp`
- scanner/index/query files as needed
- tests for function/class/variable/text classification

Tasks:

1. Add `--kind auto|function|variable|class|text` to human parser and strict
   agent parser.
2. Wire `text` to the existing text search path.
3. Wire `function` to existing function detection where available.
4. Add or expose class and variable extraction/filtering if not already present
   in the query path.
5. Preserve extraction mode metadata in agent output.
6. Label heuristic results clearly in human output when relevant.

Exit criteria:

- `loc Foo --kind function` returns function-like matches.
- `loc Foo --kind class` returns class-like matches where supported.
- `loc Foo --kind text` behaves as text search.
- Agent JSON exposes enough extraction metadata for trust decisions.

### Phase 6 - Role Filtering

Type: new feature

Owner suggestion: extraction/classification worker

Likely files:

- scanner/extractor/query files
- `loc.cpp`
- `src/loc_agent.cpp`
- role classification tests and fixtures

Tasks:

1. Add `--role all|definition|assignment|read`.
2. Define per-language heuristic role rules for the initial implementation.
3. Prefer parser-backed classification where current or future parser adapters
   can provide it.
4. Add `unknown` role handling rather than forcing low-confidence matches into
   definition/assignment/read.
5. Add role and role-confidence metadata to agent JSON.
6. Ensure human output describes heuristic classification honestly.

Initial heuristic suggestions:

- Definition:
  - function definitions already detected by function patterns
  - class/struct/interface/enum/type declarations
  - variable declarations with type/keyword + identifier
- Assignment:
  - identifier on the left side of assignment-like operators
  - exclude equality comparisons
  - include compound assignments where supported
- Read:
  - identifier occurrence not classified as definition or assignment

Exit criteria:

- Tests cover at least C/C++, Python, JavaScript/TypeScript, and one fallback
  language.
- Agent output includes role trust metadata.
- Heuristic mode never claims parser-level certainty.

### Phase 7 - Documentation and Final Contract Sweep

Type: interface change plus new feature documentation

Owner suggestion: documentation/test worker

Likely files:

- `README.md`
- `LOC_SPEC.md`
- `NCD_ALIGNMENT.md`
- `AGENTS_FORTOOL.md`
- `PLAN.md` if phase ordering needs to reference this plan
- all relevant golden fixtures

Tasks:

1. Update all human examples to `loc <term>` and `loc --count <path>`.
2. Update all agent examples to strict flag-based grammar.
3. Remove documentation for old ambiguous forms.
4. Add a migration/design note explaining that LOC was unreleased and counting
   is now explicit.
5. Ensure docs distinguish interface changes from new feature behavior.
6. Run the relevant tests and update `test.results` if the repository convention
   requires it.

Exit criteria:

- No docs teach first-positional path counting.
- No docs teach positional agent roots.
- Help output, README, spec, and tests agree.

## Suggested Parallel Ownership

- Worker A: human parser and dispatch (`loc.cpp`) for Phases 1-2.
- Worker B: strict agent parser and request model (`src/loc_agent.*`,
  contract headers) for Phase 3.
- Worker C: output controls (`--files`, `--context`, output tests) for Phase 4.
- Worker D: kind and role classification internals for Phases 5-6.
- Worker E: docs and golden fixtures for Phase 7 after parser contracts settle.

Workers should coordinate before editing shared docs. Code workers should avoid
large formatting churn so parser and output changes remain reviewable.

## Test Matrix

Minimum tests before implementation is considered complete:

- Human parser:
  - locate term only
  - locate term plus path
  - locate term plus `--path`
  - conflicting positional path and `--path`
  - count/report path
  - invalid path
- Human behavior:
  - count totals unchanged
  - summary output unchanged
  - tree output unchanged
  - regex search unchanged
  - glob search unchanged
  - case-sensitive search unchanged
  - before/after context unchanged
  - function scope unchanged via `--scope function`
  - block scope unchanged via `--scope block --block-levels N`
  - file-only output
- Agent parser:
  - every command rejects positional root/path/term shortcuts
  - every project-scoped command requires `--root`
  - repeated `--term`
  - `--terms-file`
  - path containment under `--root`
- Agent behavior:
  - JSON query
  - JSON ls/tree
  - JSON outline/read/scope
  - JSON check/index/complete
  - malformed input errors
  - truncation metadata
  - readiness metadata
- New feature behavior:
  - `--kind` filters
  - `--role` filters
  - role confidence/extraction metadata

## Stop and Replan Triggers

Pause and replan before coding further if any of these occur:

- `--role` requires semantic guarantees that current extraction cannot support
  even heuristically.
- Strict `--root` breaks service-mode assumptions in a way that conflicts with
  `LOC_SPEC.md`.
- Human `loc <term> [path]` cannot be parsed without ambiguity for common shell
  quoting cases.
- Existing line-count or search behavior would need a large rewrite unrelated
  to the CLI grammar.
- Agent JSON schema changes conflict with existing golden fixtures in a way that
  needs a broader schema version bump.

