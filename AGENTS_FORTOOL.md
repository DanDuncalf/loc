# LOC Agent Guide for Tool Users

LOC is intended to be the agent's live codebase access layer.

Use LOC instead of raw blob tools for:

- listing files
- finding files
- searching text
- resolving symbols
- reading outlines
- reading full files
- reading line or byte ranges
- reading function/class/module scopes by `scope_id`

## Core Invariant

When the resident service is running, LOC watches the filesystem and updates the `.LOC` index in real time.

LOC must not return known out-of-date indexed results as successful `ready` results. If the watcher falls behind, an overflow occurs, or startup reconciliation finds drift, LOC enters `repairing` or `degraded` and must wait, repair, or fail explicitly according to the command policy.

Full-file and range reads use current file contents and include hash/range metadata.

## Preferred Workflow

1. Find candidates with compact metadata:

   ```text
   loc --agent:query --term Foo --root . --kind symbol --json --limit 20
   loc --agent:query --term "TODO|FIXME" --root . --kind text --json --limit 20
   loc --agent:ls --root . --path src --depth 2 --pattern "*.cpp" --json
   ```

2. Request only the needed content:

   ```text
   loc --agent:outline --root . --file src/app.cpp --json
   loc --agent:read --root . --file src/app.cpp --lines 80:140 --max-tokens 1200 --json
   loc --agent:scope --root . --scope-id scope:17:80:124 --max-tokens 1200 --json
   ```

3. Inspect returned metadata before editing:

   - `index_state`
   - `watcher_state`
   - `extraction_mode`
   - `content_source`
   - `live_hash`
   - `truncated`
   - continuation cursor, if present

## Token Rules

Default to the smallest useful read:

1. `outline`
2. `signature`
3. `snippet`
4. `scope`
5. bounded `read`
6. full file only when necessary

Always pass `--max-tokens` or `--max-bytes` for agent reads.

Prefer `scope_id` reads over whole-file reads when LOC returned a matching scope.

## NCD Alignment

LOC follows NCD's split between human mode and agent mode.

- Human mode is the default and can use concise commands, readable output, and interactive behavior.
- Agent mode always uses `--agent:<cmd>` and must not prompt or launch a TUI.
- Shared agent command names should match NCD where their meaning overlaps:
  - `query`
  - `ls`
  - `tree`
  - `check`
  - `complete`
  - `help`
  - `quit`
- LOC-specific agent commands should be short and code-oriented:
  - `outline`
  - `read`
  - `scope`
  - `index`

Top-level agent-style aliases may exist for convenience, but documentation should prefer the `--agent:<cmd>` form so NCD and LOC feel like one tool family.

## Trust Rules

- `parser` extraction is primary navigation data.
- `heuristic` extraction is candidate discovery data.
- `exact_text` search is literal match data, not semantic proof.
- `live_read` content is current file content at read time, bounded by returned hash/range metadata.
- `repairing`, `degraded`, or `corrupt` must not be treated as ready coverage.
