# loc - Live Codebase Access Layer for Agents

LOC is evolving from a fast Lines of Code counter into an agent-native codebase access layer. Its v1 purpose is to replace raw blob listing, blob finding, blob reading, and repeated grep/open loops with live indexed discovery plus token-aware file, range, and scope reads.

Planning status: the current executable still provides LOC counting and code search. The planned v1 described in `LOC_SPEC.md` adds the live `.LOC` index, resident watcher service, deterministic JSON/NDJSON output, and MCP-ready agent workflows. `AGENTS_FORTOOL.md` contains the compact guide for agents using LOC as a tool, and `NCD_ALIGNMENT.md` records the companion CLI rules.

## Agent Positioning

Agents should use LOC as their preferred codebase interface:

- **Live index by default** - A resident watcher service keeps `.LOC` synchronized with filesystem edits in real time.
- **Blob replacement** - LOC lists files, finds paths, searches text, resolves symbols, and reads full files, line ranges, or symbol scopes.
- **Token-aware retrieval** - Agents can request outlines, signatures, snippets, scopes, or full files with explicit byte/token limits.
- **Structured output** - Machine-readable responses include file paths, line ranges, byte offsets, scope IDs, content hashes, extraction mode, truncation, and readiness state.
- **No out-of-date success path** - If the watcher falls behind or a repair is needed, LOC waits, repairs, or returns an explicit not-ready response rather than serving old indexed results as valid.

## NCD Companion Model

LOC is the code companion to NCD (`NewChangeDirectory`):

- **NCD** is the human-friendly directory oracle: find directories, jump around the filesystem, manage directory history and groups.
- **LOC** is the human-friendly code oracle: find code, inspect symbols, read scoped code, and understand project structure.
- Both products should keep a simple human CLI as the default.
- Both products should expose agent APIs behind explicit `--agent:<cmd>` switches.
- Shared command names should mean the same thing where possible: `query`, `ls`, `tree`, `check`, `complete`, `help`, and `quit`.

NCD is already complete, so LOC should follow NCD's style rather than requiring NCD to change.

## Features

- **Agent-native code access (planned v1)** - Symbol, text, file, outline, range, and scope queries through one interface
- **Real-time index updates (planned v1)** - Filesystem watcher and incremental reindexing keep the index live while the service runs
- **Blob-compatible reads (planned v1)** - Read file content by path, range, byte offset, or scope ID
- **Multi-threaded processing** - Uses up to 8 threads for fast analysis
- **60+ programming languages** - Extensive language support with accurate comment detection
- **Multiple output formats** - Standard report, summary by file type, or directory tree view
- **Function counting** - Detects functions/methods in supported languages
- **Accurate comment detection** - Handles single-line, multi-line, and inline comments
- **Code search with context** - Search for patterns with configurable context extraction

## Usage

### Agent Codebase Access (Planned)
```
loc --agent:index --root .
loc --agent:query --term ApplyPatch --root . --kind symbol --json --limit 20
loc --agent:query --term "TODO|FIXME" --root . --kind text --json --limit 20
loc --agent:ls --root . --path src --depth 2 --pattern "*.cpp" --json
loc --agent:tree --root . --path src --depth 3 --json
loc --agent:outline --root . --file src/app.cpp --json
loc --agent:read --root . --file src/app.cpp --lines 80:140 --max-tokens 1200 --json
loc --agent:scope --root . --scope-id scope:17:80:124 --max-tokens 1200 --json
loc --agent:check --root . --index-age --stats --service-status --json
```

Agent workflow:

1. Ask LOC for candidate files, symbols, scopes, or text matches.
2. Use returned `scope_id`, line ranges, or paths to request only the needed live content.
3. Let LOC enforce token/byte limits, truncation metadata, and content hash reporting.

### Human Locate Mode
```
loc <term> [path] [options]
loc <term> --path <path> [options]
```

The first positional argument is the search term (regex by default).
An optional second positional argument is the search root directory.
Use `--path` for an explicit search root when the path looks like a term.

### Human Count and Report Mode
```
loc --count [path] [count-options]
loc --summary [path] [count-options]
loc --tree [path] [count-options]
loc --count [path] --summary --tree
```

`--count`, `--summary`, and `--tree` explicitly request line counting.
`--summary` implies count mode and prints the extension summary.
`--tree` implies count mode and prints the directory tree.

### Human Locate Options

