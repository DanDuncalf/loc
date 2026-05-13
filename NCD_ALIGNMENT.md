# LOC and NCD Alignment

LOC is the code companion to NCD (`NewChangeDirectory`).

NCD is already complete, so LOC should follow NCD's CLI style where the products overlap.

## Product Roles

| Product | Human Role | Agent Role | Index Scope |
|---------|------------|------------|-------------|
| NCD | Find and jump to directories | Directory/filesystem oracle | Per-user/per-drive directory database |
| LOC | Find and inspect code | Live codebase access layer | Project-local `.LOC` index |

NCD answers "where is the directory?"

LOC answers "where is the code, what scope contains it, and what live content should I read?"

## CLI Principles

1. Human mode is default.
2. Agent mode is explicit: `--agent:<cmd>`.
3. Human output can be readable and interactive.
4. Agent output must be stable, compact, and non-interactive.
5. LOC should reuse NCD command names when the meaning is the same.
6. LOC should add code-specific commands only when NCD has no equivalent.

## Shared Agent Commands

| NCD Command | LOC Command | Shared Meaning |
|-------------|-------------|----------------|
| `--agent:query` | `--agent:query` | Search the index |
| `--agent:ls` | `--agent:ls` | List live filesystem contents |
| `--agent:tree` | `--agent:tree` | Return hierarchy from indexed/project data |
| `--agent:check` | `--agent:check` | Report existence/readiness/stats/service status |
| `--agent:complete` | `--agent:complete` | Return shell/agent completion candidates |
| `--agent:help` | `--agent:help` | Show agent help |
| `--agent:quit` | `--agent:quit` | Request graceful service shutdown |

## LOC-Specific Agent Commands

| Command | Purpose |
|---------|---------|
| `--agent:outline --root <path> --file <file>` | Return symbols/signatures/ranges without full bodies |
| `--agent:read --root <path> --file <file>` | Return live file content, optionally bounded by line/byte/token limits |
| `--agent:scope --root <path> --scope-id <scope-id>` | Return live content for an indexed function/class/module scope |
| `--agent:index --root <path>` | Build, repair, or wait for the project-local `.LOC` index |

## Shared Flags

| Flag | Meaning |
|------|---------|
| `--json` | Structured output |
| `--limit N` | Result cap |
| `--depth N` | Recursion/tree depth |
| `--pattern <glob>` | Name/path filter |
| `--service-status` | Report service readiness |
| `--stats` | Report index/database statistics |

## Human Mode Alignment

NCD keeps directory navigation concise:

```text
ncd downloads
ncd -r
ncd -c
ncd -v
ncd -?
```

LOC should keep code inspection similarly concise:

```text
loc "ApplyPatch"
loc "TODO|FIXME" -b2 -a2
loc "class.*Widget" --scope function
loc --summary
loc --tree
loc --count src
loc -r
loc -c
loc -v
loc -?
```

Where short flags overlap, LOC should use NCD meanings:

- `-i`: include hidden
- `-a`: include all
- `-z`: fuzzy matching
- `-d`: depth
- `-r`: rescan/rebuild/repair index
- `-c`: configuration
- `-v`: version
- `-?`: help

## Service Alignment

NCD uses a separate service wrapper. LOC should mirror that style:

```text
ncd_service start
ncd_service stop
ncd_service status

loc_service start -init
loc_service stop
loc_service status
```

The main commands should auto-connect to the service when available and fall back to validated direct mode when reasonable.

## Intentional Differences

LOC should not copy NCD behavior blindly.

- NCD changes the shell directory; LOC does not need a directory-changing wrapper.
- NCD's database is user/global; LOC's index is project-local.
- NCD service is a speed optimization; LOC service is part of the live-index contract.
- NCD agent mode includes directory mutations; LOC v1 should remain read/index oriented unless edit operations are explicitly added later.
- LOC needs token and byte limits because it returns code content.
