"""
MCP server implementation for LOC.

Exposes LOC's `--agent:*` capabilities as MCP tools:
  - loc_query       Search the index for symbols/text/files
  - loc_ls          List filesystem contents
  - loc_tree        Show indexed hierarchy
  - loc_outline     Get file outline (symbols, signatures)
  - loc_read        Read file content (full or ranges)
  - loc_scope       Read function/class/module scope
  - loc_check       Report index readiness, stats, service status
  - loc_complete    Return completion candidates
  - loc_index       Build or repair the project index

Each tool calls the `loc` binary with the appropriate `--agent:<cmd>` flag
and returns structured results.
"""

import json
import os
import pathlib
import shutil
import subprocess
import sys
from typing import Any, Optional

# ---------------------------------------------------------------------------
# MCP SDK imports — use the official MCP SDK
# ---------------------------------------------------------------------------
try:
    from mcp.server import Server, NotificationOptions
    from mcp.server.models import InitializationOptions
    import mcp.server.stdio
    from mcp.types import (
        Tool,
        TextContent,
        ImageContent,
        EmbeddedResource,
    )
    from pydantic import BaseModel, Field
    MCP_AVAILABLE = True
except ImportError:
    MCP_AVAILABLE = False


# ---------------------------------------------------------------------------
# LOC binary locator
# ---------------------------------------------------------------------------

def find_loc_binary() -> str:
    """Locate the `loc` binary on the current system."""
    # 1. Check environment variable
    env_path = os.environ.get("LOC_BINARY")
    if env_path:
        candidate = pathlib.Path(env_path)
        if candidate.is_file() and os.access(str(candidate), os.X_OK):
            return str(candidate)

    # 2. Check common locations relative to this script
    script_dir = pathlib.Path(__file__).resolve().parent
    for candidate in [
        script_dir.parent.parent.parent / "loc.exe",       # dev: mcp/python/src/loc_mcp -> loc.exe
        script_dir.parent.parent.parent / "loc",            # dev: (Linux)
        script_dir.parent.parent / "loc.exe",                # alt
        script_dir.parent.parent / "loc",                    # alt (Linux)
    ]:
        if candidate.is_file() and os.access(str(candidate), os.X_OK):
            return str(candidate)

    # 3. Search PATH
    found = shutil.which("loc")
    if found:
        return found

    # 4. Search near the CWD
    cwd = pathlib.Path.cwd()
    for name in ("loc.exe", "loc"):
        candidate = cwd / name
        if candidate.is_file() and os.access(str(candidate), os.X_OK):
            return str(candidate)

    raise FileNotFoundError(
        "Could not find 'loc' binary. "
        "Set LOC_BINARY environment variable, or ensure loc is on your PATH."
    )


def get_loc_root() -> str:
    """Get the project root for LOC operations."""
    root = os.environ.get("LOC_ROOT") or os.getcwd()
    return root


def call_loc(args: list[str], timeout: int = 30) -> dict[str, Any]:
    """Call the `loc` binary with the given agent arguments.

    Returns parsed JSON result on success.
    Raises RuntimeError on failure.
    """
    binary = find_loc_binary()
    root = get_loc_root()

    cmd = [binary]
    cmd.extend(args)
    cmd.extend(["--root", root])

    try:
        result = subprocess.run(
            cmd,
            capture_output=True,
            text=True,
            timeout=timeout,
        )
    except subprocess.TimeoutExpired:
        raise RuntimeError(f"loc command timed out after {timeout}s: {' '.join(cmd)}")
    except FileNotFoundError:
        raise RuntimeError(f"loc binary not found at: {binary}")

    if result.returncode != 0:
        raise RuntimeError(
            f"loc failed (exit={result.returncode}): "
            f"{result.stderr or result.stdout}"
        )

    # Try JSON parse; if that fails, return raw text
    try:
        return json.loads(result.stdout)
    except (json.JSONDecodeError, ValueError):
        return {"text_output": result.stdout, "stderr": result.stderr}


# ---------------------------------------------------------------------------
# MCP Tool definitions
# ---------------------------------------------------------------------------

LOC_QUERY_TOOL = Tool(
    name="loc_query",
    description="Search the LOC index for symbols, text patterns, or file names. "
                "Returns files, positions, and optional surrounding code. "
                "Prefer this over raw grep for symbol lookups.",
    inputSchema={
        "type": "object",
        "properties": {
            "term": {
                "type": "string",
                "description": "Search term (regex or text pattern)",
            },
            "kind": {
                "type": "string",
                "enum": ["symbol", "text", "file", "auto"],
                "description": "Kind of search: symbol (named entities), "
                               "text (code/text content), file (filename), auto",
                "default": "auto",
            },
            "limit": {
                "type": "integer",
                "description": "Maximum number of results",
                "default": 20,
            },
            "json": {
                "type": "boolean",
                "description": "Return structured JSON output",
                "default": True,
            },
        },
        "required": ["term"],
    },
)

