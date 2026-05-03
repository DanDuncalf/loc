# MCP (Model Context Protocol) Servers for LOC

This directory contains MCP server implementations that wrap the LOC
(Live Codebase Access Layer) tool for AI agents.

## Available Implementations

| Directory | Package Manager | Runtime | Package Name |
|-----------|----------------|---------|--------------|
| `loc_mcp_python/` | pip | Python 3.10+ | `loc-mcp` |
| `loc_mcp_node/`   | npm | Node.js 18+ | `loc-mcp` |

Both servers expose the same set of MCP tools:

| Tool | Description |
|------|-------------|
| `loc_query`   | Search the index for symbols, text patterns, or filenames |
| `loc_ls`      | List filesystem contents with optional depth/glob filtering |
| `loc_tree`    | Show the indexed project directory hierarchy |
| `loc_outline` | Get a compact file outline (symbols, signatures, ranges) |
| `loc_read`    | Read file content with optional line ranges and token limits |
| `loc_scope`   | Read function/class/module scope by scope ID |
| `loc_check`   | Check index readiness, stats, or service status |
| `loc_complete`| Return completion candidates for partial input |
| `loc_index`   | Build, repair, or wait for the project index |

## Building

The `build_system.py` at the project root handles MCP server packaging:

```bash
# Build everything including MCP servers
python build_system.py package

# Build only MCP servers
python build_system.py --mcp-only

# Skip MCP servers
python build_system.py build --skip-mcp
```

## Installing for Agent Use

### Python (pip)
```bash
pip install mcp/loc_mcp_python/
```

### Node.js (npm)
```bash
cd mcp/loc_mcp_node/ && npm install && npm link
```

### Claude Desktop Configuration

Add one of the following to your `claude_desktop_config.json`:

**Using the Python server:**
```json
{
    "mcpServers": {
        "loc": {
            "command": "loc-mcp",
            "args": []
        }
    }
}
```

**Using the Node.js server:**
```json
{
    "mcpServers": {
        "loc": {
            "command": "node",
            "args": ["path/to/mcp/loc_mcp_node/src/index.js"]
        }
    }
}
```

See `mcp-servers-config.json` for the complete reference configuration.

## Environment Variables

| Variable | Required | Default | Description |
|----------|----------|---------|-------------|
| `LOC_BINARY` | No | auto-detected | Path to the `loc` binary |
| `LOC_ROOT`   | No | current directory | Project root for LOC operations |

Both servers auto-detect the `loc` binary by:
1. Checking the `LOC_BINARY` environment variable
2. Looking in common relative paths from the script location
3. Searching the system PATH

## Architecture

```
┌─────────────────┐     stdio (JSON-RPC)     ┌──────────────────┐
│  AI Agent        │ ◄─────────────────────► │  MCP Server      │
│  (Claude, etc.)  │                          │  (Python/Node)   │
└─────────────────┘                          └────────┬─────────┘
                                                       │ subprocess
                                                       ▼
                                               ┌──────────────────┐
                                               │  loc (C++17)     │
                                               │  loc_service     │
                                               └──────────────────┘
```

The MCP servers act as a bridge between MCP-compatible AI agents and the
LOC C++ binary. Each tool call translates MCP parameters into `--agent:*`
CLI arguments and returns the structured result.