| Option | Description |
|--------|-------------|
| `--path <path>` | Explicit search root (default: current directory) |
| `--files` | Print each matching file once (no matching lines) |
| `--context [N]` | Show N lines before and after each match (default: 2) |
| `--before N`, `-bN` | Show N lines before each match |
| `--after N`, `-aN` | Show N lines after each match |
| `--scope function\|class\|block` | Show whole containing scope |
| `--block-levels N` | Brace/paren levels for block scope |
| `--kind auto\|function\|variable\|class\|text` | Kind filtering |
| `--role all\|definition\|assignment\|read` | Role filtering |
| `--glob` | Use glob patterns (`*` and `?`) instead of regex |
| `--case-sensitive` | Enable case-sensitive search (default: case-insensitive) |
| `--no-lines` | Hide line numbers |
| `--no-marker` | Hide `>>>` match marker |
| `--no-comments` | Disable smart comment inclusion |

### Count / Report Options

| Option | Description |
|--------|-------------|
| `--depth N`, `-dN` | Max directory depth |

### Examples

#### Locate Mode Examples
```bash
# Locate a symbol in current directory
loc ApplyPatch

# Locate in a specific directory
loc ApplyPatch src

# Regex search
loc "TODO|FIXME" src

# Glob pattern search
loc "Get*Data" --glob

# Show context lines
loc foo --context 3

# List matching files only
loc foo --files

# Kind filtering
loc Foo --kind function

# Role filtering (show only definitions)
loc Foo --role definition
```

#### Count / Report Examples
```bash
# Count lines in current directory
loc --count

# Count lines in a specific directory
loc --count src

# Summary by file type
loc --summary src

# Directory tree report
loc --tree .

# Combined reports
loc --count . --summary --tree
```

## Supported Languages

### Web Technologies
| Language | Extensions | Comment Style |
|----------|------------|---------------|
| HTML | `.html`, `.htm`, `.xhtml` | `<!-- -->` |
| CSS | `.css`, `.scss`, `.sass`, `.less` | `/* */` |
| JavaScript | `.js`, `.jsx` | `//`, `/* */` |
| TypeScript | `.ts`, `.tsx` | `//`, `/* */` |
| PHP | `.php` | `//`, `/* */`, `#` |
| Vue | `.vue` | `//`, `/* */`, `<!-- -->` |
| Svelte | `.svelte` | `//`, `/* */`, `<!-- -->` |

### C-Style Languages
| Language | Extensions | Comment Style |
|----------|------------|---------------|
| C/C++ | `.c`, `.cpp`, `.cc`, `.cxx`, `.h`, `.hpp` | `//`, `/* */` |
| C# | `.cs` | `//`, `/* */` |
| Java | `.java` | `//`, `/* */` |
| Kotlin | `.kt` | `//`, `/* */` |
| Go | `.go` | `//`, `/* */` |
| Rust | `.rs` | `//`, `/* */` |
| Swift | `.swift` | `//`, `/* */` |
| Dart | `.dart` | `//`, `/* */` |
| Zig | `.zig` | `//` |

### Scripting Languages
| Language | Extensions | Comment Style |
|----------|------------|---------------|
| Python | `.py`, `.pyw` | `#`, `"""` |
| Ruby | `.rb` | `#`, `=begin =end` |
| Perl | `.pl`, `.pm` | `#`, `=pod =cut` |
| Shell/Bash | `.sh`, `.bash`, `.zsh` | `#` |
| PowerShell | `.ps1`, `.psm1`, `.psd1` | `#`, `<# #>` |
| Lua | `.lua` | `--`, `--[[ ]]` |
| PHP | `.php` | `//`, `/* */`, `#` |
| Mojo | `.mojo` | `#`, `"""` |

### Functional Languages
| Language | Extensions | Comment Style |
|----------|------------|---------------|
| Haskell | `.hs`, `.lhs` | `--`, `{- -}` |
| Lisp/Clojure | `.lisp`, `.lsp`, `.scm`, `.clj` | `;`, `#| |#` |
| Erlang | `.erl`, `.hrl` | `%` |
| Elixir | `.ex`, `.exs` | `#` |
| Elm | `.elm` | `--`, `{- -}` |
| Gleam | `.gleam` | `//` |

