#!/usr/bin/env python3
"""Static quality checks for the LOC codebase.

Fails on:
  - --flag=value forms in MCP wrappers for strict CLI commands
  - new #ifdef _WIN32 outside approved platform files
  - duplicate artifact magic literals outside the canonical constants header
  - unimplemented stubs in production code
"""

import os
import re
import sys

PROJECT_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

APPROVED_PLATFORM_FILES = {
    "loc_platform.cpp",
    "loc_platform.h",
    "loc_ipc.cpp",
    "loc_watcher.cpp",
    "loc_scanner.cpp",
    "loc_service_runtime.cpp",
    "loc_ipc_win.cpp",
    "loc_ipc_posix.cpp",
    "loc_watcher_win.cpp",
    "loc_watcher_posix.cpp",
}

MAGIC_LITERALS = {
    r"0x46494C45",
    r"0x4C494E45",
    r"0x49434F4C",
}


def check_mcp_wrappers():
    """Ensure MCP wrappers use separated flag values."""
    errors = []
    disallowed = re.compile(r"--(term|kind|limit|path|depth|pattern|file|max-tokens|lines|scope-id|partial|root)=[^\s]")

    py_path = os.path.join(PROJECT_ROOT, "mcp", "loc_mcp_python", "src", "loc_mcp", "server.py")
    if os.path.exists(py_path):
        with open(py_path, "r", encoding="utf-8") as f:
            for i, line in enumerate(f, 1):
                m = disallowed.search(line)
                if m and "f\"--" not in line:  # allow f-strings for check_type which is dynamic
                    errors.append(f"{py_path}:{i}: disallowed --flag=value form: {m.group()}")

    js_path = os.path.join(PROJECT_ROOT, "mcp", "loc_mcp_node", "src", "index.js")
    if os.path.exists(js_path):
        with open(js_path, "r", encoding="utf-8") as f:
            for i, line in enumerate(f, 1):
                m = disallowed.search(line)
                if m and "`--${" not in line:  # allow template literals for dynamic check_type
                    errors.append(f"{js_path}:{i}: disallowed --flag=value form: {m.group()}")

    return errors


def check_platform_ifdefs():
    """Ensure #ifdef _WIN32 is confined to approved platform files."""
    errors = []
    src_dir = os.path.join(PROJECT_ROOT, "src")
    for root, _, files in os.walk(src_dir):
        for name in files:
            if not name.endswith((".cpp", ".h")):
                continue
            if name in APPROVED_PLATFORM_FILES:
                continue
            path = os.path.join(root, name)
            with open(path, "r", encoding="utf-8") as f:
                for i, line in enumerate(f, 1):
                    if "#ifdef _WIN32" in line or "#ifndef _WIN32" in line:
                        errors.append(f"{path}:{i}: #ifdef _Win32 outside approved platform file")
    return errors


def check_magic_literals():
    """Ensure magic literals are not duplicated outside format_constants.h."""
    errors = []
    src_dir = os.path.join(PROJECT_ROOT, "src")
    for root, _, files in os.walk(src_dir):
        for name in files:
            if not name.endswith((".cpp", ".h")):
                continue
            path = os.path.join(root, name)
            with open(path, "r", encoding="utf-8") as f:
                for i, line in enumerate(f, 1):
                    for lit in MAGIC_LITERALS:
                        if lit in line:
                            errors.append(f"{path}:{i}: magic literal {lit} outside format_constants.h")
    return errors


def check_unimplemented_stubs():
    """Flag obvious unimplemented stubs in production code."""
    errors = []
    src_dir = os.path.join(PROJECT_ROOT, "src")
    stub_patterns = [
        re.compile(r"return false;\s*//\s*stub", re.IGNORECASE),
        re.compile(r"return nullptr;\s*//\s*stub", re.IGNORECASE),
        re.compile(r"//\s*TODO.*stub", re.IGNORECASE),
    ]
    for root, _, files in os.walk(src_dir):
        for name in files:
            if not name.endswith((".cpp", ".h")):
                continue
            path = os.path.join(root, name)
            with open(path, "r", encoding="utf-8") as f:
                for i, line in enumerate(f, 1):
                    for pat in stub_patterns:
                        if pat.search(line):
                            errors.append(f"{path}:{i}: unimplemented stub marker")
    return errors


def main():
    errors = []
    errors.extend(check_mcp_wrappers())
    errors.extend(check_platform_ifdefs())
    errors.extend(check_magic_literals())
    errors.extend(check_unimplemented_stubs())

    if errors:
        print("Quality check FAILED:")
        for e in errors:
            print(f"  {e}")
        return 1

    print("Quality check PASSED")
    return 0


if __name__ == "__main__":
    sys.exit(main())