LOC_LS_TOOL = Tool(
    name="loc_ls",
    description="List filesystem contents under a path with optional depth and glob filtering. "
                "Replaces shell ls for agent use.",
    inputSchema={
        "type": "object",
        "properties": {
            "path": {
                "type": "string",
                "description": "Directory path to list",
                "default": ".",
            },
            "depth": {
                "type": "integer",
                "description": "Recursion depth (default: 1)",
                "default": 1,
            },
            "pattern": {
                "type": "string",
                "description": "Glob pattern to filter (e.g., '*.cpp')",
            },
        },
    },
)

LOC_TREE_TOOL = Tool(
    name="loc_tree",
    description="Show the indexed project directory hierarchy with file counts.",
    inputSchema={
        "type": "object",
        "properties": {
            "path": {
                "type": "string",
                "description": "Root path",
                "default": ".",
            },
            "depth": {
                "type": "integer",
                "description": "Maximum tree depth",
                "default": 3,
            },
            "json": {
                "type": "boolean",
                "description": "Return structured JSON",
                "default": True,
            },
        },
    },
)

LOC_OUTLINE_TOOL = Tool(
    name="loc_outline",
    description="Get a compact outline of a file: symbols, signatures, line ranges. "
                "Use this before reading large files to identify interesting sections.",
    inputSchema={
        "type": "object",
        "properties": {
            "file": {
                "type": "string",
                "description": "Path to the file (relative to project root)",
            },
        },
        "required": ["file"],
    },
)

LOC_READ_TOOL = Tool(
    name="loc_read",
    description="Read file content. Supports line ranges and token limits. "
                "Prefer bounded reads over full-file reads.",
    inputSchema={
        "type": "object",
        "properties": {
            "file": {
                "type": "string",
                "description": "File path (relative to project root)",
            },
            "lines": {
                "type": "string",
                "description": "Line range, e.g. '80:140' or '80:' (from 80 to end)",
            },
            "max_tokens": {
                "type": "integer",
                "description": "Maximum tokens to return",
                "default": 1200,
            },
        },
        "required": ["file"],
    },
)

LOC_SCOPE_TOOL = Tool(
    name="loc_scope",
    description="Read content for a specific scope (function, class, module) by scope ID. "
                "Scope IDs are returned by loc_query results.",
    inputSchema={
        "type": "object",
        "properties": {
            "scope_id": {
                "type": "string",
                "description": "Scope ID from query results (e.g., 'scope:17:80:124')",
            },
            "max_tokens": {
                "type": "integer",
                "description": "Maximum tokens to return",
                "default": 1200,
            },
        },
        "required": ["scope_id"],
    },
)

LOC_CHECK_TOOL = Tool(
    name="loc_check",
    description="Check LOC index readiness, statistics, and service status. "
                "Use this before querying to ensure the index is ready.",
    inputSchema={
        "type": "object",
        "properties": {
            "check_type": {
                "type": "string",
                "enum": ["index-age", "stats", "service-status"],
                "description": "What to check",
                "default": "service-status",
            },
        },
    },
)

LOC_COMPLETE_TOOL = Tool(
    name="loc_complete",
    description="Get completion candidates for a partial input. "
                "Useful for interactive discovery of symbols and paths.",
    inputSchema={
        "type": "object",
        "properties": {
            "partial": {
                "type": "string",
                "description": "Partial input to complete",
            },
            "limit": {
                "type": "integer",
                "description": "Maximum number of completions",
                "default": 20,
            },
        },
        "required": ["partial"],
    },
)

LOC_INDEX_TOOL = Tool(
    name="loc_index",
    description="Build, repair, or wait for the project's .LOC index to be ready. "
                "Call this explicitly if queries return 'index_missing' or 'not_ready'.",
    inputSchema={
        "type": "object",
        "properties": {
            "action": {
                "type": "string",
                "enum": ["build", "repair", "wait"],
                "description": "What to do with the index",
                "default": "build",
            },
        },
    },
)


ALL_TOOLS = [
    LOC_QUERY_TOOL,
    LOC_LS_TOOL,
    LOC_TREE_TOOL,
    LOC_OUTLINE_TOOL,
    LOC_READ_TOOL,
    LOC_SCOPE_TOOL,
    LOC_CHECK_TOOL,
    LOC_COMPLETE_TOOL,
    LOC_INDEX_TOOL,
]


# ---------------------------------------------------------------------------
# Tool handlers
# ---------------------------------------------------------------------------

def handle_query(arguments: dict) -> str:
    term = arguments["term"]
    kind = arguments.get("kind", "auto")
    limit = arguments.get("limit", 20)
    use_json = arguments.get("json", True)

    args = ["--agent:query", "--term", term, "--kind", kind, "--limit", str(limit)]
    if use_json:
        args.append("--json")

    result = call_loc(args)
    return json.dumps(result, indent=2) if isinstance(result, dict) else str(result)


def handle_ls(arguments: dict) -> str:
    path = arguments.get("path", ".")
    depth = arguments.get("depth", 1)

    args = ["--agent:ls", "--path", path, "--depth", str(depth), "--json"]
    if "pattern" in arguments:
        args.extend(["--pattern", arguments["pattern"]])

    result = call_loc(args)
    return json.dumps(result, indent=2) if isinstance(result, dict) else str(result)