### Other Languages
| Language | Extensions | Comment Style |
|----------|------------|---------------|
| SQL | `.sql` | `--`, `/* */` |
| Markdown | `.md` | None (HTML comments detected) |
| Assembly | `.asm`, `.s`, `.S` | `;` |
| Fortran | `.f`, `.f90`, `.f95` | `!` |
| MATLAB | `.m` | `%`, `%{ %}` |
| Julia | `.jl` | `#`, `#= =#` |
| Delphi/Pascal | `.pas`, `.pp`, `.dpr` | `//`, `(* *)`, `{ }` |
| COBOL | `.cob`, `.cbl` | `*` |
| ABAP | `.abap` | `*` |
| VBA/VBScript | `.vba`, `.vbs`, `.bas` | `'` |
| Visual Basic | `.vb` | `'` |
| GDScript | `.gd` | `#` |
| Verse | `.verse` | `#` |

## Code Search

The tool includes a powerful search mode that allows you to find patterns across your codebase with intelligent context extraction.

### Context Options

- **`--before N` / `-bN`** - Show N lines before each match
- **`--after N` / `-aN`** - Show N lines after each match
- **`--context N`** - Show N lines before and after each match (shorthand for `-bN -aN`)
- **`--scope function`** - Show the entire function containing the match
- **`--scope block` / `--block-levels N`** - Extract surrounding brace/parentheses blocks
- **`--kind auto|function|variable|class|text`** - Filter by kind of match
- **`--role all|definition|assignment|read`** - Filter by role

### Search Examples

```bash
# Find all occurrences with 3 lines before, 5 after
loc "void foo" -b3 -a5

# Show entire function containing the match
loc "class.*Widget" --scope function

# Show surrounding block
loc error --scope block --block-levels 1

# Show 2 lines of context each side
loc "GetUserData" --context 2

# Filter to only definitions
loc MyClass --role definition

# Filter to only function-like matches
loc Foo --kind function
```

### Search Output

```
========================================
Search Results
========================================
Pattern: void printUsage
Files with matches: 1
Total matches: 1
Context: -b2 -a3 
========================================

E:\project\src\main.cpp
------------------------------------------------------------
  1455 | // Print usage information
  1456 | 
  1457 > void printUsage(const char* programName) {
  1458 |     std::cout << "Usage: " << programName << std::endl;
  1459 |     std::cout << "  Options:" << std::endl;
  1460 |     std::cout << "    -h    Show help" << std::endl;
```

## Output Formats

### Standard Report (default)
```
========================================
Lines of Code (LOC) Report
========================================
Files processed:     152
Total lines:         12,456
Code lines:          9,832
Comment lines:       1,234
Blank lines:         1,390
Functions:           456
Average lines/file:  82.0
========================================
```

### Summary Report (`--summary`)
```
========================================
Summary by File Type
========================================
Extension    Files     Lines       %      Code  Comments   Blank     Funcs
--------------------------------------------------------------------------------
.cpp             45     8,234   66.1%     6,543       890     801       234
.h               32     3,456   27.8%     2,789       344     323        89
.py              15       766    6.2%       500       150     116        45
...              ...      ...     ...       ...       ...     ...       ...
--------------------------------------------------------------------------------
TOTAL           152    12,456  100.0%     9,832     1,234   1,390       456
================================================================================
```

### Tree View (`--tree`)
```
========================================
Directory Tree (Extension: Files, Lines)
========================================
myproject
|-- .cpp       Files:    45  Lines:    8,234
|-- .h         Files:    32  Lines:    3,456
|-- src
|   |-- .cpp   Files:    20  Lines:    4,123
|   `-- .h     Files:    15  Lines:    1,567
`-- tests
    `-- .cpp   Files:    10  Lines:      890
```

## How It Works

1. **File Discovery**: Recursively scans the target directory for files with recognized code extensions
2. **Text Detection**: Checks files for null bytes to skip binary files
3. **Line Analysis**: For each file:
   - Counts total lines
   - Detects and categorizes comments (single-line, multi-line, inline)
   - Identifies blank lines
   - Counts functions/methods (for supported languages)
4. **Aggregation**: Compiles statistics by file type and directory

## Building

### Windows (MSVC)
```batch
build.bat
```

### Manual (any C++17 compiler)
```bash
# g++
g++ -std=c++17 -O2 -pthread -o loc loc.cpp

# clang++
clang++ -std=c++17 -O2 -pthread -o loc loc.cpp

# MSVC
cl /std:c++17 /O2 /EHsc loc.cpp
```

## Technical Details

- **C++17** required (uses `std::filesystem`)
- **Thread-safe** work queue with condition variables
- **Binary file detection** by null byte check
- **Language detection** by file extension
- **Comment parsing** handles nested and multi-line comments
