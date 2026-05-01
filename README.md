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

### Planned Agent Codebase Access
```
loc index <root>
loc service start <root> --watch
loc --agent:query ApplyPatch --kind symbol --json --limit 20
loc --agent:query "TODO|FIXME" --kind text --json --limit 20
loc --agent:ls src --depth 2 --pattern "*.cpp" --json
loc --agent:tree src --depth 3 --json
loc --agent:outline src/app.cpp --json
loc --agent:read src/app.cpp --lines 80:140 --max-tokens 1200 --json
loc --agent:scope scope:17:80:124 --max-tokens 1200 --json
loc --agent:check . --index-age --stats --service-status --json
```

Agent workflow:

1. Ask LOC for candidate files, symbols, scopes, or text matches.
2. Use returned `scope_id`, line ranges, or paths to request only the needed live content.
3. Let LOC enforce token/byte limits, truncation metadata, and content hash reporting.

### Basic LOC Counting
```
loc [directory] [options]
```

### Code Search Mode
```
loc <pattern> [directory] [search-options]
```

### General Options

| Option | Description |
|--------|-------------|
| `/tree` | Show directory tree with file type breakdown |
| `/summary` | Show summary statistics grouped by file extension |
| `/help` | Show help message |
| `-d#` | Max directory depth (`-d0` = current only, `-d1` = 1 level deep) |
| `--depth#` | Same as `-d#` (e.g., `--depth2`) |

### Search Options

| Option | Description |
|--------|-------------|
| `-b#` | Show # lines before each match |
| `-a#` | Show # lines after each match |
| `block#` | Show surrounding # brace/paren blocks |
| `function` | Show entire function containing match |
| `--glob` | Use glob patterns (`*` and `?`) instead of regex |
| `--case-sensitive` | Enable case-sensitive search (default: case-insensitive) |

### Examples

#### Basic Usage
```bash
loc                          # Count LOC in current directory
loc /tree                    # Show directory tree view
loc /summary                 # Show file type summary
loc src /tree                # Analyze 'src' directory with tree view
loc . /tree /summary         # Show both tree and summary
loc . -d0 /summary           # Current directory only (no subdirectories)
loc . --depth2 /summary      # Max 2 levels deep
```

#### Search Mode
```bash
# Search for function definitions with context
loc "void foo()" -b3 -a5

# Search for class definitions with function context
loc "class.*Widget" . function

# Search for if blocks containing "error"
loc "if.*error" . block1

# Glob patterns (simpler than regex)
loc "Get*Data" . --glob          # Matches GetUserData, GetOrderData, etc.
loc "test_?.cpp" . --glob        # Matches test_1.cpp, test_a.cpp, etc.

# Case-sensitive search
loc "MyClass" . --case-sensitive

# Search for specific function and show surrounding context
loc "GetUserData" src -b5 -a10

# Search with regex patterns
loc "std::.*vector" . function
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

- **`-b#`** - Show # lines before each match (e.g., `-b5` for 5 lines before)
- **`-a#`** - Show # lines after each match (e.g., `-a8` for 8 lines after)
- **`block#`** - Extract surrounding brace/parentheses blocks (e.g., `block1` for nearest block)
- **`function`** - Show the entire function containing the match

### Search Examples

```bash
# Find all function definitions named "foo" with 3 lines before, 5 after
loc "void foo()" -b3 -a5

# Find class definitions and show the entire class
loc "class.*Widget" . function

# Find error handling blocks
loc "if.*error" . block1

# Find all usages of a specific function
loc "GetUserData" src -b2 -a2

# Search with regex in standard library includes
loc "std::.*vector" . function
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

### Summary Report (`/summary`)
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

### Tree View (`/tree`)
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