def handle_tree(arguments: dict) -> str:
    path = arguments.get("path", ".")
    depth = arguments.get("depth", 3)
    use_json = arguments.get("json", True)

    args = ["--agent:tree", "--path", path, "--depth", str(depth)]
    if use_json:
        args.append("--json")

    result = call_loc(args)
    return json.dumps(result, indent=2) if isinstance(result, dict) else str(result)


def handle_outline(arguments: dict) -> str:
    file_path = arguments["file"]
    args = ["--agent:outline", "--file", file_path, "--json"]
    result = call_loc(args)
    return json.dumps(result, indent=2) if isinstance(result, dict) else str(result)


def handle_read(arguments: dict) -> str:
    file_path = arguments["file"]
    max_tokens = arguments.get("max_tokens", 1200)

    args = ["--agent:read", "--file", file_path, "--max-tokens", str(max_tokens)]
    if "lines" in arguments:
        args.extend(["--lines", arguments["lines"]])

    result = call_loc(args)
    return json.dumps(result, indent=2) if isinstance(result, dict) else str(result)


def handle_scope(arguments: dict) -> str:
    scope_id = arguments["scope_id"]
    max_tokens = arguments.get("max_tokens", 1200)

    args = ["--agent:scope", "--scope-id", scope_id, "--max-tokens", str(max_tokens)]
    result = call_loc(args)
    return json.dumps(result, indent=2) if isinstance(result, dict) else str(result)


def handle_check(arguments: dict) -> str:
    check_type = arguments.get("check_type", "service-status")
    args = ["--agent:check", f"--{check_type}", "--json"]
    result = call_loc(args)
    return json.dumps(result, indent=2) if isinstance(result, dict) else str(result)


def handle_complete(arguments: dict) -> str:
    partial = arguments["partial"]
    limit = arguments.get("limit", 20)
    args = ["--agent:complete", "--partial", partial, "--limit", str(limit)]
    result = call_loc(args)
    return json.dumps(result, indent=2) if isinstance(result, dict) else str(result)


def handle_index(arguments: dict) -> str:
    action = arguments.get("action", "build")
    args = ["--agent:index", "--json"]
    result = call_loc(args)
    return json.dumps(result, indent=2) if isinstance(result, dict) else str(result)


TOOL_HANDLERS = {
    "loc_query": handle_query,
    "loc_ls": handle_ls,
    "loc_tree": handle_tree,
    "loc_outline": handle_outline,
    "loc_read": handle_read,
    "loc_scope": handle_scope,
    "loc_check": handle_check,
    "loc_complete": handle_complete,
    "loc_index": handle_index,
}


# ---------------------------------------------------------------------------
# MCP Server entry point
# ---------------------------------------------------------------------------

def create_server() -> Server:
    """Create and configure the MCP server instance."""
    server = Server("loc-mcp")

    @server.list_tools()
    async def list_tools() -> list[Tool]:
        return ALL_TOOLS

    @server.call_tool()
    async def call_tool(name: str, arguments: dict) -> list[TextContent]:
        if name not in TOOL_HANDLERS:
            raise ValueError(f"Unknown tool: {name}")

        try:
            output = TOOL_HANDLERS[name](arguments)
            return [TextContent(type="text", text=output)]
        except FileNotFoundError as e:
            return [TextContent(
                type="text",
                text=json.dumps({
                    "error": "loc_binary_not_found",
                    "message": str(e),
                    "hint": "Set LOC_BINARY environment variable or build the project first.",
                }, indent=2),
            )]
        except RuntimeError as e:
            return [TextContent(
                type="text",
                text=json.dumps({
                    "error": "loc_command_failed",
                    "message": str(e),
                }, indent=2),
            )]
        except Exception as e:
            return [TextContent(
                type="text",
                text=json.dumps({
                    "error": "internal_error",
                    "message": str(e),
                }, indent=2),
            )]

    return server


async def run_server() -> None:
    """Run the MCP server over stdio transport."""
    server = create_server()
    async with mcp.server.stdio.stdio_server() as (read_stream, write_stream):
        await server.run(
            read_stream,
            write_stream,
            InitializationOptions(
                server_name="loc-mcp",
                server_version="0.1.0",
                capabilities=server.get_capabilities(
                    notification_options=NotificationOptions(),
                    experimental_capabilities={},
                ),
            ),
        )


def main() -> None:
    """Main entry point: validate environment and start the server."""
    if not MCP_AVAILABLE:
        print(
            "ERROR: Required dependencies not installed.\n"
            "Install with: pip install 'loc-mcp'\n"
            "Or: pip install mcp pydantic",
            file=sys.stderr,
        )
        sys.exit(1)

    # Validate loc binary early
    try:
        binary = find_loc_binary()
    except FileNotFoundError as e:
        print(f"WARNING: {e}", file=sys.stderr)
        print("The server will start but tool calls will fail until loc is available.", file=sys.stderr)
        binary = None

    import asyncio
    asyncio.run(run_server())


if __name__ == "__main__":
    main()
