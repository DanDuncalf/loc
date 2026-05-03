# MCP Server for LOC (Node.js)
# ==============================

This npm package provides an MCP (Model Context Protocol) server
that wraps the LOC tool for AI agents.

## Installation

```bash
# From source (global install)
cd mcp/loc_mcp_node/
npm install
npm link

# Or install from the packaged tarball
npm install -g dist/node/loc-mcp-*.tgz
```

## Usage

```bash
# Start the MCP server
loc-mcp
# or
node src/index.js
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
