# MCP Server for LOC
# ===================
#
# This pip package provides an MCP (Model Context Protocol) server
# that wraps the LOC tool for AI agents.

## Installation

```bash
# From source (editable for development)
pip install -e mcp/loc_mcp_python/

# Or from a wheel
pip install dist/python/loc_mcp-*.whl
```

## Usage

```bash
# Start the MCP server (stdio transport)
loc-mcp

# Verify it works with any MCP client
# Or test manually:
echo '{"jsonrpc":"2.0","id":1,"method":"tools/list"}' | loc-mcp
```

## Environment Variables

| Variable | Description |
|----------|-------------|
| `LOC_BINARY` | Path to the `loc` binary (auto-detected if not set) |
| `LOC_ROOT`   | Project root directory (defaults to CWD) |

## MCP Tools

| Tool | Description |
|------|-------------|
| `loc_query`   | Search the index for symbols/text/files |
| `loc_ls`      | List filesystem contents |
| `loc_tree`    | Show indexed hierarchy |
| `loc_outline` | Get file outline (symbols, signatures) |
| `loc_read`    | Read file content (full or ranges) |
| `loc_scope`   | Read function/class/module scope by ID |
| `loc_check`   | Report index readiness, stats, service status |
| `loc_complete`| Return completion candidates |
| `loc_index`   | Build or repair the project index |

## Claude Desktop Configuration

Add to your `claude_desktop_config.json`:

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
