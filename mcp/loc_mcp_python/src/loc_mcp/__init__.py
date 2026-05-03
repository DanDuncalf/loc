"""
Python MCP server for LOC — Live Codebase Access Layer.

This package provides a Model Context Protocol (MCP) server that
wraps the LOC CLI tool's `--agent:*` commands as MCP tools for use
by AI agents (e.g., Claude Desktop, Cline, etc.).

Usage:
    # Run as a standalone MCP server (stdio transport):
    loc-mcp

    # Or via pip:
    pip install .
    loc-mcp

Configuration in Claude Desktop (claude_desktop_config.json):
    {
        "mcpServers": {
            "loc": {
                "command": "loc-mcp",
                "args": [],
                "env": {
                    "LOC_ROOT": "/path/to/project"
                }
            }
        }
    }
"""

from .server import main

__all__ = ["main"]
__version__ = "0.1.0"
