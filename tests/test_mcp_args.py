#!/usr/bin/env python3
"""Tests for MCP wrapper argument generation.

Validates that Python and Node MCP servers emit the canonical CLI grammar:
  --agent:<cmd> --root <path> --flag <value>
"""

import os
import sys
import unittest
from unittest.mock import patch

# Ensure the Python MCP source is importable.
MCP_PY_DIR = os.path.join(os.path.dirname(__file__), "..", "mcp", "loc_mcp_python", "src")
sys.path.insert(0, os.path.abspath(MCP_PY_DIR))

# Stub out MCP SDK so the server module can load without it.
class _FakeModule:
    pass

class _FakeTool:
    def __init__(self, *a, **k):
        pass

class _FakeTextContent:
    def __init__(self, *a, **k):
        pass

class _FakeServer:
    def __init__(self, *a, **k):
        pass
    def list_tools(self):
        return lambda f: f
    def call_tool(self):
        return lambda f: f

class _FakeInitOptions:
    def __init__(self, *a, **k):
        pass

class _FakeNotificationOptions:
    pass

_mcp_types = _FakeModule()
_mcp_types.Tool = _FakeTool
_mcp_types.TextContent = _FakeTextContent
_mcp_types.ImageContent = _FakeTextContent
_mcp_types.EmbeddedResource = _FakeTextContent

_mcp_server = _FakeModule()
_mcp_server.Server = _FakeServer
_mcp_server.NotificationOptions = _FakeNotificationOptions

_mcp_server_models = _FakeModule()
_mcp_server_models.InitializationOptions = _FakeInitOptions

_mcp_server_stdio = _FakeModule()

_pydantic = _FakeModule()
_pydantic.BaseModel = object
_pydantic.Field = lambda *a, **k: None

sys.modules["mcp"] = _FakeModule()
sys.modules["mcp.server"] = _mcp_server
sys.modules["mcp.server.models"] = _mcp_server_models
sys.modules["mcp.server.stdio"] = _mcp_server_stdio
sys.modules["mcp.types"] = _mcp_types
sys.modules["pydantic"] = _pydantic

import loc_mcp.server as server


class TestMcpArgumentGeneration(unittest.TestCase):
    """Pin the exact command-line shapes produced by each tool handler."""

    def _capture_cmd(self, handler, arguments):
        """Call handler and return the full command list that would be executed."""
        captured = []
        original_call_loc = server.call_loc

        def fake_call_loc(args):
            # Replicate the command assembly inside call_loc.
            binary = "loc.exe"
            root = server.get_loc_root()
            cmd = [binary]
            cmd.extend(args)
            cmd.extend(["--root", root])
            captured.extend(cmd)
            return {"ok": True}

        server.call_loc = fake_call_loc
        try:
            handler(arguments)
        finally:
            server.call_loc = original_call_loc
        return captured

    def _assert_canonical(self, args):
        """Assert that --agent:<cmd> is first after binary, --root follows, and no --flag=value forms exist."""
        # args[0] is the binary; args[1] must be --agent:<cmd>.
        self.assertTrue(args[1].startswith("--agent:"), f"Second arg must be --agent:<cmd>, got {args[1]}")
        # --root should appear after all handler args.
        root_idx = args.index("--root")
        self.assertGreater(root_idx, 1, "--root must appear after --agent:<cmd>")
        # Explicitly reject --flag=value for well-known flags.
        disallowed = ("--term=", "--kind=", "--limit=", "--path=", "--depth=",
                      "--pattern=", "--file=", "--max-tokens=", "--lines=",
                      "--scope-id=", "--partial=")
        for arg in args:
            if arg.startswith(disallowed):
                self.fail(f"Disallowed --flag=value form: {arg}")

    def test_query(self):
        args = self._capture_cmd(server.handle_query, {"term": "foo", "kind": "symbol", "limit": 10})
        self._assert_canonical(args)
        self.assertIn("--term", args)
        self.assertIn("foo", args)
        self.assertIn("--kind", args)
        self.assertIn("symbol", args)
        self.assertIn("--limit", args)
        self.assertIn("10", args)
        self.assertIn("--json", args)

    def test_ls(self):
        args = self._capture_cmd(server.handle_ls, {"path": "src", "depth": 2, "pattern": "*.cpp"})
        self._assert_canonical(args)
        self.assertIn("--path", args)
        self.assertIn("src", args)
        self.assertIn("--depth", args)
        self.assertIn("2", args)
        self.assertIn("--pattern", args)
        self.assertIn("*.cpp", args)
        self.assertIn("--json", args)

    def test_tree(self):
        args = self._capture_cmd(server.handle_tree, {"path": ".", "depth": 3})
        self._assert_canonical(args)
        self.assertIn("--path", args)
        self.assertIn(".", args)
        self.assertIn("--depth", args)
        self.assertIn("3", args)

    def test_outline(self):
        args = self._capture_cmd(server.handle_outline, {"file": "src/loc_agent.cpp"})
        self._assert_canonical(args)
        self.assertIn("--file", args)
        self.assertIn("src/loc_agent.cpp", args)
        self.assertIn("--json", args)

    def test_read(self):
        args = self._capture_cmd(server.handle_read, {"file": "README.md", "lines": "1:10", "max_tokens": 500})
        self._assert_canonical(args)
        self.assertIn("--file", args)
        self.assertIn("README.md", args)
        self.assertIn("--lines", args)
        self.assertIn("1:10", args)
        self.assertIn("--max-tokens", args)
        self.assertIn("500", args)

    def test_scope(self):
        args = self._capture_cmd(server.handle_scope, {"scope_id": "scope:1:2:3", "max_tokens": 800})
        self._assert_canonical(args)
        self.assertIn("--scope-id", args)
        self.assertIn("scope:1:2:3", args)
        self.assertIn("--max-tokens", args)
        self.assertIn("800", args)

    def test_check(self):
        args = self._capture_cmd(server.handle_check, {"check_type": "stats"})
        self._assert_canonical(args)
        self.assertIn("--stats", args)
        self.assertIn("--json", args)

    def test_complete_uses_partial_flag(self):
        args = self._capture_cmd(server.handle_complete, {"partial": "foo", "limit": 5})
        self._assert_canonical(args)
        self.assertIn("--partial", args)
        self.assertIn("foo", args)
        self.assertIn("--limit", args)
        self.assertIn("5", args)
        # Must NOT be a positional argument.
        self.assertNotIn("foo", args[:args.index("--partial")])

    def test_index_uses_agent_index(self):
        args = self._capture_cmd(server.handle_index, {"action": "build"})
        self._assert_canonical(args)
        self.assertEqual(args[1], "--agent:index")
        self.assertIn("--json", args)


if __name__ == "__main__":
    unittest.main(verbosity=2)
